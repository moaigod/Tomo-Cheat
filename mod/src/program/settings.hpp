#pragma once
// Menu settings: parse/format sd:/LTDTroubleMenu/settings.txt. Header-only so it can be tested on a PC.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Settings {
    float scale = 1.3f;
    float winW = 0, winH = 0;           // 0 = automatic
    long nameOff = 0;                   // signed offset from the Mii manager
    unsigned nameStride = 0;            // 0 = no saved name list
    unsigned long nameRegOff = 0;       // offset inside its memory region
    unsigned long nameRegSize = 0;      // size of that region
    int nameShift = 0;
    bool retry = true;
    bool interrupt = true;
    int moneyN = 0;                     // saved money copies
    unsigned long moneyRegSize[8] = {}, moneyRegOff[8] = {};

    // Pull everything back into a sane range (bad/edited files must never break the menu).
    void Clamp() {
        if (!(scale >= 0.7f && scale <= 2.5f)) scale = 1.3f;
        if (!(winW == 0 || (winW >= 200 && winW <= 8000))) winW = 0;
        if (!(winH == 0 || (winH >= 150 && winH <= 8000))) winH = 0;
        if (winW == 0 || winH == 0) winW = winH = 0;
        if (nameStride > 0x10000 || (nameStride & 1)) nameStride = 0;
        if (nameShift < -70 || nameShift > 70) nameShift = 0;
        if (moneyN < 0 || moneyN > 8) moneyN = 0;
        for (int i = 0; i < moneyN; i++)
            if (!moneyRegSize[i] || moneyRegOff[i] + 4 > moneyRegSize[i]) { moneyN = 0; break; }
        if (nameStride && nameRegSize && nameRegOff >= nameRegSize) nameRegSize = 0;
    }
};

// Parses in place (modifies buf). Unknown keys and malformed lines are ignored.
inline void ParseSettings(char *buf, Settings &s) {
    char *save = nullptr;
    for (char *line = strtok_r(buf, "\r\n", &save); line; line = strtok_r(nullptr, "\r\n", &save)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char *k = line, *v = eq + 1;
        if (!strcmp(k, "scale")) s.scale = strtof(v, nullptr);
        else if (!strcmp(k, "winw")) s.winW = strtof(v, nullptr);
        else if (!strcmp(k, "winh")) s.winH = strtof(v, nullptr);
        else if (!strcmp(k, "nameoff")) s.nameOff = strtol(v, nullptr, 0);
        else if (!strcmp(k, "namestride")) s.nameStride = (unsigned) strtoul(v, nullptr, 0);
        else if (!strcmp(k, "nameregoff")) s.nameRegOff = strtoul(v, nullptr, 0);
        else if (!strcmp(k, "nameregsize")) s.nameRegSize = strtoul(v, nullptr, 0);
        else if (!strcmp(k, "nameshift")) s.nameShift = (int) strtol(v, nullptr, 0);
        else if (!strcmp(k, "retry")) s.retry = strtol(v, nullptr, 0) != 0;
        else if (!strcmp(k, "interrupt")) s.interrupt = strtol(v, nullptr, 0) != 0;
        else if (!strcmp(k, "money")) {                 // money=size:off,size:off,...
            s.moneyN = 0;
            const char *q = v;
            while (*q && s.moneyN < 8) {
                char *e;
                unsigned long sz = strtoul(q, &e, 0);
                if (e == q || *e != ':') break;
                const char *q2 = e + 1;
                unsigned long of = strtoul(q2, &e, 0);
                if (e == q2) break;
                s.moneyRegSize[s.moneyN] = sz; s.moneyRegOff[s.moneyN] = of; s.moneyN++;
                if (*e != ',') break;
                q = e + 1;
            }
        }
    }
    s.Clamp();
}

inline int FormatSettings(const Settings &s, char *buf, size_t size) {
    int n = snprintf(buf, size,
                     "scale=%.2f\nwinw=%.0f\nwinh=%.0f\nnameoff=%ld\nnamestride=0x%x\nnameregoff=0x%lx\n"
                     "nameregsize=0x%lx\nnameshift=%d\nretry=%d\ninterrupt=%d\nmoney=",
                     s.scale, s.winW, s.winH, s.nameOff, s.nameStride, s.nameRegOff, s.nameRegSize, s.nameShift,
                     (int) s.retry, (int) s.interrupt);
    for (int i = 0; i < s.moneyN && n >= 0 && (size_t) n < size - 48; i++)
        n += snprintf(buf + n, size - n, "%s0x%lx:0x%lx", i ? "," : "", s.moneyRegSize[i], s.moneyRegOff[i]);
    if (n >= 0 && (size_t) n < size - 2) n += snprintf(buf + n, size - n, "\n");
    if (n < 0) n = 0;
    if ((size_t) n >= size) n = (int) size - 1;
    return n;
}
