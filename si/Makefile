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
# A second kit may contain older files than the objects already in OUT.
# Remember the paths as well as the modification times.
TOOL_PATHS := $(abspath $(F5_TOOLS) $(PI32_CLANG))
TOOLS_FILE := $(OUT)/.toolchain
ifneq ($(TOOL_PATHS),$(strip $(file <$(TOOLS_FILE))))
.PHONY: $(TOOLS_FILE)
endif
$(TOOLS_FILE): ../tools/toolchain.env $(PI32_CLANG)
	@mkdir -p $(@D)
	@printf '%s\n' $(TOOL_PATHS) > $@

COMPILE_RULES := Makefile sdk.mk $(TOOLS_FILE)
SOURCE_LIST := $(OUT)/.sources
include sdk.mk

# Registries follow link order. USB polls before the kernel idle targets.
# Early init runs the crystal settings, event service and SD file system
# in that order. wildcard sorts each directory separately.
APP ?= apps/gamepad
DIRS := $(addprefix sdk/,base cpu/br23 driver usb kernel system storage)
SOURCES := $(wildcard $(addsuffix /*.c,$(DIRS)) $(APP)/*.c $(APP)/*/*.c)
ALL_SOURCES := $(strip $(SOURCES) $(BT_SOURCES))
OBJECTS := $(SOURCES:%.c=$(OUT)/%.o) $(OUT)/sdk/kernel/switch.o $(OUT)/sdk/kernel/reset.o

TARGET_FLAGS := -target pi32v2 -mcpu=r3
CFLAGS := $(TARGET_FLAGS) -Oz -g -fdebug-prefix-map=$(abspath ..)=. -std=c11 -ffreestanding -fno-common \
          -ffunction-sections -fdata-sections -mllvm -pi32v2-enable-rep-memop \
          -Wall -Wextra -Wmissing-prototypes -Werror -I. -Isdk -isystem $(BIN)../include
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

$(OUT)/%.o: %.c $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) $(CFLAGS) -MMD -MP -c $< -o $@

$(OUT)/%.o: %.S $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) $(TARGET_FLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d) $(BT_OBJECTS:.o=.d)

# Load the R3 archive members before assigning the mask ROM aliases.
RUNTIME := $(addprefix $(BIN)../lib/r3/,libc.a libcompiler-rt.a)
LIBCALLS := abs memcmp memcpy memset strchr strcmp strcpy strlen __adddf3 __fixdfsi \
            __fixunsdfsi __floatsidf __floatunsidf __muldf3 __subdf3

# The plugin compiles the LLVM IR in the two vendor archives.
# Flash-to-RAM calls wrap at the 25-bit PC boundary, which the linker takes for
# an overflow. tools/relocations.py checks where each of them really goes, from
# the relocation records that the ELF retains. The raw image starts at the reset
# vector, so no segment may include the ELF header.
LINK = $(BIN)lto-wrapper -L$(OUT) -Lsdk --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
       --plugin-opt=-data-sections --plugin-opt=obj-path=$@.lto.o \
       --gc-sections --dont-complain-call-overflow --emit-relocs --nmagic
LINK_INPUTS := $(SOURCE_LIST) $(BT_LIBS) $(SDK_INPUTS) $(RUNTIME) tools/relocations.py $(wildcard sdk/linker/*.ld)

# $(1) is the objects. A changed list of sources links again, because the
# list of an earlier build no longer matches.
define link
$(LINK) $(foreach name,$(LIBCALLS),-u $(name)) $(RUNTIME) -T sdk/linker/image.ld \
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
LINTED := $(ALL_SOURCES) $(filter-out sdk/lib/curve.c,$(wildcard sdk/lib/*.c))
TIDY_FLAGS := --target=arm-none-eabi -mcpu=cortex-m3 -mthumb -mabi=apcs-gnu -std=c11 -ffreestanding \
              -Wall -Wextra -Wno-unknown-pragmas -Wno-unknown-attributes -I. -Isdk -include tools/lint.h \
              -isystem $(abspath $(BIN)../include)
LINT_TARGETS := $(addprefix lint/,$(LINTED))
.PHONY: lint lint-layers $(LINT_TARGETS) compile-commands
lint: lint-layers $(LINT_TARGETS)
lint-layers:
	$(PYTHON) -B tools/check-layers.py
	$(PYTHON) -B tools/test_check_layers.py
$(LINT_TARGETS): lint/%:
	@$(CLANG_TIDY) --quiet --warnings-as-errors='*' $(TIDY_CHECKS) $* -- $(TIDY_FLAGS)
# The service records nest macros that repeat their arguments. The checks that
# walk the whole syntax tree do not get through them.
lint/apps/gamepad/bt/sdp_database.c: private TIDY_CHECKS := --checks=-bugprone-*,-cert-*,-misc-*,-readability-*

compile-commands:
	@$(PYTHON) -B ../tools/compile-commands.py si $(LINTED) -- $(TIDY_FLAGS)

# Firmware-only checkouts can omit the comparison and emulator tests.
include $(wildcard tests/Makefile.inc)
