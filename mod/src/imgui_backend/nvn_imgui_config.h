#pragma once

#include "lib.hpp"
// A failed ImGui check is logged instead of aborting: a menu glitch must never take the game down.
void ImGuiAssertFailed(const char *expr, const char *file, int line);
#define IM_ASSERT(_EXPR) do { if (!(_EXPR)) ImGuiAssertFailed(#_EXPR, __FILE__, __LINE__); } while (0)