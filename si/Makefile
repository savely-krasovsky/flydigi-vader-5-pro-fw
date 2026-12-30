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
DEPFLAGS := -MD -MP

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
# Clang resolves its builtin and C library headers through the physical
# toolchain path even if the compiler directory is a symlink.
PI32_HEADERS := -isystem $(realpath $(BIN)../include) \
    -fdebug-prefix-map=$(realpath $(BIN)../..)/=./work/toolchain/jieli-linux-toolchains-$(F5_JIELI_VERSION)/
DEBUG_FLAGS := -g -Xclang -fdebug-compilation-dir -Xclang si -fdebug-prefix-map=$(abspath $(PLATFORM))/=sdk/
# The binary kit merges the staged and vendor headers in this directory.
DEBUG_FLAGS += $(foreach dir,$(JIELI_HEADERS) $(PATCHED_HEADERS),-fdebug-prefix-map=$(dir)/=sdk/include_lib/jieli/)
# Keep the same public include path for applications and the SDK itself.
# Only the SDK compilation rule adds the directories with private headers.
jieli_headers = -idirafter $(1) -idirafter $(1)/system -idirafter $(1)/system/generic \
                -idirafter $(1)/driver/cpu/br23
sdk_headers = -include $(1)/base/jieli.h -iquote $(1) $(if $(3),-iquote $(3) -iquote $(3)/driver/cpu/br23) \
              $(call jieli_headers,$(2))
PUBLIC_INCLUDES := $(call sdk_headers,$(abspath $(PLATFORM))/include_lib,$(JIELI_HEADERS),$(PATCHED_HEADERS))

# Only the command table imports the vendor event codes. Earphone omits this header.
ifneq ($(wildcard $(JIELI_HEADERS)/btstack/bluetooth.h),)
$(OUT)/sdk/btstack/commands.o: private PUBLIC_INCLUDES := \
    $(call jieli_headers,$(JIELI_HEADERS)) -idirafter $(abspath $(PLATFORM))/include_lib
endif
CFLAGS = $(TARGET_FLAGS) -Oz $(DEBUG_FLAGS) -std=gnu11 -ffreestanding -fno-common \
          -ffunction-sections -fdata-sections -mllvm -pi32v2-enable-rep-memop \
          -Wall -Wextra -Wmissing-prototypes -Werror $(PUBLIC_INCLUDES) \
          $(PI32_HEADERS)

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
$(APP_OBJECTS): $(OUT)/%.o: %.c $(COMPILE_RULES) $(APP_RULES)
	$(compile)
$(APP_OBJECTS) $(PLATFORM_OBJECTS) $(BT_OBJECTS) $(SDK_OBJECTS): | $(STAGED)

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
LINK_INPUTS := $(SOURCE_LIST) $(SDK_LIBS) $(VENDOR_LIBS) $(RUNTIME) tools/relocations.py flash.ld \
               $(ROM_SCRIPT) $(wildcard $(PLATFORM)/linker/*.ld)

# Soundbox registers early initcalls in link order, with CPU setup before
# board hooks and library services last. The first LLVM IR input anchors
# all LTO code, so put the library configuration with support.a at the end.
define link
$(LINK) $(foreach name,$(LIBCALLS),-u $(name)) $(RUNTIME) -T $(ROM_SCRIPT) -T flash.ld \
    -T $(PLATFORM)/linker/image.ld -Map $(@:.elf=.map) -o $@ \
    $(ARCH_SETUP) $(filter-out $(APP_CONFIG),$(1)) --whole-archive $(PLATFORM_LIB) $(BT_LIBS) \
    $(STARTUP) $(APP_CONFIG) $(SUPPORT_LIB) $(BR23_SELECTED) \
    --no-whole-archive $(BR23_LIB)/$(BR23_TOOLBOX)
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
tidy_flags = --target=arm-none-eabi -mcpu=cortex-m3 -mthumb -mabi=apcs-gnu -std=gnu11 -ffreestanding \
              -U__SIZE_TYPE__ -D__SIZE_TYPE__='unsigned long' \
              -Wall -Wextra -Wno-unknown-pragmas -Wno-unknown-attributes $(1) \
              -include tools/lint.h -isystem $(abspath $(BIN)../include)
TIDY_FLAGS := $(call tidy_flags,$(PUBLIC_INCLUDES))
LINT_TARGETS := $(addprefix lint/,$(SDK_LINTED) $(APP_SOURCES))
$(addprefix lint/,$(APP_SOURCES)): private TIDY_FLAGS += $(APP_INCLUDES)
$(addprefix lint/,$(SDK_LINTED)): private TIDY_FLAGS += -iquote $(PLATFORM)
PORT_LINT := $(addprefix lint/,$(PORT_SOURCES))
port_tidy_flags = $(call tidy_flags) $(SB_DEFINES) $(PORT_FLAGS.$(1)) -iquote $(PLATFORM) $(PORT_HEADERS)
$(PORT_LINT): private TIDY_FLAGS = $(call port_tidy_flags,$*)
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
	    $(foreach src,$(PORT_SOURCES),--next $(src) -- $(call port_tidy_flags,$(src))) \
	    $(foreach name,$(patsubst $(SB)/%.o,%,$(SB_OBJECTS)),\
	        --next $(SB)/$(name).c -- $(call tidy_flags) $(SB_DEFINES) $(call sb_flags,$(name))) \
	    --next $(APP_SOURCES) -- $(TIDY_FLAGS) $(APP_INCLUDES)

# Firmware-only checkouts can omit the comparison and emulator tests.
include $(wildcard tests/Makefile.inc)

ifdef READ_DEPS
-include $(APP_OBJECTS:.o=.d) $(DEV_OBJECTS:.o=.d)
ifeq ($(PREBUILT),)
-include $(PORT_OBJECTS:.o=.d) $(PLATFORM_OBJECTS:.o=.d) $(STARTUP:.o=.d) $(BT_OBJECTS:.o=.d) $(SDK_OBJECTS:.o=.d) $(OUT)/sdk/uECC.d
endif
endif
