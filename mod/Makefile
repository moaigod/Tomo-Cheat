# Builds subsdk9 (exlaunch module) for Tomodachi Life: Living the Dream with a stock aarch64 GCC
# (Debian/Ubuntu: apt install g++-aarch64-linux-gnu liblz4-dev). No devkitPro needed.
TITLE_ID := 010051F0207B2000
CROSS    := aarch64-linux-gnu-
CXX      := $(CROSS)g++
CC       := $(CROSS)gcc
BUILD    := build

INCLUDES := -Isrc -Isrc/lib -Isrc/program -Iimgui -Igen \
            -INintendoSDK -INintendoSDK/nn -INintendoSDK/nvn -INintendoSDK/nvnTool

ARCH     := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mno-outline-atomics -fPIC -fvisibility=hidden
DEFS     := -D__SWITCH__ -D__RTLD_6XX__ -DNNSDK=1 -DEXL_LOAD_KIND=Module -DEXL_LOAD_KIND_ENUM=EXL_LOAD_KIND_MODULE \
            -DEXL_PROGRAM_ID=0x$(TITLE_ID) -DIMGUI_USER_CONFIG='"imgui_backend/nvn_imgui_config.h"' \
            -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0
COMMON   := -MMD -MP -O2 -g -Wall -Wno-unused-variable -Wno-unused-function -ffunction-sections -fdata-sections \
            -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-plt \
            $(ARCH) $(DEFS) $(INCLUDES)
CFLAGS   := $(COMMON) -std=gnu17
CXXFLAGS := $(COMMON) -std=gnu++23 -fno-rtti -fno-exceptions -fno-threadsafe-statics -Wno-invalid-offsetof
ASFLAGS  := $(ARCH)

SRCS_CPP := $(shell find src imgui -name '*.cpp')
SRCS_C   := $(shell find src -name '*.c')
SRCS_S   := $(shell find src -name '*.s')
OBJS     := $(SRCS_CPP:%.cpp=$(BUILD)/%.o) $(SRCS_C:%.c=$(BUILD)/%.o) $(SRCS_S:%.s=$(BUILD)/%.o)

LDFLAGS  := -nostdlib -nostartfiles -shared -Wl,-T,module/subsdk9.ld -Wl,--export-dynamic -Wl,--gc-sections \
            -Wl,--build-id=sha1 -Wl,-init=exl_module_init -Wl,--exclude-libs=ALL -Wl,-z,nodynamic-undefined-weak \
            -Wl,--no-undefined-version -Wl,-z,max-page-size=0x1000

all: $(BUILD)/subsdk9

gen/imgui_bin.h: romfs/ShaderData/imgui.bin tools/gen_shader_header.py
	@mkdir -p gen; python3 tools/gen_shader_header.py $< $@

# every object may include the generated headers
$(OBJS): gen/imgui_bin.h gen/troubles.h

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@); $(CXX) $(CXXFLAGS) -c $< -o $@
$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@); $(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/%.o: %.s
	@mkdir -p $(dir $@); $(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/subsdk9.elf: $(OBJS)
	$(CXX) $(LDFLAGS) $(OBJS) -lgcc -o $@

tools/elf2nso-bin: tools/elf2nso/elf2nso.c tools/elf2nso/sha256.c
	gcc -O2 -o $@ tools/elf2nso/elf2nso.c tools/elf2nso/sha256.c -Itools/elf2nso -llz4

$(BUILD)/subsdk9: $(BUILD)/subsdk9.elf tools/elf2nso-bin
	tools/elf2nso-bin $< $@

package: $(BUILD)/subsdk9
	@rm -rf $(BUILD)/pkg; mkdir -p "$(BUILD)/pkg/LTD Trouble Menu/exefs"
	cp $(BUILD)/subsdk9 "$(BUILD)/pkg/LTD Trouble Menu/exefs/subsdk9"
	cp ../package/README.txt "$(BUILD)/pkg/LTD Trouble Menu/README.txt"
	cd $(BUILD)/pkg && zip -qr ../LTD-Trouble-Menu.zip "LTD Trouble Menu"
	@echo "-> $(BUILD)/LTD-Trouble-Menu.zip"

clean:
	rm -rf $(BUILD) gen/imgui_bin.h tools/elf2nso-bin

-include $(OBJS:.o=.d)
.PHONY: all clean package
