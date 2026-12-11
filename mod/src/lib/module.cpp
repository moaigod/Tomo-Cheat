#include "common.hpp"

#include "program/setting.hpp"

struct ModuleName {
    int unknown;
    int name_length;
    char name[EXL_MODULE_NAME_LEN + 1];
};

__attribute__((section(".nx-module-name"), used))
extern const ModuleName s_ModuleName;
__attribute__((section(".nx-module-name"), used))
const ModuleName s_ModuleName = {.unknown = 0, .name_length = EXL_MODULE_NAME_LEN, .name = EXL_MODULE_NAME};