# SI companion of the Vader 5 Pro, a JieLi BR23. The Makefile at the top of the
# repository runs this one with the paths of the machine and SDK=1.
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
ifneq ($(filter image check-image compare-image check-development practical verify,$(MAKECMDGOALS)),)
SDK ?= 1
endif
# Say what is missing before make reports a rule it cannot find.
ifeq ($(wildcard $(PI32_CLANG)),)
$(error No JieLi compiler $(F5_JIELI_VERSION) in "$(F5_TOOLS)". Run tools/setup.sh; "make doctor" lists what is missing)
endif
include sdk/Makefile.inc
OUT ?= out

DIRS := base bluetooth driver feedback input lighting link profile reconstruction storage switch system usb
SOURCES := $(sort $(wildcard $(addsuffix /*.c,$(DIRS))))
HEADERS := $(sort $(wildcard $(addsuffix /*.h,$(DIRS))))

include reconstruction/objects.mk
include reconstruction/compiler.mk
include reconstruction/exports.mk

COMPILE_RULES := Makefile reconstruction/objects.mk reconstruction/compiler.mk
# Keep the PI32v2 link event's argument cursor stack-relative. Run the
# scalar optimizer once, then lower the local address directly to machine code.
$(OUT)/bluetooth/link_event.o: bluetooth/link_event.c tools/cursor.py $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) $(CFLAGS) $(OPT) -MMD -MP -MT $@ -MF $(@:.o=.d) -S -emit-llvm $< -o $(@:.o=.ll)
	$(PYTHON) tools/cursor.py < $(@:.o=.ll) > $(@:.o=.local.ll)
	$(PI32_CLANG) -target pi32v2 -mcpu=r3 -ffunction-sections $(OPT) -Xclang -disable-llvm-passes \
	    -x ir -c $(@:.o=.local.ll) -o $@

# Schedule the C tasks before assembly. Changed code falls back to native
# Clang objects, including their register allocation and full DWARF.
$(OUT)/bluetooth/host.o: private SCHEDULER := host_schedule
$(OUT)/link/bluetooth.o: private SCHEDULER := bluetooth_schedule
$(OUT)/bluetooth/host.o: tools/host_schedule.py
$(OUT)/link/bluetooth.o: tools/bluetooth_schedule.py
$(addprefix $(OUT)/,bluetooth/host.o link/bluetooth.o): $(OUT)/%.o: %.c tools/task_assembly.py \
        tools/predicate.py $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) $(CFLAGS) $(OPT) -MMD -MP -MT $@ -MF $(@:.o=.d) -S $< -o $(@:.o=.s)
	$(PYTHON) -m tools.$(SCHEDULER) < $(@:.o=.s) > $(@:.o=.scheduled.s)
	@if test -s $(@:.o=.scheduled.s); then \
	    $(PI32_CLANG) -target pi32v2 -mcpu=r3 -c $(@:.o=.scheduled.s) -o $@; \
	else \
	    $(PI32_CLANG) $(CFLAGS) $(OPT) -c $< -o $@; \
	fi

# Optimize each LMP dispatcher separately. Including either in the main LTO
# changes the order of functions in the controller archive. A relocatable
# LTO link would reserve a PIC register on R3. Keep the compiler's object
# with all references intact for the normal, strict final link.
# The slave also exports three helpers and a format string in their own
# sections. Inline its local handlers and share short voice response tails.
$(OUT)/bluetooth/lmp_slave.o: LMP_LINK_FLAGS := --plugin-opt=-function-sections \
    --plugin-opt=-data-sections --plugin-opt=-inline-threshold=1500 --plugin-opt=-tail-merge-size=2 \
    -u lmp_supports_ssp -u lmp_calculate_key -u lmp_slave_initial -u esco_fields
$(addprefix $(OUT)/bluetooth/,lmp_master.o lmp_slave.o): $(OUT)/%.o: %.c $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) $(CFLAGS) $(OPT) -MMD -MP -MT $@ -MF $(@:.o=.d) -c $< -o $(@:.o=.bc)
	$(BIN)lto-wrapper --plugin-opt=mcpu=r3 --plugin-opt=obj-path=$@ -e $(@F:.o=) $(LMP_LINK_FLAGS) \
	    --unresolved-symbols=ignore-all -o $@.elf $(@:.o=.bc)

# Preserve zero-duration drag division and predicate the straight-line
# register operations before assembling the contact step loader.
$(OUT)/profile/step.o: profile/step.c profile/track.c tools/predicate.py $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) $(CFLAGS) $(OPT) -MMD -MP -MT $@ -MF $(@:.o=.d) -S $< -o $(@:.o=.s)
	$(PI32_CLANG) $(CFLAGS) $(OPT) -c profile/track.c -o $(@:.o=.prefix.o)
	$(PYTHON) tools/predicate.py $(@:.o=.prefix.o) < $(@:.o=.s) > $(@:.o=.pred.s)
	$(PI32_CLANG) -target pi32v2 -mcpu=r3 -c $(@:.o=.pred.s) -o $@

$(OUT)/%.o: %.c $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) $(CFLAGS) $(OPT) -MMD -MP -c $< -o $@

$(OUT)/%.o: %.S $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) -target pi32v2 -mcpu=r3 -MMD -MP -c $< -o $@

-include $(LAYOUT_OBJECTS:.o=.d)

# Removing a C file drops it from the prerequisites of every link. Track
# the list per build and rebuild returning files before recording the new
# list, even if an old object is newer than its restored source.
SOURCE_LIST := $(OUT)/.sources
PREVIOUS_SOURCES := $(strip $(file <$(SOURCE_LIST)))
ifneq ($(SOURCES),$(PREVIOUS_SOURCES))
ADDED_OBJECTS := $(patsubst %.c,$(OUT)/%.o,$(filter-out $(PREVIOUS_SOURCES),$(SOURCES)))
.PHONY: sources-changed
$(ADDED_OBJECTS): sources-changed
$(SOURCE_LIST): sources-changed $(ADDED_OBJECTS)
	@mkdir -p $(@D)
	@printf '%s\n' $(SOURCES) > $@.tmp && mv $@.tmp $@
endif

# Load the R3 archive members before assigning the mask ROM aliases.
RUNTIME := $(addprefix $(BIN)../lib/r3/,libc.a libcompiler-rt.a)
LIBCALLS := abs memcmp memcpy memset strchr strcmp strcpy strlen __adddf3 __fixdfsi \
            __fixunsdfsi __floatsidf __floatunsidf __muldf3 __subdf3
LDLIBS := $(foreach name,$(LIBCALLS),-u $(name)) $(RUNTIME)

LINK = $(BIN)lto-wrapper -L$(OUT) $(addprefix -u ,$(PUBLIC_API)) \
       --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
       --plugin-opt=-data-sections --plugin-opt=-enable-ipra --plugin-opt=-pi32v2-enable-rep-memop \
       --plugin-opt=obj-path=$@.lto.o $(SDK_LINK)
# Flash-to-RAM calls wrap at the 25-bit PC boundary. Verify their decoded
# destinations against the retained relocation records after each link.
LINK += --dont-complain-call-overflow --emit-relocs
# The raw image starts at the reset vector. Avoid page-aligned ELF
# segments that include the file header before the first load address.
LINK += --nmagic

LINK_INPUTS := $(SOURCE_LIST) $(SDK_INPUTS) $(RUNTIME) tools/relocations.py reconstruction/exports.mk \
               $(addprefix reconstruction/,rom.ld ram.ld ramcode.ld spi.ld file_systems.ld \
                           stores.ld data.ld devices.ld init.ld event_hooks.ld \
                           tws_channels.ld catalog.ld) \
               $(OUT)/catalog-fields.ld

# The component link keeps standalone test entry points instead of
# inlining them into these functions.
LTO_SCHEDULE ?= 1
ifeq ($(LTO_SCHEDULE),1)
SCHEDULED_LINKS := $(addprefix $(OUT)/,layout.elf application.elf development.elf)
$(SCHEDULED_LINKS): private CODEGEN := $(PYTHON) -m tools.lto_link
SCHEDULE_INPUTS := tools/lto_link.py tools/lto_assembly.py tools/predicate.py \
                   tools/acl_schedule.py tools/acl_registers.py \
                   tools/gamepad_schedule.py tools/irq_schedule.py tools/radio_schedule.py
endif

# Switching modes in one OUT directory invalidates only the three final links.
LTO_MODE := $(OUT)/.lto-$(if $(SCHEDULE_INPUTS),scheduled,native)
SCHEDULE_INPUTS += $(LTO_MODE)
$(LTO_MODE):
	@mkdir -p $(@D)
	@$(RM) $(OUT)/.lto-scheduled $(OUT)/.lto-native
	@touch $@

link_command = $(LINK) $(LDLIBS) -T $< $(2) $(1) $(SDK_INPUTS)

define link
$(CODEGEN) $(call link_command,$(1),-Map $(@:.elf=.map) -o $@)
$(PYTHON) tools/relocations.py $@
endef

# The C records define the catalog order independently of the object list.
-include $(OUT)/catalog-fields.d
$(OUT)/catalog-fields.ld: reconstruction/catalog.h tools/catalog.py $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) $(CFLAGS) -MMD -MP -MT $@ -MF $(@:.ld=.d) \
	    -Xclang -fdump-record-layouts -fsyntax-only -x c $< > $@.types
	$(PYTHON) tools/catalog.py $@.types > $@

ELF := $(OUT)/component.elf
.PHONY: all
all: $(ELF)

$(ELF): private LINK += $(addprefix -u ,$(STAGES))
$(ELF): reconstruction/component.ld $(OBJECTS) $(LINK_INPUTS) reconstruction/imports.ld
	$(call link,$(OBJECTS))

FIRMWARE := $(LAYOUT_OBJECTS) $(LINK_INPUTS) reconstruction/startup.ld

ifeq ($(SDK),1)
.PHONY: image
IMAGE ?= layout
image: $(OUT)/$(IMAGE).bin

APPLICATION := reconstruction/application.ld $(FIRMWARE)
$(OUT)/development.elf: private LINK += --defsym=__relocate_cfg=1
$(OUT)/application.elf $(OUT)/development.elf: $(APPLICATION) $(SCHEDULE_INPUTS)
	$(call link,$(LAYOUT_OBJECTS))

$(OUT)/%.bin: $(OUT)/%.elf tools/image.py
	$(PYTHON) tools/image.py $< $@
endif

.PHONY: layout
layout: $(OUT)/layout.elf

$(OUT)/layout.elf: reconstruction/layout.ld $(FIRMWARE) $(SCHEDULE_INPUTS)
	$(call link,$(LAYOUT_OBJECTS))

ifneq ($(SDK),1)
$(OUT)/layout.elf check-layout: private LINK += -T reconstruction/imports.ld
$(OUT)/layout.elf: reconstruction/imports.ld
endif

# clang-tidy with the project's checks. PI32v2 is not a target of clang, so it
# reads the sources as Thumb code of the old Arm ABI, in which va_list is a
# plain pointer as here. tools/lint.h stands in for the compiler's builtins.
# Each file is a target of its own, so that -j runs them side by side.
CLANG_TIDY ?= clang-tidy
LINTED := $(SOURCES) $(filter-out sdk/curve.c,$(wildcard sdk/*.c))
TIDY_FLAGS := --target=arm-none-eabi -mcpu=cortex-m3 -mthumb -mabi=apcs-gnu -std=c11 -ffreestanding \
              -Wall -Wextra -Wno-unknown-pragmas -Wno-unknown-attributes -I. -include tools/lint.h \
              -isystem $(abspath $(BIN)../include)
LINT_TARGETS := $(addprefix lint/,$(LINTED))
.PHONY: lint $(LINT_TARGETS) compile-commands
lint: $(LINT_TARGETS)
$(LINT_TARGETS): lint/%:
	@$(CLANG_TIDY) --quiet --warnings-as-errors='*' $(TIDY_CHECKS) $* -- $(TIDY_FLAGS)
# The service records nest macros that repeat their arguments. The checks that
# walk the whole syntax tree do not get through them.
lint/bluetooth/services.c: private TIDY_CHECKS := --checks=-bugprone-*,-cert-*,-misc-*,-readability-*

compile-commands:
	@$(PYTHON) -B ../tools/compile-commands.py si $(LINTED) -- $(TIDY_FLAGS)

# Firmware-only checkouts can omit the comparison and emulator tests.
include $(wildcard tests/Makefile.inc)
