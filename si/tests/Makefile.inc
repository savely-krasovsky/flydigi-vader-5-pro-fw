# Offline emulator, ARM interoperation and reference comparisons.
REF ?= $(WORK)/app.bin
.PHONY: reference audit match
reference:
	PYTHON="$(abspath $(PYTHON))" sh tools/reference.sh $(if $(UFW),"$(UFW)")

audit:
	$(PYTHON) research/audit.py "$(REF)"

match: $(OUT)/layout.elf $(if $(filter 1,$(SDK)),$(OUT)/layout.bin)
	$(PYTHON) tools/layout.py check $(SDK_MODE) $< "$(REF)" $(OUT)/matches.json $(if $(V),-v)
ifeq ($(SDK),1)
	cmp "$(REF)" $(OUT)/layout.bin
endif

export PI32V2_EMU_BUILD := $(abspath $(WORK)/emu-build)
EMU := $(WORK)/test-cpu/pi32v2_emu/emu.c
TESTS := check check-main diff diff-axis diff-rumble $(if $(filter 1,$(SDK)),check-image compare-image check-development practical verify)
$(TESTS): export PYTHONPATH := $(abspath $(WORK)/test-cpu)$(if $(PYTHONPATH),:$(PYTHONPATH))
$(TESTS): | $(EMU)
$(EMU): tools/emulator.py tools/requirements.txt
	PYTHONPATH= $(PYTHON) tools/emulator.py $@

.PHONY: diff
DIFF_FLAGS := $(SDK_MODE) $(if $(DIFF_JOBS),-j $(DIFF_JOBS))
diff: $(OUT)/layout.elf $(ELF)
	$(if $(filter verify,$(MAKECMDGOALS)),SI_RAM_ORDER=1) $(PYTHON) tests/diff.py $< "$(REF)" \
	    --component $(ELF) $(DIFF_FLAGS)
ifeq ($(SDK),1)
	$(PYTHON) tests/diff_bluetooth.py $(ELF) "$(REF)"
endif

.PHONY: check check-main
check: $(ELF) $(OUT)/layout.elf
	SI_ELF=$(ELF) $(PYTHON) -m unittest discover -s tests
	SI_ELF=$(ELF) $(PYTHON) tests/component_clock.py
	SI_ELF=$(OUT)/layout.elf $(PYTHON) -m unittest discover -s tests

.PHONY: main-elf
main-elf:
	$(MAKE) -C ../main OUT=../out/main all ../out/main/layout.txt

check-main: $(ELF) $(OUT)/layout.elf $(if $(filter 1,$(SDK)),$(OUT)/application.elf) | main-elf
	set -e; for elf in $^; do \
	    $(PYTHON) tests/interop.py ../out/main/main.elf "$$elf"; \
	done

.PHONY: diff-axis
diff-axis: $(OUT)/layout.elf
	$(PYTHON) tests/diff_axis.py $< "$(REF)"

.PHONY: diff-rumble
diff-rumble: $(OUT)/layout.elf
	$(PYTHON) tests/diff_rumble.py $< "$(REF)"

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
.PHONY: check-image compare-image verify
# Exercise the layout image even if IMAGE selects another build for separate goals.
verify: check check-layout check-main check-development match diff practical diff-axis diff-rumble \
        $(OUT)/development.bin
	cmp $(OUT)/application.bin $(OUT)/development.bin
	$(PYTHON) tests/diff_rumble.py $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/diff_classic_start.py $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/image_boot.py $(OUT)/layout.elf $(OUT)/layout.bin "$(REF)"
	PYTHONPATH=.:tests:$(PYTHONPATH) $(PYTHON) research/regions.py "$(REF)" $(OUT) --verify

# Run every comparison with a public entry point on the same ELF.
.PHONY: practical
practical: $(OUT)/application.bin | main-elf
	$(RM) $(OUT)/application-execution.json
	SI_ELF=$(OUT)/application.elf $(PYTHON) -m unittest discover -s tests
	$(PYTHON) tests/interop.py ../out/main/main.elf $(OUT)/application.elf
	$(PYTHON) tests/image_boot.py $(OUT)/application.elf $< "$(REF)"
	$(PYTHON) tests/arm_switch.py ../out/main/main.elf $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/arm_wireless.py ../out/main/main.elf $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/arm_classic.py ../out/main/main.elf $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/arm_flashplay.py ../out/main/main.elf $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/spi_sampling.py $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/switch_timing.py $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/xinput_sampling.py $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/xinput_configuration.py $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/xinput_output.py $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/diff_axis.py $(OUT)/application.elf "$(REF)"
	SI_RAM_ORDER=1 $(PYTHON) tests/diff.py $(OUT)/application.elf "$(REF)" --standalone $(DIFF_FLAGS)

.PHONY: check-development
DEV_OBJECTS := $(addprefix $(OUT)/tests/,link/development.o bluetooth/notification.o)
-include $(DEV_OBJECTS:.o=.d)
$(OUT)/tests/development.elf: private LINK += --defsym=__relocate_cfg=1
$(OUT)/tests/development.elf: $(APPLICATION) $(DEV_OBJECTS)
	$(call link,$(LAYOUT_OBJECTS) $(DEV_OBJECTS))

check-development: $(OUT)/tests/development.bin
	$(PYTHON) tests/development.py $(OUT)/tests/development.elf $<

check-image: $(OUT)/$(IMAGE).bin
	$(PYTHON) tests/image_boot.py $(OUT)/$(IMAGE).elf $<

compare-image: $(OUT)/$(IMAGE).bin
	$(PYTHON) tests/image_boot.py $(OUT)/$(IMAGE).elf $< "$(REF)"
ifeq ($(IMAGE),application)
	$(PYTHON) tests/diff_hci.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(PYTHON) tests/diff_classic_start.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(PYTHON) tests/diff_le_schedule.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(PYTHON) tests/diff_le.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(PYTHON) tests/diff_le_worker.py $(OUT)/$(IMAGE).elf "$(REF)"
endif
endif
