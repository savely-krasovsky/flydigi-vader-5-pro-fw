# Offline emulator, ARM interoperation and comparisons with the factory image,
# which tools/reference.sh builds from the tag si-reconstruction-v1. Each suite
# is a target of its own, so that -j runs them side by side.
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

# The tests name symbols and struct fields. These list the fields of each ELF
# beside it, see tests/addresses.py.
%.layout.json: %.elf tests/addresses.py
	$(PYTHON) tests/addresses.py $< $@
REF_ELF := $(REF:.bin=.elf)
REF_LAYOUT := $(REF:.bin=.layout.json)
$(REF_LAYOUT): $(REF) tests/addresses.py
	$(PYTHON) tests/addresses.py $(REF_ELF) $@
FACTORY := SI_REFERENCE_ELF="$(REF_ELF)"
.PRECIOUS: %.layout.json

# T=flash runs one test file, and K=erase the tests in what runs whose names
# match. TEST_JOBS is the number of emulator processes of each suite.
T ?=
K ?=
TEST_JOBS ?= 4
PYTEST := $(RUN) -m pytest -c tests/pytest.ini --rootdir tests $(if $(K),-k "$(K)")
PARALLEL := -n $(TEST_JOBS) --dist worksteal

CHECKS := unit-component unit-layout $(if $(APPLICATION_ELF),unit-application)
.PHONY: check $(CHECKS)
check: $(CHECKS)
$(CHECKS): unit-%: $(OUT)/%.elf $(OUT)/%.layout.json | $(EMU)
	SI_ELF=$< $(PYTEST) $(if $(T),tests/test_$(T).py,tests)

MAIN_CHECKS := check-main-component check-main-layout $(if $(APPLICATION_ELF),check-main-application)
.PHONY: check-main $(MAIN_CHECKS)
check-main: $(MAIN_CHECKS)
$(MAIN_CHECKS): check-main-%: $(OUT)/%.elf $(OUT)/%.layout.json | main-elf $(EMU)
	SI_ELF=$< F5_MAIN_ELF="$(MAIN_ELF)" $(PYTEST) tests/main

# The comparisons with the factory image. T=vm runs test_diff_vm.py alone. Only
# the complete suite writes the coverage report.
COMPARISONS := $(if $(T),tests/diff/test_diff_$(T).py,tests/diff) $(if $(T)$(K),,--execution) $(PARALLEL)
ORDERED := $(if $(filter verify practical,$(MAKECMDGOALS)),SI_RAM_ORDER=1)
.PHONY: diff diff-suite diff-sweeps
diff: diff-suite
diff-suite: $(OUT)/layout.elf $(OUT)/layout.layout.json $(ELF) $(ELF:.elf=.layout.json) \
		$(REF_LAYOUT) | $(EMU)
	$(ORDERED) $(FACTORY) SI_ELF=$< SI_COMPONENT_ELF=$(ELF) $(PYTEST) $(COMPARISONS)
diff-sweeps: $(OUT)/layout.elf $(OUT)/layout.layout.json $(REF_LAYOUT) | $(EMU)
	$(FACTORY) SI_ELF=$< $(PYTEST) tests/scenario/test_sweeps.py $(PARALLEL)

# The linker writes this object before layout.elf. If it is missing,
# let the ELF recipe regenerate both files before the native link probes.
$(OUT)/layout.elf.lto.o: ;
$(OUT)/layout.elf: $(OUT)/layout.elf.lto.o

.PHONY: check-layout
check-layout: reconstruction/layout.ld $(OUT)/layout.elf
	$(PYTHON) -m tests.layout_sections $(OUT)/layout.elf.lto.o $(call link_command,$(LAYOUT_OBJECTS))

.PHONY: regions
regions: match diff
	$(FACTORY) PYTHONPATH=tests:tests/diff $(PYTHON) research/regions.py "$(REF)" $(OUT)

ifeq ($(SDK),1)
# The adapters of the BR23 libraries, which only component.elf exports.
.PHONY: diff-sdk
diff: diff-sdk
diff-sdk: $(ELF) $(ELF:.elf=.layout.json) $(REF_LAYOUT) | $(EMU)
	$(FACTORY) SI_ELF=$< $(PYTEST) tests/scenario/test_component_adapters.py

# Exercise the layout image even if IMAGE selects another build for separate goals.
VERIFY_PARTS := verify-images verify-layout-boot
.PHONY: verify $(VERIFY_PARTS)
verify: check check-layout check-main check-development match diff practical diff-sweeps $(VERIFY_PARTS)
	$(FACTORY) PYTHONPATH=.:tests:tests/diff:"$(abspath $(WORK)/test-cpu)" $(PYTHON) research/regions.py \
	    "$(REF)" $(OUT) --verify
verify-images: $(OUT)/application.bin $(OUT)/development.bin
	cmp $^
verify-layout-boot: $(OUT)/layout.elf $(OUT)/layout.bin $(OUT)/layout.layout.json $(REF_LAYOUT) | $(EMU)
	$(FACTORY) SI_ELF=$< $(PYTEST) tests/scenario/test_image_boot.py

# Run every comparison with a public entry point on the independent link, and
# the scenarios of one input tick, of Main and of a whole boot on both images.
# practical-file runs only the file that T names.
PRACTICAL := practical-diff practical-scenario
ONE_FILE := $(wildcard tests/diff/test_diff_$(T).py tests/scenario/test_$(T).py)
.PHONY: practical practical-file $(PRACTICAL)
practical: unit-application check-main-application $(PRACTICAL)
$(PRACTICAL) practical-file: $(OUT)/application.elf $(OUT)/application.layout.json $(REF_LAYOUT) | $(EMU)
practical-diff:
	$(ORDERED) $(FACTORY) SI_ELF=$< $(PYTEST) $(COMPARISONS)
practical-scenario practical-file: $(OUT)/application.bin | main-elf
practical-scenario practical-file: export F5_MAIN_ELF := $(MAIN_ELF)
practical-scenario:
	$(FACTORY) SI_ELF=$< $(PYTEST) tests/scenario $(PARALLEL)
practical-file:
	$(if $(ONE_FILE),,$(error No comparison or scenario $(T) in tests))
	$(FACTORY) SI_ELF=$< $(PYTEST) $(ONE_FILE) $(PARALLEL)

.PHONY: check-development
DEV_OBJECTS := $(addprefix $(OUT)/tests/,link/development.o bluetooth/notification.o)
-include $(DEV_OBJECTS:.o=.d)
$(OUT)/tests/development.elf: private LINK += --defsym=__relocate_cfg=1
$(OUT)/tests/development.elf: $(APPLICATION) $(DEV_OBJECTS)
	$(call link,$(LAYOUT_OBJECTS) $(DEV_OBJECTS))

check-development: $(OUT)/tests/development.elf $(OUT)/tests/development.bin \
		$(OUT)/tests/development.layout.json | $(EMU)
	SI_ELF=$< $(PYTEST) tests/image/test_development.py

.PHONY: check-image compare-image
check-image: $(OUT)/$(IMAGE).elf $(OUT)/$(IMAGE).bin $(OUT)/$(IMAGE).layout.json | $(EMU)
	SI_ELF=$< $(PYTEST) tests/image/test_boot.py

COMPARE_IMAGE := tests/scenario/test_image_boot.py
ifeq ($(IMAGE),application)
COMPARE_IMAGE += tests/scenario/test_classic_start.py $(addprefix tests/diff/test_diff_,hci.py le_schedule.py le.py le_worker.py)
endif
compare-image: $(OUT)/$(IMAGE).elf $(OUT)/$(IMAGE).bin $(OUT)/$(IMAGE).layout.json $(REF_LAYOUT) | $(EMU)
	$(FACTORY) SI_ELF=$< $(PYTEST) $(COMPARE_IMAGE) $(PARALLEL)
endif
