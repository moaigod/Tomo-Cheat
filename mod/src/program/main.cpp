#include "lib.hpp"
#include "imgui_nvn.h"
#include "imgui.h"
#include "helpers/InputHelper.h"
#include "logger/Logger.hpp"
#include "ltd.hpp"
#include "troubles.h"
#include "namescan.hpp"
#include "sdfile.hpp"
#include "moneyscan.hpp"
#include "settings.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------------------------
// LTD Trouble Menu: hold ZL + press ZR to open. Pick a Mii, a trouble, a target, "Give bubble".
// ---------------------------------------------------------------------------------------------

namespace {
    // ---- Settings (saved to sd:/LTDTroubleMenu/settings.txt) ------------------------------
    Settings gSet;
    bool gSettingsLoaded = false;
    bool gSettingsDirty = false;
    const char *kSettingsPath = "sd:/LTDTroubleMenu/settings.txt";
    const char *kStatePath = "sd:/LTDTroubleMenu/state.txt";

    void LoadSettings() {
        gSettingsLoaded = true;
        char buf[1024];
        long n = sd::ReadWhole(kSettingsPath, buf, sizeof(buf) - 1);
        if (n <= 0) return;
        buf[n] = 0;
        ParseSettings(buf, gSet);
        ltd::gNameShift = gSet.nameShift;
        ltd::gRetryUntilHome = gSet.retry;
        ltd::gInterruptBusy = gSet.interrupt;
        Logger::log("Settings loaded (scale %.2f, names %s, money %s)\n", gSet.scale,
                    gSet.nameStride ? "saved" : "not set", gSet.moneyN ? "saved" : "not set");
    }

    void SaveSettings() {
        char buf[1024];
        int n = FormatSettings(gSet, buf, sizeof(buf));
        sd::WriteWhole(kSettingsPath, buf, n);
        gSettingsDirty = false;
    }

    // ---- Mii slots ----------------------------------------------------------------------------
    struct MiiSlot { bool valid; bool hasComp; u32 trouble; s32 target; u32 f190, f194; char name[64]; };
    MiiSlot gSlots[ltd::kMaxMii];
    int gRefreshTimer = 0;
    int gValidCount = 0;

    int gSelMii = -1;
    int gSelTrouble = -1;
    int gSelTarget = -1;
    int gCategory = 0;   // 0 = all
    char gFilter[32] = "";
    char gStatus[160] = "";
    bool gEverOpened = false;
    bool gAutoScanDone = false;
    bool gHeapScanDone = false;
    bool gAutoGaveUp = false;     // automatic name search already tried this session
    bool gRestoreTried = false, gRestoreFailed = false;
    void RememberNameTable();
    bool gLogAutoScroll = true;
    char gSnapshotMsg[120] = "";

    const char *kCategories[] = {"All", "Relation", "Fight", "Depress", "Introduction", "Food", "Cloth",
                                 "Goods", "IslandEdit", "RoomStyle", "Question", "Other"};

    const TroubleDef *FindTrouble(u32 hash) {
        for (int i = 0; i < kTroubleCount; i++) if (kTroubles[i].hash == hash) return &kTroubles[i];
        return nullptr;
    }

    const char *TroubleLabel(u32 hash) {
        if (hash == 0 || hash == 0xb6eede09u) return "-";
        auto t = FindTrouble(hash);
        static char buf[16];
        if (t) return t->name;
        snprintf(buf, sizeof(buf), "%08x", hash);
        return buf;
    }

    void RefreshSlots() {
        gValidCount = 0;
        int named = 0;
        for (int i = 0; i < ltd::kMaxMii; i++) {
            auto &s = gSlots[i];
            s.valid = ltd::GetMiiObject(i) != nullptr;
            gValidCount += s.valid;
            void *comp = s.valid ? ltd::GetTroubleComponent(i) : nullptr;
            s.hasComp = comp != nullptr;
            s.trouble = 0; s.target = -1; s.f190 = s.f194 = 0;
            if (comp) {
                auto c = (uintptr_t) comp;
                s.trouble = *(u32 *) (c + 0x38); s.target = *(s32 *) (c + 0x3c);
                s.f190 = *(u32 *) (c + 0x190); s.f194 = *(u32 *) (c + 0x194);
            }
            if (s.valid && ltd::GetMiiName(i, s.name, sizeof(s.name)) && s.name[0]) named++;
            else snprintf(s.name, sizeof(s.name), "Mii %d", i);
        }
        // Restore the saved name list once Miis are loaded (one try per session).
        if (!namescan::gTableBase && gSet.nameStride && !gRestoreTried && gValidCount > 0) {
            gRestoreTried = true;
            bool valid[ltd::kMaxMii];
            for (int i = 0; i < ltd::kMaxMii; i++) valid[i] = gSlots[i].valid;
            if (namescan::Restore(gSet.nameOff, gSet.nameRegSize, gSet.nameRegOff, gSet.nameStride, valid,
                                  ltd::kMaxMii, ltd::gNameShift)) {
                gRefreshTimer = 0;
                RememberNameTable();   // update offsets for next time
                return;
            }
            Logger::log("Saved name list not found this session - will search again when the menu is open\n");
            gRestoreFailed = true;
        }
        // A name list that gives no valid names (e.g. a bad pick saved by an older build) is dropped.
        if (namescan::gTableBase && gValidCount > 0 && named == 0) {
            namescan::gTableBase = 0; gSet.nameStride = 0; gSettingsDirty = true;
            if (namescan::gAutoPicked || gAutoScanDone) {
                gAutoGaveUp = true;   // don't loop: the automatic pick was wrong, leave it to the user
                Logger::log("Automatic name search didn't find real names - use the Names tab\n");
            } else {
                Logger::log("Saved name list gives no valid names - will search again\n");
            }
        }
    }

    void RememberNameTable() {
        gSet.nameOff = (long) namescan::TableOffsetFromMiiMgr();
        gSet.nameStride = namescan::gTableStride;
        uintptr_t ro = 0; size_t rs = 0;
        if (namescan::RegionLocation(&ro, &rs)) { gSet.nameRegOff = ro; gSet.nameRegSize = rs; }
        gSettingsDirty = true;
    }

    void AutoNames(bool menuOpen) {
        if (gAutoGaveUp || namescan::gTableBase) return;
        if (gSet.nameStride && !gRestoreFailed) return;   // waiting to restore the saved list
        if (!menuOpen && !namescan::Running()) return;   // only search while the menu is open
        if (!gAutoScanDone && gValidCount > 0 && !namescan::Running()) {
            gAutoScanDone = true;
            namescan::Start(namescan::Mode::MiiManager, gValidCount);
        } else if (gHeapScanDone && !namescan::Running() && namescan::CandidateCount() == 0) {
            gAutoGaveUp = true;
            Logger::log("No name list found automatically - try the Names tab\n");
        } else if (gAutoScanDone && !namescan::Running() && namescan::CandidateCount() == 0 && !gHeapScanDone) {
            gHeapScanDone = true;
            Logger::log("No names in the Mii manager - scanning all memory (menu must stay open)\n");
            namescan::Start(namescan::Mode::WholeHeap, gValidCount);
        } else if (gAutoScanDone && !namescan::Running() && namescan::CandidateCount() > 0 && !namescan::gTableBase) {
            if (namescan::AutoPick() >= 0) {
                RememberNameTable();
                gRefreshTimer = 0;
                Logger::log("Names picked automatically - check the Names tab if they look wrong\n");
            }
            gAutoGaveUp = true;   // whatever happened, the automatic attempt is over for this session
        }
    }

    // ---- Snapshot (everything I need for debugging, in one text file) --------------------------
    void SaveSnapshot() {
        static char out[48 * 1024];
        size_t o = 0;
        auto P = [&](const char *fmt, auto... a) {
            if (o < sizeof(out)) o += snprintf(out + o, sizeof(out) - o, fmt, a...);
        };
        P("LTD Trouble Menu snapshot\n");
        P("frame %u  ticks input %u / trouble-system %u\n", ltd::gFrame, ltd::gTickCount, ltd::gLogicTicks);
        P("mii mgr %p  valid slots %d\n", ltd::GetMiiMgr(), gValidCount);
        P("name table %p stride 0x%x mgr-offset 0x%lx shift %d auto %d\n", (void *) namescan::gTableBase,
          namescan::gTableStride, (long) namescan::TableOffsetFromMiiMgr(), ltd::gNameShift,
          (int) namescan::gAutoPicked);
        P("\n-- slots --\nidx  name                 trouble                  target f190 f194 comp\n");
        for (int i = 0; i < ltd::kMaxMii; i++) {
            auto &s = gSlots[i];
            if (!s.valid) continue;
            P("%3d  %-20s %-24s %6d %4x %4x %p\n", i, s.name, TroubleLabel(s.trouble), s.target, s.f190, s.f194,
              ltd::GetTroubleComponent(i));
        }
        P("\n-- name table candidates --\n");
        for (int i = 0; i < namescan::CandidateCount(); i++) {
            auto &c = namescan::GetCandidate(i);
            uintptr_t mgr = (uintptr_t) ltd::GetMiiMgr();
            P("[%d x 0x%x s%d] base %p mgr+0x%lx : %s\n", c.count, c.stride, c.score, (void *) c.base,
              (long) (mgr && c.base >= mgr ? c.base - mgr : 0), c.preview);
        }
        static char logCopy[16384];
        Logger::copy(logCopy, sizeof(logCopy));
        P("\n-- log --\n%s", logCopy);
        if (o > sizeof(out)) o = sizeof(out);
        bool ok = sd::WriteWhole(kStatePath, out, o);
        snprintf(gSnapshotMsg, sizeof(gSnapshotMsg), ok ? "Saved to sdmc/LTDTroubleMenu/state.txt"
                                                        : "Couldn't write to the SD card");
    }

    // ---- Look ---------------------------------------------------------------------------------
    void ApplyStyle() {
        ImGuiStyle &st = ImGui::GetStyle();
        ImGui::StyleColorsDark(&st);
        st.WindowRounding = 10; st.ChildRounding = 8; st.FrameRounding = 6; st.PopupRounding = 8;
        st.GrabRounding = 6; st.TabRounding = 6; st.ScrollbarRounding = 8;
        st.WindowPadding = ImVec2(14, 12); st.FramePadding = ImVec2(10, 6);
        st.ItemSpacing = ImVec2(10, 8); st.ItemInnerSpacing = ImVec2(8, 6);
        st.ScrollbarSize = 16; st.WindowBorderSize = 1; st.FrameBorderSize = 0;
        ImVec4 *c = st.Colors;
        const ImVec4 bg(0.09f, 0.10f, 0.13f, 0.96f), panel(0.14f, 0.15f, 0.20f, 1.f);
        const ImVec4 accent(0.98f, 0.55f, 0.35f, 1.f), accentHi(1.f, 0.66f, 0.47f, 1.f), accentLo(0.75f, 0.40f, 0.26f, 1.f);
        c[ImGuiCol_WindowBg] = bg;
        c[ImGuiCol_ChildBg] = ImVec4(0.07f, 0.08f, 0.10f, 1.f);
        c[ImGuiCol_PopupBg] = panel;
        c[ImGuiCol_Border] = ImVec4(0.30f, 0.32f, 0.40f, 0.6f);
        c[ImGuiCol_FrameBg] = panel;
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.20f, 0.22f, 0.28f, 1.f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.24f, 0.26f, 0.33f, 1.f);
        c[ImGuiCol_TitleBg] = ImVec4(0.12f, 0.13f, 0.17f, 1.f);
        c[ImGuiCol_TitleBgActive] = ImVec4(0.16f, 0.17f, 0.23f, 1.f);
        c[ImGuiCol_Button] = accentLo; c[ImGuiCol_ButtonHovered] = accent; c[ImGuiCol_ButtonActive] = accentHi;
        c[ImGuiCol_Header] = ImVec4(0.98f, 0.55f, 0.35f, 0.35f);
        c[ImGuiCol_HeaderHovered] = ImVec4(0.98f, 0.55f, 0.35f, 0.55f);
        c[ImGuiCol_HeaderActive] = ImVec4(0.98f, 0.55f, 0.35f, 0.75f);
        c[ImGuiCol_Tab] = panel; c[ImGuiCol_TabHovered] = accent; c[ImGuiCol_TabActive] = accentLo;
        c[ImGuiCol_CheckMark] = accentHi; c[ImGuiCol_SliderGrab] = accent; c[ImGuiCol_SliderGrabActive] = accentHi;
        c[ImGuiCol_NavHighlight] = accentHi;
        c[ImGuiCol_Separator] = ImVec4(0.30f, 0.32f, 0.40f, 0.6f);
    }

    void Heading(const char *t) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.72f, 0.55f, 1.f));
        ImGui::TextUnformatted(t);
        ImGui::PopStyleColor();
    }

    bool MatchesFilter(const TroubleDef &t) {
        if (gCategory > 0 && strcmp(t.category, kCategories[gCategory]) != 0) return false;
        if (gFilter[0]) {
            auto contains = [](const char *hay, const char *needle) {
                for (; *hay; hay++) {
                    const char *h = hay, *n = needle;
                    while (*h && *n && ((*h | 32) == (*n | 32))) { h++; n++; }
                    if (!*n) return true;
                }
                return false;
            };
            if (!contains(t.name, gFilter) && !contains(t.text, gFilter)) return false;
        }
        return true;
    }

    void MiiCombo(const char *label, int *sel, int exclude, bool allowNone) {
        const char *prev = *sel >= 0 ? gSlots[*sel].name : (allowNone ? "None" : "Choose a Mii");
        if (ImGui::BeginCombo(label, prev, ImGuiComboFlags_HeightLarge)) {
            if (allowNone && ImGui::Selectable("None", *sel < 0)) *sel = -1;
            for (int i = 0; i < ltd::kMaxMii; i++) {
                if (!gSlots[i].valid || i == exclude) continue;
                char l[96];
                snprintf(l, sizeof(l), "%s##m%d", gSlots[i].name, i);
                if (ImGui::Selectable(l, *sel == i)) *sel = i;
                ImGui::SameLine(ImGui::GetContentRegionAvail().x * 0.55f);
                ImGui::TextDisabled("%s", TroubleLabel(gSlots[i].trouble));
            }
            ImGui::EndCombo();
        }
    }

    // ---- Tabs ---------------------------------------------------------------------------------
    void DrawGiveTab() {
        float w = ImGui::GetContentRegionAvail().x;
        if (!ltd::gGameOk) {
            ImGui::TextColored(ImVec4(1.f, 0.5f, 0.42f, 1.f), "This game version isn't supported by this build of the mod.");
            ImGui::TextWrapped("To keep your game safe, the trouble features are switched off. "
                               "The game probably updated - the mod needs updating for the new version.");
            return;
        }
        Heading("1. Mii");
        ImGui::SetNextItemWidth(w * 0.6f);
        MiiCombo("##mii", &gSelMii, -1, false);
        if (gSelMii >= 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("current: %s", TroubleLabel(gSlots[gSelMii].trouble));
            int busySec = 0;
            if (ltd::IsBusy(gSelMii, &busySec)) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(1.f, 0.8f, 0.4f, 1.f), "busy (%ds)", busySec);
            }
        }

        Heading("2. Trouble");
        ImGui::SetNextItemWidth(w * 0.3f);
        ImGui::Combo("##cat", &gCategory, kCategories, IM_ARRAYSIZE(kCategories));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(w * 0.4f);
        ImGui::InputTextWithHint("##search", "search...", gFilter, sizeof(gFilter));

        float listH = ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() * 4.6f;
        if (listH < 120) listH = 120;
        if (ImGui::BeginListBox("##troubles", ImVec2(-1, listH))) {
            for (int i = 0; i < kTroubleCount; i++) {
                const auto &t = kTroubles[i];
                if (!MatchesFilter(t)) continue;
                char l[24]; snprintf(l, sizeof(l), "##t%d", i);
                if (ImGui::Selectable(l, gSelTrouble == i, 0, ImVec2(0, ImGui::GetTextLineHeight()))) gSelTrouble = i;
                ImGui::SameLine(0, 0);
                ImGui::TextUnformatted(t.name);
                ImGui::SameLine(w * 0.32f);
                ImGui::TextDisabled("%s", t.text);
            }
            ImGui::EndListBox();
        }

        const TroubleDef *t = gSelTrouble >= 0 ? &kTroubles[gSelTrouble] : nullptr;
        bool needsTarget = t && t->targets > 0;
        Heading("3. Target");
        if (needsTarget) {
            ImGui::SetNextItemWidth(w * 0.6f);
            MiiCombo("##target", &gSelTarget, gSelMii, true);
        } else {
            ImGui::TextDisabled(t ? "This trouble doesn't use a target." : "Pick a trouble first.");
        }

        bool ready = gSelMii >= 0 && t;
        ImGui::BeginDisabled(!ready);
        if (ImGui::Button("Give bubble", ImVec2(ltd::IsWaiting() ? w * 0.7f : -1, ImGui::GetFrameHeight() * 1.6f))) {
            if (ltd::QueueGiveTrouble(gSelMii, t->hash, needsTarget ? gSelTarget : -1)) {
                snprintf(gStatus, sizeof(gStatus), "%s -> %s", t->name, gSlots[gSelMii].name);
                ltd::gResultState = 1;
                snprintf(ltd::gResult, sizeof(ltd::gResult), "Sending...");
            } else
                snprintf(gStatus, sizeof(gStatus), "Still processing the last request...");
        }
        ImGui::EndDisabled();
        if (ltd::IsWaiting()) {
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(-1, ImGui::GetFrameHeight() * 1.6f))) ltd::CancelRequest();
        }
        if (gStatus[0]) ImGui::TextDisabled("%s", gStatus);
        if (ltd::gResultState) {
            ImVec4 col = ltd::gResultState == 2 ? ImVec4(0.45f, 1.f, 0.5f, 1.f)
                       : ltd::gResultState == 3 ? ImVec4(1.f, 0.5f, 0.42f, 1.f) : ImVec4(1.f, 0.9f, 0.5f, 1.f);
            ImGui::PushStyleColor(ImGuiCol_Text, col);
            ImGui::SameLine();
            ImGui::TextWrapped("%s", ltd::gResult);
            ImGui::PopStyleColor();
        }
    }

    void DrawLogTab() {
        if (ImGui::Button("Save snapshot")) SaveSnapshot();
        ImGui::SameLine();
        if (ImGui::Button("Clear")) Logger::clear();
        ImGui::SameLine();
        ImGui::Checkbox("Auto-scroll", &gLogAutoScroll);
        ImGui::TextDisabled(Logger::sdOk() ? "Also written to: <Eden folder>/sdmc/LTDTroubleMenu/log.txt"
                                           : "SD card not available - log is only shown here");
        if (gSnapshotMsg[0]) ImGui::TextDisabled("%s", gSnapshotMsg);
        ImGui::BeginChild("log", ImVec2(-1, -1), true, ImGuiWindowFlags_HorizontalScrollbar);
        static char logCopy[16384];
        Logger::copy(logCopy, sizeof(logCopy));
        ImGui::TextUnformatted(logCopy);
        if (gLogAutoScroll) ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();
    }

    void DrawNamesTab() {
        if (namescan::gTableBase) {
            ImGui::Text("Using name list: stride 0x%x, Mii-manager offset 0x%lx%s", namescan::gTableStride,
                        (long) namescan::TableOffsetFromMiiMgr(), namescan::gAutoPicked ? " (picked automatically)" : "");
        } else {
            ImGui::TextUnformatted("No name list chosen yet.");
        }
        ImGui::SetNextItemWidth(160);
        if (ImGui::InputInt("Index shift", &ltd::gNameShift)) {
            gSet.nameShift = ltd::gNameShift; gSettingsDirty = true; gRefreshTimer = 0;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(if names are off by one Mii)");

        ImGui::BeginDisabled(namescan::Running());
        if (ImGui::Button("Scan Mii manager")) namescan::Start(namescan::Mode::MiiManager, gValidCount);
        ImGui::SameLine();
        if (ImGui::Button("Scan all memory (slow)")) namescan::Start(namescan::Mode::WholeHeap, gValidCount);
        ImGui::SameLine();
        if (ImGui::Button("Forget saved names")) {
            namescan::gTableBase = 0; gSet.nameStride = 0; gSettingsDirty = true;
            gAutoScanDone = false; gHeapScanDone = false; gAutoGaveUp = false; gRefreshTimer = 0;
        }
        ImGui::EndDisabled();
        if (namescan::Running()) ImGui::ProgressBar(namescan::Progress(), ImVec2(-1, 0));
        ImGui::TextDisabled("Click the list that shows your Miis' names. It's remembered for next time.");

        if (ImGui::BeginListBox("##cands", ImVec2(-1, -1))) {
            for (int i = 0; i < namescan::CandidateCount(); i++) {
                auto &c = namescan::GetCandidate(i);
                char l[220];
                snprintf(l, sizeof(l), "[%d x 0x%x  score %d] %s##c%d", c.count, c.stride, c.score, c.preview, i);
                bool sel = namescan::gTableBase == c.base && namescan::gTableStride == c.stride;
                if (ImGui::Selectable(l, sel)) { namescan::Use(c); RememberNameTable(); gRefreshTimer = 0; }
            }
            ImGui::EndListBox();
        }
    }

    double gMoneyNow = 0, gMoneySet = 0;
    bool gMoneyRestoreTried = false;
    char gMoneyMsg[160] = "";

    u32 ToCents(double v) {
        if (!(v >= 0)) v = 0;   // also catches NaN
        if (v > 999999.99) v = 999999.99;
        return (u32) (v * 100.0 + 0.5);
    }

    // Controller-friendly amount entry: one up/down pair per digit (######.##).
    void MoneyDial(const char *id, double *value) {
        u32 c = ToCents(*value);
        int digits[8];
        u32 t = c;
        for (int i = 7; i >= 0; i--) { digits[i] = t % 10; t /= 10; }
        ImGui::PushID(id);
        ImGui::BeginGroup();
        float bw = ImGui::GetFrameHeight() * 1.1f;
        for (int i = 0; i < 8; i++) {
            if (i == 6) { ImGui::SameLine(); ImGui::TextUnformatted("."); }
            if (i) ImGui::SameLine();
            ImGui::BeginGroup();
            ImGui::PushID(i);
            u32 place = 1; for (int k = 7; k > i; k--) place *= 10;
            if (ImGui::Button("+", ImVec2(bw, 0))) c = digits[i] == 9 ? c - 9 * place : c + place;
            char d[2] = {(char) ('0' + digits[i]), 0};
            float pad = (bw - ImGui::CalcTextSize(d).x) / 2;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad);
            ImGui::TextUnformatted(d);
            if (ImGui::Button("-", ImVec2(bw, 0))) c = digits[i] == 0 ? c + 9 * place : c - place;
            ImGui::PopID();
            ImGui::EndGroup();
        }
        ImGui::EndGroup();
        ImGui::PopID();
        *value = c / 100.0;
    }

    void MoneyRemember() {
        size_t sz[8]; uintptr_t of[8];
        int n = moneyscan::Locations(sz, of, 8);
        gSet.moneyN = n;
        for (int i = 0; i < n; i++) { gSet.moneyRegSize[i] = sz[i]; gSet.moneyRegOff[i] = of[i]; }
        gSettingsDirty = true;
    }

    void DrawMoneyTab() {
        float w = ImGui::GetContentRegionAvail().x;
        static bool remembered = false;
        static int rememberedCount = -1;
        if (!moneyscan::Has()) remembered = false;
        if (remembered && moneyscan::Count() != rememberedCount) remembered = false;
        if (!remembered && moneyscan::Has()) {
            rememberedCount = moneyscan::Count();
            remembered = true;
            MoneyRemember();
            u32 v = 0; moneyscan::Read(&v); gMoneySet = v / 100.0;
            if (!gMoneyMsg[0] || strstr(gMoneyMsg, "Saved money") == nullptr)
                snprintf(gMoneyMsg, sizeof(gMoneyMsg), "Found it! The location is saved for next time.");
        }
        if (!gMoneyRestoreTried && gValidCount > 0) {
            gMoneyRestoreTried = true;
            size_t sz[8]; uintptr_t of[8];
            for (int i = 0; i < gSet.moneyN; i++) { sz[i] = gSet.moneyRegSize[i]; of[i] = gSet.moneyRegOff[i]; }
            if (gSet.moneyN && moneyscan::Restore(sz, of, gSet.moneyN))
                snprintf(gMoneyMsg, sizeof(gMoneyMsg), "Saved money location loaded - check the amount below matches your game.");
        }

        u32 cur;
        if (moneyscan::Has() && moneyscan::Read(&cur)) {
            Heading("Money found");
            ImGui::Text("Current money: %u.%02u", cur / 100, cur % 100);
            if (moneyscan::Count() > 1)
                ImGui::TextDisabled("(the game keeps %d copies of it - all of them get changed)", moneyscan::Count());
            ImGui::TextDisabled("If this doesn't match the game, press \"Start over\" below.");
            ImGui::Separator();
            Heading("Set money");
            MoneyDial("setdial", &gMoneySet);
            ImGui::SetNextItemWidth(w * 0.35f);
            ImGui::InputDouble("##set", &gMoneySet, 0, 0, "%.2f");
            ImGui::SameLine();
            if (ImGui::Button("Set")) {
                u32 c = ToCents(gMoneySet);
                if (moneyscan::SetAll(c)) snprintf(gMoneyMsg, sizeof(gMoneyMsg), "Money set to %u.%02u. "
                    "It may only show after the game refreshes the screen.", c / 100, c % 100);
            }
            auto quick = [&](const char *label, double add) {
                if (ImGui::Button(label)) {
                    u32 now = 0; moneyscan::Read(&now);
                    double v = add < 0 ? 999999.99 : now / 100.0 + add;
                    u32 c = ToCents(v);
                    moneyscan::SetAll(c);
                    snprintf(gMoneyMsg, sizeof(gMoneyMsg), "Money set to %u.%02u.", c / 100, c % 100);
                }
                ImGui::SameLine();
            };
            quick("+1,000", 1000); quick("+10,000", 10000); quick("+100,000", 100000); quick("Max", -1);
            ImGui::NewLine();
        } else {
            Heading("Find your money");
            ImGui::TextWrapped("1. Type the money you have right now (exactly as the game shows it) and press Find.");
            ImGui::TextWrapped("2. Spend or earn some money in the game, type the new amount and press Refine.");
            ImGui::TextWrapped("3. Repeat step 2 until only one match is left.");
            ImGui::Spacing();
            MoneyDial("nowdial", &gMoneyNow);
            ImGui::SetNextItemWidth(w * 0.35f);
            ImGui::InputDouble("Current money", &gMoneyNow, 0, 0, "%.2f");
            ImGui::BeginDisabled(moneyscan::Running());
            if (ImGui::Button("Find")) { moneyscan::Start(ToCents(gMoneyNow)); gMoneyMsg[0] = 0; }
            ImGui::SameLine();
            ImGui::BeginDisabled(moneyscan::Count() <= 0);
            if (ImGui::Button("Refine")) moneyscan::Refine(ToCents(gMoneyNow));
            ImGui::EndDisabled();
            ImGui::EndDisabled();
            ImGui::Checkbox("My game doesn't show cents (match any cents)", &moneyscan::gAnyCents);
            if (moneyscan::Running()) ImGui::ProgressBar(moneyscan::Progress(), ImVec2(-1, 0));
            int n = moneyscan::Count();
            if (!moneyscan::Running() && moneyscan::Truncated())
                ImGui::TextColored(ImVec4(1.f, 0.8f, 0.4f, 1.f),
                    "Too many matches to keep them all. Pick a less common amount (spend a bit first) and press Find again.");
            if (n >= 0 && !moneyscan::Running()) {
                if (n == 0) ImGui::TextColored(ImVec4(1.f, 0.5f, 0.42f, 1.f), "No matches. Check the amount and press Find again.");
                else ImGui::Text("%d match%s%s", n, n == 1 ? "" : "es", moneyscan::Truncated() ? " (and more)" : "");
                if (n > 1 && n <= moneyscan::kMaxWrite) {
                    ImGui::TextDisabled("Few enough to set directly, but refining once more is safer:");
                    MoneyDial("setdial2", &gMoneySet);
                    ImGui::SetNextItemWidth(w * 0.35f);
                    ImGui::InputDouble("##set2", &gMoneySet, 0, 0, "%.2f");
                    ImGui::SameLine();
                    if (ImGui::Button("Set all")) {
                        u32 c = ToCents(gMoneySet);
                        moneyscan::SetAll(c);
                        snprintf(gMoneyMsg, sizeof(gMoneyMsg), "Set %d matches to %u.%02u - if the game's money changed, "
                                 "use Refine with that amount to narrow it to one.", n, c / 100, c % 100);
                    }
                }
            }
        }
        if (gMoneyMsg[0]) { ImGui::Spacing(); ImGui::TextWrapped("%s", gMoneyMsg); }
        ImGui::Spacing();
        if (ImGui::SmallButton("Start over")) {
            moneyscan::Reset(); gSet.moneyN = 0; gSettingsDirty = true; gMoneyMsg[0] = 0;
        }
        ImGui::TextDisabled("The search only runs while this menu is open.");
    }

    void DrawSettingsTab() {
        Heading("Look");
        ImGui::SetNextItemWidth(300);
        if (ImGui::SliderFloat("UI scale", &gSet.scale, 0.8f, 2.2f, "%.2f")) gSettingsDirty = true;
        ImVec2 disp = ImGui::GetIO().DisplaySize;
        ImGui::TextUnformatted("Window size:");
        ImGui::SameLine();
        auto sizeBtn = [&](const char *n, float fw, float fh) {
            if (ImGui::Button(n)) {
                gSet.winW = disp.x * fw; gSet.winH = disp.y * fh; gSettingsDirty = true;
                ImGui::SetWindowSize(ImVec2(gSet.winW, gSet.winH));
                ImGui::SetWindowPos(ImVec2((disp.x - gSet.winW) / 2, (disp.y - gSet.winH) / 2));
            }
            ImGui::SameLine();
        };
        sizeBtn("Medium", 0.6f, 0.75f);
        sizeBtn("Large", 0.8f, 0.9f);
        sizeBtn("Full screen", 0.98f, 0.96f);
        ImGui::NewLine();

        Heading("Behaviour");
        if (ImGui::Checkbox("Stop what the Mii is doing before giving a bubble", &ltd::gInterruptBusy)) {
            gSet.interrupt = ltd::gInterruptBusy; gSettingsDirty = true;
        }
        if (ImGui::Checkbox("Keep retrying until the Mii takes it (it must be at home)", &ltd::gRetryUntilHome)) {
            gSet.retry = ltd::gRetryUntilHome; gSettingsDirty = true;
        }
        ImGui::Separator();
        ImGui::TextDisabled(sd::Ready() ? "Settings are saved to sdmc/LTDTroubleMenu/settings.txt"
                                        : "SD card not available - settings won't be saved");
        ImGui::TextDisabled("Open/close the menu: hold ZL + press ZR");
    }

    void DrawDebugTab() {
        ImGui::Text("Game ticks: input %u / trouble-system %u   frame %u", ltd::gTickCount, ltd::gLogicTicks, ltd::gFrame);
        ImGui::Text("Mii slots found: %d", gValidCount);
        ImGui::Checkbox("Monitor: log the game's own trouble activity", &ltd::gMonitor);
        ImGui::Checkbox("Process requests on any thread", &ltd::gRunOnAnyThread);
        ImGui::Checkbox("Direct generate (debug: creates the trouble but no bubble)", &ltd::gUseDirectGenerate);
        ImGui::Checkbox("Force-clear if the old bubble won't go away", &ltd::gForceClearField);
        ImGui::Checkbox("Write target Mii into the trouble after generating", &ltd::gWriteTarget);

        ImGui::Separator();
        Heading("All Miis");
        if (ImGui::BeginTable("miis", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV,
                              ImVec2(-1, -1))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("#"); ImGui::TableSetupColumn("Name"); ImGui::TableSetupColumn("Trouble");
            ImGui::TableSetupColumn("Target"); ImGui::TableSetupColumn("f190"); ImGui::TableSetupColumn("f194");
            ImGui::TableSetupColumn("Busy");
            ImGui::TableHeadersRow();
            for (int i = 0; i < ltd::kMaxMii; i++) {
                auto &s = gSlots[i];
                if (!s.valid) continue;
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("%d", i);
                ImGui::TableNextColumn(); ImGui::TextUnformatted(s.name);
                ImGui::TableNextColumn(); ImGui::TextUnformatted(TroubleLabel(s.trouble));
                ImGui::TableNextColumn(); ImGui::Text("%d", s.target);
                ImGui::TableNextColumn(); ImGui::Text("%x", s.f190);
                ImGui::TableNextColumn(); ImGui::Text("%x", s.f194);
                int bs = 0;
                ImGui::TableNextColumn();
                if (ltd::IsBusy(i, &bs)) ImGui::Text("%ds", bs); else ImGui::TextDisabled("-");
            }
            ImGui::EndTable();
        }
    }

    // ---- Main draw ----------------------------------------------------------------------------
    void DrawMenu() {
        static bool styled = false;
        if (!styled) { ApplyStyle(); styled = true; }
        if (!gSettingsLoaded) LoadSettings();

        bool open = InputHelper::isInputToggled();
        if (open) { namescan::Step(); moneyscan::Step(); }    // scanning pauses while the menu is closed
        ltd::gFrame++;
        if (ltd::gFrame % 30 == 0) Logger::flushToSd();
        if (gSettingsDirty && ltd::gFrame % 60 == 0) SaveSettings();

        if (--gRefreshTimer <= 0) { RefreshSlots(); AutoNames(open); gRefreshTimer = open ? 20 : 600; }

        ImGuiIO &io = ImGui::GetIO();
        io.FontGlobalScale = gSet.scale;

        // small status pill while waiting for a Mii, even with the menu closed
        if (!open) {
            if (!gEverOpened || ltd::IsWaiting()) {
                ImGui::SetNextWindowPos(ImVec2(10, 10));
                ImGui::SetNextWindowBgAlpha(0.75f);
                ImGui::Begin("##hint", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav);
                if (ltd::IsWaiting()) ImGui::Text("Trouble Menu: waiting for the Mii to be home (%ds)", ltd::gRetrySeconds);
                else ImGui::TextUnformatted("Trouble Menu loaded - hold ZL + press ZR");
                ImGui::End();
            }
            return;
        }
        gEverOpened = true;

        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        ImVec2 disp = io.DisplaySize;
        float ww = gSet.winW > 0 ? gSet.winW : disp.x * 0.62f;
        float wh = gSet.winH > 0 ? gSet.winH : disp.y * 0.86f;
        ImGui::SetNextWindowSize(ImVec2(ww, wh), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2((disp.x - ww) / 2, (disp.y - wh) / 2), ImGuiCond_FirstUseEver);
        ImGui::Begin("Trouble Menu   (ZL + ZR to close)", nullptr, ImGuiWindowFlags_NoCollapse);
        if (ImGui::BeginTabBar("tabs")) {
            if (ImGui::BeginTabItem("Give bubble")) { DrawGiveTab(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Log")) { DrawLogTab(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Money")) { DrawMoneyTab(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Names")) { DrawNamesTab(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Settings")) { DrawSettingsTab(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Debug")) { DrawDebugTab(); ImGui::EndTabItem(); }
            ImGui::EndTabBar();
        }
        ImVec2 cur = ImGui::GetWindowSize();
        if (gSet.winW > 0 && (cur.x != gSet.winW || cur.y != gSet.winH)) {
            gSet.winW = cur.x; gSet.winH = cur.y; gSettingsDirty = true;
        }
        ImGui::End();
    }
}

extern "C" void exl_main(void *x0, void *x1) {
    exl::hook::Initialize();
    ltd::SetGameThread();
    ltd::InstallHooks();
    nvnImGui::InstallHooks();
    nvnImGui::addDrawFunc(DrawMenu);
}

extern "C" NORETURN void exl_exception_entry() {
    EXL_ABORT(0x420);
}
