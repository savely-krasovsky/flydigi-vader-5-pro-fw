# Offline emulator, ARM interoperation and comparisons with the factory image,
# which tools/reference.sh builds from the tag si-reconstruction-v1. Every
# script is a target of its own, so that -j runs them side by side.
REF ?= ../work/si-reconstruction-v1.bin
../work/si-reconstruction-v1.bin:
	F5_TOOLS="$(abspath $(F5_TOOLS))" PYTHON="$(PYTHON)" sh tools/reference.sh work/si-reconstruction-v1.bin

.PHONY: audit match
audit: $(REF)
	$(PYTHON) research/audit.py "$(REF)"

match: $(OUT)/layout.elf $(if $(filter 1,$(SDK)),$(OUT)/layout.bin) $(REF)
	$(PYTHON) tools/layout.py check $(SDK_MODE) $< "$(REF)" $(OUT)/matches.json $(if $(V),-v)
ifeq ($(SDK),1)
	cmp "$(REF)" $(OUT)/layout.bin
endif

# The emulator with our change to it. It compiles itself when it is first
# used, which must not happen in several tests at once.
export PI32V2_EMU_BUILD := $(abspath $(WORK)/emu-build)
EMU := $(WORK)/test-cpu/pi32v2_emu/emu.c
RUN := PYTHONPATH="$(abspath $(WORK)/test-cpu)$(if $(PYTHONPATH),:$(PYTHONPATH))" $(PYTHON)
$(EMU): tools/emulator.py ../tools/requirements.txt
	PYTHONPATH= $(PYTHON) tools/emulator.py $@
	$(RUN) -c "from pi32v2_emu import Core; Core()"

# Main's image, which the SI answers in these tests. It has a directory of its
# own, because Main's tests may be rebuilding the other one.
MAIN_OUT := $(abspath $(OUT))/main
MAIN_ELF := $(MAIN_OUT)/main.elf
.PHONY: main-elf
main-elf:
	$(MAKE) -C ../main OUT="$(MAIN_OUT)" all "$(MAIN_OUT)/layout.txt"

APPLICATION_ELF := $(if $(filter 1,$(SDK)),$(OUT)/application.elf)

# T=flash runs tests/test_flash.py alone, and K=erase the tests in what runs
# whose names match.
T ?=
K ?=
UNIT := $(RUN) -m unittest discover -s tests $(if $(T),-p "test_$(T).py") $(if $(K),-k "$(K)")
UNIT_TARGETS := unit-component unit-layout $(if $(APPLICATION_ELF),unit-application)
CHECKS := $(UNIT_TARGETS) $(if $(T)$(K),,unit-clock)
.PHONY: check $(UNIT_TARGETS) unit-clock
check: $(CHECKS)
$(UNIT_TARGETS): unit-%: $(OUT)/%.elf | $(EMU)
	SI_ELF=$< $(UNIT)
unit-clock: $(ELF) | $(EMU)
	SI_ELF=$< $(RUN) tests/component_clock.py

MAIN_CHECKS := check-main-component check-main-layout $(if $(APPLICATION_ELF),check-main-application)
.PHONY: check-main $(MAIN_CHECKS)
check-main: $(MAIN_CHECKS)
$(MAIN_CHECKS): check-main-%: $(OUT)/%.elf | main-elf $(EMU)
	$(RUN) tests/interop.py "$(MAIN_ELF)" $<

.PHONY: diff diff-suite diff-axis diff-rumble
DIFF_JOBS ?= 4
DIFF_FLAGS := $(SDK_MODE) -j $(DIFF_JOBS)
diff: diff-suite $(if $(filter 1,$(SDK)),diff-sdk)
diff-suite: $(OUT)/layout.elf $(ELF) $(REF) | $(EMU)
	$(if $(filter verify,$(MAKECMDGOALS)),SI_RAM_ORDER=1) $(RUN) tests/diff.py $< "$(REF)" \
	    --component $(ELF) $(DIFF_FLAGS)
diff-axis diff-rumble: diff-%: $(OUT)/layout.elf $(REF) | $(EMU)
	$(RUN) tests/diff_$*.py $< "$(REF)"

# The linker writes this object before layout.elf. If it is missing,
# let the ELF recipe regenerate both files before the native link probes.
$(OUT)/layout.elf.lto.o: ;
$(OUT)/layout.elf: $(OUT)/layout.elf.lto.o

.PHONY: check-layout
check-layout: reconstruction/layout.ld $(OUT)/layout.elf
	$(PYTHON) -m tests.layout_sections $(OUT)/layout.elf.lto.o $(call link_command,$(LAYOUT_OBJECTS))

.PHONY: regions
regions: match diff
	PYTHONPATH=tests $(PYTHON) research/regions.py "$(REF)" $(OUT)

ifeq ($(SDK),1)
.PHONY: diff-sdk
diff-sdk: $(ELF) $(REF) | $(EMU)
	$(RUN) tests/diff_bluetooth.py $(ELF) "$(REF)"

# Exercise the layout image even if IMAGE selects another build for separate goals.
VERIFY_PARTS := verify-images verify-rumble verify-classic-start verify-layout-boot
.PHONY: verify $(VERIFY_PARTS)
verify: check check-layout check-main check-development match diff practical diff-axis diff-rumble $(VERIFY_PARTS)
	PYTHONPATH=.:tests:"$(abspath $(WORK)/test-cpu)" $(PYTHON) research/regions.py "$(REF)" $(OUT) --verify
verify-images: $(OUT)/application.bin $(OUT)/development.bin
	cmp $^
verify-rumble: $(OUT)/application.elf $(REF) | $(EMU)
	$(RUN) tests/diff_rumble.py $< "$(REF)"
verify-classic-start: $(OUT)/application.elf $(REF) | $(EMU)
	$(RUN) tests/diff_classic_start.py $< "$(REF)"
verify-layout-boot: $(OUT)/layout.elf $(OUT)/layout.bin $(REF) | $(EMU)
	$(RUN) tests/image_boot.py $^

# Run every comparison with a public entry point on the same ELF. T=arm_switch
# runs tests/arm_switch.py alone.
WITH_MAIN := arm_switch arm_wireless arm_classic arm_flashplay
ALONE := spi_sampling switch_timing xinput_sampling xinput_configuration xinput_output diff_axis
PRACTICAL := $(addprefix practical-,boot diff $(WITH_MAIN) $(ALONE))
.PHONY: practical $(PRACTICAL)
practical: unit-application check-main-application $(PRACTICAL)
practical-boot: $(OUT)/application.elf $(OUT)/application.bin $(REF) | $(EMU)
	$(RUN) tests/image_boot.py $^
practical-diff: $(OUT)/application.elf $(REF) | $(EMU)
	$(RM) $(OUT)/application-execution.json
	SI_RAM_ORDER=1 $(RUN) tests/diff.py $^ --standalone $(DIFF_FLAGS)
$(addprefix practical-,$(WITH_MAIN)): practical-%: $(OUT)/application.elf $(REF) | main-elf $(EMU)
	$(RUN) tests/$*.py "$(MAIN_ELF)" $^
$(addprefix practical-,$(ALONE)): practical-%: $(OUT)/application.elf $(REF) | $(EMU)
	$(RUN) tests/$*.py $^

.PHONY: check-development
DEV_OBJECTS := $(addprefix $(OUT)/tests/,link/development.o bluetooth/notification.o)
-include $(DEV_OBJECTS:.o=.d)
$(OUT)/tests/development.elf: private LINK += --defsym=__relocate_cfg=1
$(OUT)/tests/development.elf: $(APPLICATION) $(DEV_OBJECTS)
	$(call link,$(LAYOUT_OBJECTS) $(DEV_OBJECTS))

check-development: $(OUT)/tests/development.bin | $(EMU)
	$(RUN) tests/development.py $(OUT)/tests/development.elf $<

.PHONY: check-image compare-image
check-image: $(OUT)/$(IMAGE).bin | $(EMU)
	$(RUN) tests/image_boot.py $(OUT)/$(IMAGE).elf $<

compare-image: $(OUT)/$(IMAGE).bin $(REF) | $(EMU)
	$(RUN) tests/image_boot.py $(OUT)/$(IMAGE).elf $^
ifeq ($(IMAGE),application)
	$(RUN) tests/diff_hci.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(RUN) tests/diff_classic_start.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(RUN) tests/diff_le_schedule.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(RUN) tests/diff_le.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(RUN) tests/diff_le_worker.py $(OUT)/$(IMAGE).elf "$(REF)"
endif
endif
