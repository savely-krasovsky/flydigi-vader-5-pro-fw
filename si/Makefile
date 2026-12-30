# SI companion of the Vader 5 Pro, a JieLi BR23. The Makefile at the top of the
# repository runs this one with the paths of the machine.
SHELL := sh
.DELETE_ON_ERROR:
.DEFAULT_GOAL := all

include ../tools/toolchain.env

# tools/setup.sh installs the compiler and the libraries here.
F5_TOOLS ?= ../work/toolchain
PI32_CLANG ?= $(abspath $(F5_TOOLS)/jieli-linux-toolchains-$(F5_JIELI_VERSION)/pi32v2/bin/clang)
export PI32_CLANG
WORK := ../work/si
PYTHON ?= $(or $(wildcard ../work/venv/bin/python),python3)
BIN := $(dir $(PI32_CLANG))
# Say what is missing before make reports a rule it cannot find.
ifeq ($(wildcard $(PI32_CLANG)),)
$(error No JieLi compiler $(F5_JIELI_VERSION) in "$(F5_TOOLS)". Run tools/setup.sh; "make doctor" lists what is missing)
endif
OUT ?= out

# Interface comparisons need just the candidate headers. Building an image
# takes the complete platform, including its reset code and linker scripts.
PLATFORM := sdk
SOUNDBOX ?= $(abspath $(F5_TOOLS)/$(F5_SOUNDBOX_DIR))
DEPFLAGS := -MD -MP
SDK_HEADERS_ONLY ?= 0
ifneq ($(SDK_HEADERS_ONLY),0)
ifneq ($(SDK_HEADERS_ONLY),1)
$(error Set SDK_HEADERS_ONLY to 0 or 1)
endif
ifeq ($(strip $(SDK_ROOT)),)
$(error SDK_HEADERS_ONLY=1 needs SDK_ROOT pointing to a JieLi release)
endif
endif
SDK_PROBES := check-sdk-app check-sdk-board check-sdk-headers check-sdk-spi check-sdk-charge check-sdk-clock
SDK_PROBES += check-sdk-spi-driver
ifneq ($(and $(strip $(SDK_ROOT)),$(filter-out $(SDK_PROBES),$(or $(MAKECMDGOALS),all))),)
KIT := $(abspath $(SDK_ROOT))
ifneq ($(words $(KIT)),1)
$(error Use a path without spaces for SDK_ROOT)
endif
ifneq ($(wildcard $(KIT)/linker/image.ld),)
ifeq ($(SDK_HEADERS_ONLY),1)
$(error SDK_HEADERS_ONLY=1 is only for a JieLi release)
endif
PLATFORM := $(KIT)
KIT_INPUTS := $(KIT)
else
ifneq ($(and $(filter 0,$(SDK_HEADERS_ONLY)),$(wildcard $(KIT)/apps/soundbox/version.c)),)
SOUNDBOX := $(KIT)
BR23_DIRS := $(KIT)/include_lib/liba/br23
else
JIELI := $(KIT)
include tests/sdk/jieli.mk
endif
endif
endif

# A binary SDK keeps the original vendor archives alongside the SI libraries.
PREBUILT := $(wildcard $(PLATFORM)/liba/br23)
ifneq ($(PREBUILT),)
ifneq ($(wildcard $(PLATFORM)/kernel/reset.S),)
$(error Mixed SI sources and binary SDK in $(PLATFORM). Unpack br23-sdk into a separate directory)
endif
BR23_DIRS := $(PLATFORM)/include_lib/liba/br23
KIT_INPUTS := $(PLATFORM)
endif

# A kit must supply one complete pair. Soundbox ships the speed build,
# AC63 the size build. Neither may be left over from a previous unpack.
ifneq ($(BR23_DIRS),)
BR23_FILES := btctrler.a crypto_toolbox_Osize.a crypto_toolbox_Ospeed.a
BR23_ARCHIVES := $(foreach d,$(BR23_DIRS),$(wildcard $(addprefix $(d)/,$(BR23_FILES))))
BR23_LIB := $(sort $(patsubst %/,%,$(dir $(BR23_ARCHIVES))))
BR23_TOOLBOX := $(notdir $(filter-out %/btctrler.a,$(BR23_ARCHIVES)))
ifneq ($(or $(word 2,$(BR23_LIB)),$(word 2,$(BR23_TOOLBOX))),)
$(error Mixed BR23 archives in $(BR23_LIB). Unpack one release into an empty directory)
endif
ifneq ($(words $(BR23_ARCHIVES)),2)
$(error Missing BR23 archives under $(KIT)$(if $(JIELI),. Set SDK_HEADERS_ONLY=1 to keep the installed pair))
endif
else
BR23_LIB := $(F5_TOOLS)/$(F5_BR23_DIR)
BR23_TOOLBOX := $(F5_BR23_TOOLBOX)
endif
VENDOR_LIBS := $(addprefix $(BR23_LIB)/,btctrler.a $(BR23_TOOLBOX))
ifeq ($(PREBUILT),)
# A source build can use installed libraries even with external headers.
KIT_INPUTS += $(abspath $(wildcard $(VENDOR_LIBS) $(SOUNDBOX) $(PLATFORM)/patches $(PLATFORM)/include))
ROM_SCRIPT := $(or $(JIELI_ROM),$(SOUNDBOX)/cpu/br23/maskrom_stubs.ld)
else
ROM_SCRIPT := $(PLATFORM)/linker/rom.ld
endif

JIELI_HEADERS := $(if $(PREBUILT),$(abspath $(PLATFORM))/include_lib/jieli,$(or $(JIELI),$(SOUNDBOX))/include_lib)
ifeq ($(wildcard $(JIELI_HEADERS)/system/generic/typedef.h),)
$(error Missing $(JIELI_HEADERS)/system/generic/typedef.h. Run tools/setup.sh or use a complete BR23 SDK)
endif
PATCHED_HEADERS := $(if $(PREBUILT),$(abspath $(PLATFORM))/include_lib/patched,$(abspath $(OUT))/soundbox/include_lib)
PATCHED_SUMS := $(if $(PREBUILT),,$(PLATFORM)/patches/headers.sha256)
BOARD_ABI := $(if $(wildcard tests/sdk/board.c),$(OUT)/tests/sdk/board.o)

# An archive unpacked over the same path may restore old modification times.
# The inode change time still records the replacement. A nested output
# directory must not make the build depend on its own stamp.
input_id = $(if $(1),$(firstword $(shell find -L $(1) -path "$(abspath $(OUT))" -prune -o \
           -type f -printf '%p %i %C@ %s\n' | LC_ALL=C sort | sha256sum)))
KIT_ID := $(call input_id,$(KIT_INPUTS))
# A shared struct can change while the names of all its accessors stay the
# same. Rebuild both sides of the interface, even after restoring old dates.
# Hash local and vendor paths separately so a relocated kit has the same ID.
header_files = find -L . -path ./jieli -prune -o -path ./patched -prune -o -name '*.h'
header_sums = (cd "$(1)" && $(header_files) -print0 | LC_ALL=C sort -z | xargs -0r sha256sum)
# The source tree records the expected hashes before make stages the patched
# headers. A packaged SDK carries the resulting files themselves.
public_id = { $(call header_sums,$(1)); $(if $(3),cat "$(3)",$(call header_sums,$(1)/patched)); \
              $(call header_sums,$(2)); } | sha256sum
PUBLIC_ID := $(firstword $(shell $(call public_id,$(PLATFORM)/include_lib,$(JIELI_HEADERS),$(PATCHED_SUMS))))
TOOL_PATHS := $(strip $(abspath $(F5_TOOLS) $(PI32_CLANG) $(PLATFORM) $(JIELI_HEADERS) $(BR23_LIB)) \
                     $(KIT_ID) $(PUBLIC_ID))
TOOLS_FILE := $(OUT)/.toolchain
ifneq ($(TOOL_PATHS),$(strip $(file <$(TOOLS_FILE))))
.PHONY: $(TOOLS_FILE)
else
# An older SDK may no longer exist. Its dependency files name its sources.
READ_DEPS := yes
endif
$(TOOLS_FILE): ../tools/toolchain.env $(PI32_CLANG)
	@mkdir -p $(@D)
	@$(RM) $(OUT)/sdk/*/*.d $(OUT)/sdk/*/*/*.d
	@$(RM) $(OUT)/liba/br23/switch.d $(OUT)/liba/br23/reset.d
	@printf '%s\n' $(TOOL_PATHS) > $@

COMPILE_RULES := Makefile sdk.mk $(if $(JIELI),tests/sdk/jieli.mk) $(TOOLS_FILE)
SOURCE_LIST := $(OUT)/.sources
include sdk.mk

# JieLi selects a project in apps/ with APP_CASE. A standalone example
# can name its own directory with APP and omit the project Makefile.
APP_CASE ?= gamepad
APP ?= apps/$(APP_CASE)
APP_RULES := $(wildcard $(APP)/Makefile)
APP_INCLUDES := -iquote $(APP)/include -iquote $(APP)/board/br23 -iquote $(APP)
APP_DIRS := *
include $(APP_RULES)
APP_SOURCES := $(wildcard $(APP)/*.c $(foreach dir,$(APP_DIRS),$(APP)/$(dir)/*.c))
APP_OBJECTS := $(APP_SOURCES:%.c=$(OUT)/%.o)
APP_CONFIG := $(filter $(OUT)/$(APP)/lib_config/%,$(APP_OBJECTS))

TARGET_FLAGS := -target pi32v2 -mcpu=r3
DEBUG_FLAGS := -g -Xclang -fdebug-compilation-dir -Xclang si -fdebug-prefix-map=$(abspath $(PLATFORM))/=sdk/
DEBUG_FLAGS += -fdebug-prefix-map=$(JIELI_HEADERS)/=jieli/ -fdebug-prefix-map=$(PATCHED_HEADERS)/=patched/
# Keep the same public include path for applications and the SDK itself.
# Only the SDK compilation rule adds the directories with private headers.
jieli_headers = -idirafter $(1) -idirafter $(1)/system -idirafter $(1)/system/generic \
                -idirafter $(1)/driver/cpu/br23
sdk_headers = -include $(1)/base/jieli.h -iquote $(1) -iquote $(3) -iquote $(3)/driver/cpu/br23 $(call jieli_headers,$(2))
PUBLIC_INCLUDES := $(call sdk_headers,$(abspath $(PLATFORM))/include_lib,$(JIELI_HEADERS),$(PATCHED_HEADERS))

# Only the command table imports the vendor event codes. Earphone omits this header.
ifneq ($(wildcard $(JIELI_HEADERS)/btstack/bluetooth.h),)
$(OUT)/sdk/btstack/commands.o: private PUBLIC_INCLUDES := \
    $(call jieli_headers,$(JIELI_HEADERS)) -idirafter $(abspath $(PLATFORM))/include_lib
endif
CFLAGS = $(TARGET_FLAGS) -Oz $(DEBUG_FLAGS) -std=gnu11 -ffreestanding -fno-common \
          -ffunction-sections -fdata-sections -mllvm -pi32v2-enable-rep-memop \
          -Wall -Wextra -Wmissing-prototypes -Werror $(PUBLIC_INCLUDES) \
          -isystem $(realpath $(BIN)../include)
# Clang resolves its builtin headers through the toolchain's physical path.
ifneq ($(realpath $(F5_TOOLS)),)
CFLAGS += -fdebug-prefix-map=$(realpath $(F5_TOOLS))/=./work/toolchain/
endif

# Clang records the input name verbatim in STT_FILE. Compile from each
# source tree with relative names, but keep targets relative to Make.
define compile
@mkdir -p $(@D)
$(PI32_CLANG) $(CFLAGS) $(DEPFLAGS) $(2) -MT $@ -c $(or $(1),$<) -o $(abspath $@)
endef

SDK_FLAGS := -working-directory $(abspath $(PLATFORM)) -iquote $(abspath $(PLATFORM)) -fdebug-prefix-map=./=sdk/
$(PLATFORM_OBJECTS) $(BT_OBJECTS) $(SDK_OBJECTS): $(OUT)/sdk/%.o: $(PLATFORM)/%.c $(COMPILE_RULES)
	$(call compile,./$*.c,$(SDK_FLAGS))

# An application carries its board and its own headers wherever it is built.
$(APP_OBJECTS): CFLAGS += $(APP_INCLUDES)
# The vendor archives read the application's constants during LTO.
$(APP_CONFIG): CFLAGS += -flto
$(APP_OBJECTS) $(BOARD_ABI): $(OUT)/%.o: %.c $(COMPILE_RULES)
	$(compile)
$(APP_OBJECTS): $(APP_RULES)
$(APP_OBJECTS) $(BOARD_ABI) $(PLATFORM_OBJECTS) $(BT_OBJECTS) $(SDK_OBJECTS): | $(STAGED)

# Load the R3 archive members before assigning the mask ROM aliases.
RUNTIME := $(addprefix $(BIN)../lib/r3/,libc.a libcompiler-rt.a)
LIBCALLS := abs memcmp memcpy memset strchr strcmp strcpy strlen __adddf3 __fixdfsi \
            __fixunsdfsi __floatsidf __floatunsidf __muldf3 __subdf3

# The plugin compiles the LLVM IR in the two vendor archives.
# Flash-to-RAM calls wrap at the 25-bit PC boundary, which the linker takes for
# an overflow. tools/relocations.py checks where each of them really goes, from
# the relocation records that the ELF retains. The raw image starts at the reset
# vector, so no segment may include the ELF header.
LINK = $(BIN)lto-wrapper -L$(OUT) -L$(PLATFORM) --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
       --plugin-opt=-data-sections --plugin-opt=obj-path=$@.lto.o \
       --gc-sections --dont-complain-call-overflow --emit-relocs --nmagic
LINK_INPUTS := $(SOURCE_LIST) $(BOARD_ABI) $(SDK_LIBS) $(VENDOR_LIBS) $(RUNTIME) tools/relocations.py flash.ld \
               $(ROM_SCRIPT) $(wildcard $(PLATFORM)/linker/*.ld)

# The linker emits all LTO code at the first LLVM IR input. Group the
# library configuration with support.a after the native objects.
define link
$(LINK) $(foreach name,$(LIBCALLS),-u $(name)) $(RUNTIME) -T $(ROM_SCRIPT) -T flash.ld \
    -T $(PLATFORM)/linker/image.ld -Map $(@:.elf=.map) -o $@ \
    --whole-archive $(PLATFORM_LIB) --no-whole-archive $(filter-out $(APP_CONFIG),$(1)) \
    --whole-archive $(BT_LIBS) $(STARTUP) $(APP_CONFIG) $(SUPPORT_LIB) --no-whole-archive $(VENDOR_LIBS) \
    $(if $(BR23_SELECTED),--whole-archive $(BR23_SELECTED) --no-whole-archive)
$(PYTHON) tools/relocations.py $@
endef

# Replacing a board ROM map or an external archive can preserve its old
# modification time. Only the link needs to see the new contents.
LINK_ID := $(call input_id,$(wildcard flash.ld $(ROM_SCRIPT) $(if $(strip $(BT_LIB_DIR)),$(BT_LIBS))))
BUILD_LIST := $(strip $(APP_SOURCES) $(abspath $(BT_LIBS) $(ROM_SCRIPT)) $(LINK_ID))
ifneq ($(BUILD_LIST),$(strip $(file <$(SOURCE_LIST))))
.PHONY: $(SOURCE_LIST)
endif
$(SOURCE_LIST):
	@mkdir -p $(@D)
	@printf '%s\n' $(BUILD_LIST) > $@

.PHONY: all app image
all app: image
image: $(OUT)/si.bin

$(OUT)/si.elf: $(APP_OBJECTS) $(LINK_INPUTS)
	$(call link,$(APP_OBJECTS))

$(OUT)/%.bin: $(OUT)/%.elf tools/image.py
	$(PYTHON) tools/image.py $< $@

# clang-tidy with the project's checks. PI32v2 is not a target of clang, so it
# reads the sources as Thumb code of the old Arm ABI, in which va_list is a
# plain pointer as here. PI32v2's size_t is unsigned long. tools/lint.h
# stands in for the compiler's builtins.
# Each file is a target of its own, so that -j runs them side by side.
CLANG_TIDY ?= clang-tidy
SDK_LINTED := $(SDK_SOURCES) $(filter-out $(PLATFORM)/lib/curve.c,$(wildcard $(PLATFORM)/lib/*.c))
TIDY_FLAGS := --target=arm-none-eabi -mcpu=cortex-m3 -mthumb -mabi=apcs-gnu -std=gnu11 -ffreestanding \
              -U__SIZE_TYPE__ -D__SIZE_TYPE__='unsigned long' \
              -Wall -Wextra -Wno-unknown-pragmas -Wno-unknown-attributes $(PUBLIC_INCLUDES) \
              -include tools/lint.h -isystem $(abspath $(BIN)../include)
LINT_TARGETS := $(addprefix lint/,$(SDK_LINTED) $(APP_SOURCES))
$(addprefix lint/,$(APP_SOURCES)): private TIDY_FLAGS += $(APP_INCLUDES)
$(addprefix lint/,$(SDK_LINTED)): private TIDY_FLAGS += -iquote $(PLATFORM)
PORT_LINT := $(addprefix lint/,$(PORT_SOURCES))
PORT_TIDY_FLAGS := -DCONFIG_CPU_BR23 -D__GCC_PI32V2__ \
    -DCONFIG_FREE_RTOS_ENABLE $(SB_ADC) $(SB_HEADERS) $(SB_USB)
$(PORT_LINT): private TIDY_FLAGS += $(PORT_TIDY_FLAGS)
# The port checks both sets of declarations even when their parameter names differ.
$(PORT_LINT): private TIDY_CHECKS := --checks=-readability-redundant-declaration,-readability-inconsistent-declaration-parameter-name
$(LINT_TARGETS) compile-commands: | $(STAGED)
.PHONY: lint lint-layers $(LINT_TARGETS) compile-commands
lint: lint-layers $(LINT_TARGETS)
lint-layers:
	$(PYTHON) -B tools/check-layers.py --sdk "$(PLATFORM)" --app "$(APP)"
	$(PYTHON) -B tools/test_check_layers.py
# clang-tidy normally inherits its settings from the directory of the
# source file. An external SDK needs the same checks as the bundled copy.
ifneq ($(PLATFORM),sdk)
LINT_CONFIG := $(OUT)/si-tidy.yaml
$(LINT_CONFIG): .clang-tidy ../.clang-tidy Makefile
	@mkdir -p $(@D)
	@# Save just the inherited check list. LLVM 18 cannot parse some of its own default options.
	$(CLANG_TIDY) --dump-config -- | sed -n '/^Checks:/p' > $@
	@test -s $@
LINT_OPTIONS := --config-file=$(LINT_CONFIG) --header-filter='.*\.h$$'
$(LINT_TARGETS): | $(LINT_CONFIG)
endif
$(LINT_TARGETS): lint/%:
	@$(CLANG_TIDY) $(LINT_OPTIONS) --quiet --warnings-as-errors='*' $(TIDY_CHECKS) $* -- $(TIDY_FLAGS)
# The service records nest macros that repeat their arguments. The checks that
# walk the whole syntax tree do not get through them.
lint/$(APP)/bt/sdp_database.c: private TIDY_CHECKS := --checks=-bugprone-*,-cert-*,-misc-*,-readability-*

compile-commands:
	@$(PYTHON) -B ../tools/compile-commands.py si $(filter-out $(PORT_SOURCES),$(SDK_LINTED)) -- \
	    $(TIDY_FLAGS) -iquote $(PLATFORM) \
	    $(if $(PORT_SOURCES),--next $(PORT_SOURCES) -- $(TIDY_FLAGS) -iquote $(PLATFORM) $(PORT_TIDY_FLAGS)) \
	    --next $(APP_SOURCES) -- $(TIDY_FLAGS) $(APP_INCLUDES)

# Firmware-only checkouts can omit the comparison and emulator tests.
include $(wildcard tests/Makefile.inc)

ifdef READ_DEPS
-include $(APP_OBJECTS:.o=.d) $(DEV_OBJECTS:.o=.d) $(BOARD_ABI:.o=.d)
ifeq ($(PREBUILT),)
-include $(PORT_OBJECTS:.o=.d) $(PLATFORM_OBJECTS:.o=.d) $(STARTUP:.o=.d) $(BT_OBJECTS:.o=.d) $(SDK_OBJECTS:.o=.d) $(OUT)/sdk/uECC.d
endif
endif
