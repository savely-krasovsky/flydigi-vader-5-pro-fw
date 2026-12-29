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

# A board comparison needs just the candidate headers. Building an image
# takes the complete platform, including its reset code and linker scripts.
PLATFORM := sdk
BR23_LIB := $(F5_TOOLS)/br23
DEPFLAGS := -MMD -MP
SDK_HEADERS_ONLY ?= 0
ifneq ($(SDK_HEADERS_ONLY),0)
ifneq ($(SDK_HEADERS_ONLY),1)
$(error Set SDK_HEADERS_ONLY to 0 or 1)
endif
ifeq ($(strip $(SDK_ROOT)),)
$(error SDK_HEADERS_ONLY=1 needs SDK_ROOT pointing to a JieLi release)
endif
endif
BOARD_PROBES := check-sdk-board check-sdk-headers check-sdk-spi check-sdk-charge check-sdk-clock
ifneq ($(and $(strip $(SDK_ROOT)),$(filter-out $(BOARD_PROBES),$(or $(MAKECMDGOALS),all))),)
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
JIELI := $(KIT)
include compat/jieli.mk
endif
endif

# A second kit may contain older files than the objects already in OUT.
# Remember the paths as well as the modification times.
# An archive unpacked over the same path may restore old modification times.
# The inode change time still records the replacement.
ifdef KIT_INPUTS
KIT_ID := $(firstword $(shell find -L $(KIT_INPUTS) -type f -printf '%p %i %C@ %s\n' | LC_ALL=C sort | sha256sum))
endif
TOOL_PATHS := $(strip $(abspath $(F5_TOOLS) $(PI32_CLANG) $(PLATFORM) $(JIELI) $(BR23_LIB)) $(KIT_ID))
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
	@printf '%s\n' $(TOOL_PATHS) > $@

COMPILE_RULES := Makefile sdk.mk $(if $(JIELI),compat/jieli.mk) $(TOOLS_FILE)
SOURCE_LIST := $(OUT)/.sources
# Keep object names independent of the location of the input tree.
sdk_objects = $(patsubst $(PLATFORM)/%.c,$(OUT)/sdk/%.o,$(1))
include sdk.mk

# Registries follow link order. USB polls before the kernel idle targets.
# Early init runs the crystal settings, event service and SD file system
# in that order. wildcard sorts each directory separately.
APP ?= apps/gamepad
DIRS := base cpu/br23 driver usb kernel system storage
PLATFORM_SOURCES := $(wildcard $(addprefix $(PLATFORM)/,$(addsuffix /*.c,$(DIRS))))
APP_SOURCES := $(wildcard $(APP)/*.c $(APP)/*/*.c)
ALL_SOURCES := $(strip $(PLATFORM_SOURCES) $(APP_SOURCES) $(BT_SOURCES))
PLATFORM_OBJECTS := $(call sdk_objects,$(PLATFORM_SOURCES))
APP_OBJECTS := $(APP_SOURCES:%.c=$(OUT)/%.o)
STARTUP := $(OUT)/sdk/kernel/switch.o $(OUT)/sdk/kernel/reset.o
OBJECTS := $(PLATFORM_OBJECTS) $(APP_OBJECTS) $(STARTUP)

TARGET_FLAGS := -target pi32v2 -mcpu=r3
DEBUG_FLAGS := -g -Xclang -fdebug-compilation-dir -Xclang ./si -fdebug-prefix-map=$(abspath $(PLATFORM))/=sdk/
CFLAGS := $(TARGET_FLAGS) -Oz $(DEBUG_FLAGS) -std=c11 -ffreestanding -fno-common \
          -ffunction-sections -fdata-sections -mllvm -pi32v2-enable-rep-memop \
          -Wall -Wextra -Wmissing-prototypes -Werror -I. $(JIELI_FLAGS) -I$(PLATFORM) -isystem $(BIN)../include
# Clang resolves its builtin headers through the toolchain's physical path.
ifneq ($(realpath $(F5_TOOLS)),)
CFLAGS += -fdebug-prefix-map=$(realpath $(F5_TOOLS))/=./work/toolchain/
endif

# Low RAM starts at address zero, so a null packet or link is still a place to
# write to. The controller of the SDK does so, before it asserts.
$(addprefix $(OUT)/sdk/btctrler/,le_tx.o le_submit.o le_connection.o radio_test_rx.o radio_test_tx.o): \
    CFLAGS += -fallow-pointer-null
# context_irq has saved every register, so stack_switch must save none.
$(OUT)/sdk/kernel/stack.o: CFLAGS += -mllvm -force-attribute=stack_switch:naked

# Static patterns keep a missing source in another SDK from resolving
# to a file of the same name in the bundled one.
define compile
@mkdir -p $(@D)
$(PI32_CLANG) $(CFLAGS) $(DEPFLAGS) -c $< -o $@
endef

$(PLATFORM_OBJECTS) $(BT_OBJECTS) $(SDK_OBJECTS): $(OUT)/sdk/%.o: $(PLATFORM)/%.c $(COMPILE_RULES)
	$(compile)

$(APP_OBJECTS) $(BOARD_ABI): $(OUT)/%.o: %.c $(COMPILE_RULES)
	$(compile)

$(STARTUP): $(OUT)/sdk/%.o: $(PLATFORM)/%.S $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) $(TARGET_FLAGS) -MMD -MP -c $< -o $@

# Load the R3 archive members before assigning the mask ROM aliases.
RUNTIME := $(addprefix $(BIN)../lib/r3/,libc.a libcompiler-rt.a)
ROM_SCRIPT := $(or $(JIELI_ROM),$(PLATFORM)/linker/rom.ld)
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
LINK_INPUTS := $(SOURCE_LIST) $(BOARD_ABI) $(BT_LIBS) $(SDK_INPUTS) $(RUNTIME) tools/relocations.py \
               $(ROM_SCRIPT) $(wildcard $(PLATFORM)/linker/*.ld)

# $(1) is the objects. A changed list of sources links again, because the
# list of an earlier build no longer matches.
define link
$(LINK) $(foreach name,$(LIBCALLS),-u $(name)) $(RUNTIME) -T $(ROM_SCRIPT) -T $(PLATFORM)/linker/image.ld \
    -Map $(@:.elf=.map) -o $@ $(1) \
    --whole-archive $(BT_LIBS) --no-whole-archive $(SDK_INPUTS)
$(PYTHON) tools/relocations.py $@
endef

# A different pair of input archives can be older than either ELF.
BUILD_LIST := $(strip $(ALL_SOURCES) $(abspath $(BT_LIBS)))
ifneq ($(BUILD_LIST),$(strip $(file <$(SOURCE_LIST))))
.PHONY: $(SOURCE_LIST)
endif
$(SOURCE_LIST):
	@mkdir -p $(@D)
	@printf '%s\n' $(BUILD_LIST) > $@

.PHONY: all image
all: image
image: $(OUT)/si.bin

$(OUT)/si.elf: $(OBJECTS) $(LINK_INPUTS)
	$(call link,$(OBJECTS))

$(OUT)/%.bin: $(OUT)/%.elf tools/image.py
	$(PYTHON) tools/image.py $< $@

# clang-tidy with the project's checks. PI32v2 is not a target of clang, so it
# reads the sources as Thumb code of the old Arm ABI, in which va_list is a
# plain pointer as here. tools/lint.h stands in for the compiler's builtins.
# Each file is a target of its own, so that -j runs them side by side.
CLANG_TIDY ?= clang-tidy
LINTED := $(ALL_SOURCES) $(filter-out $(PLATFORM)/lib/curve.c,$(wildcard $(PLATFORM)/lib/*.c))
TIDY_FLAGS := --target=arm-none-eabi -mcpu=cortex-m3 -mthumb -mabi=apcs-gnu -std=c11 -ffreestanding \
              -Wall -Wextra -Wno-unknown-pragmas -Wno-unknown-attributes -I. $(JIELI_FLAGS) -I$(PLATFORM) -include tools/lint.h \
              -isystem $(abspath $(BIN)../include)
LINT_TARGETS := $(addprefix lint/,$(LINTED))
.PHONY: lint lint-layers $(LINT_TARGETS) compile-commands
lint: lint-layers $(LINT_TARGETS)
lint-layers:
	$(PYTHON) -B tools/check-layers.py --sdk "$(PLATFORM)"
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
lint/apps/gamepad/bt/sdp_database.c: private TIDY_CHECKS := --checks=-bugprone-*,-cert-*,-misc-*,-readability-*

compile-commands:
	@$(PYTHON) -B ../tools/compile-commands.py si $(LINTED) -- $(TIDY_FLAGS)

# Firmware-only checkouts can omit the comparison and emulator tests.
include $(wildcard tests/Makefile.inc)

ifdef READ_DEPS
-include $(OBJECTS:.o=.d) $(BT_OBJECTS:.o=.d) $(SDK_OBJECTS:.o=.d) $(DEV_OBJECTS:.o=.d) $(BOARD_ABI:.o=.d) $(OUT)/sdk/uECC.d
endif
