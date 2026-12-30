# Offline emulator, ARM interoperation and comparisons with the factory image,
# which tools/reference.sh builds from the tag si-reconstruction-v1. Each suite
# is a target of its own, so that -j runs them side by side.
REF ?= ../work/si-reconstruction-v1.bin
# The tag checks its own library hashes. A relative REF_TOOLS is read by
# reference.sh from the root of the checkout.
REF_TOOLS ?= $(abspath $(F5_TOOLS))
../work/si-reconstruction-v1.bin:
	REF_TOOLS="$(REF_TOOLS)" PYTHON="$(if $(findstring /,$(PYTHON)),$(abspath $(PYTHON)),$(PYTHON))" \
	    sh tools/reference.sh work/si-reconstruction-v1.bin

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

# The tests name symbols and struct fields. These list the fields of each ELF
# beside it, see tests/addresses.py.
%.layout.json: %.elf tests/addresses.py
	$(PYTHON) tests/addresses.py $< $@ $(BR23_TOOLBOX)
REF_ELF := $(REF:.bin=.elf)
REF_LAYOUT := $(REF:.bin=.layout.json)
$(REF_LAYOUT): $(REF) tests/addresses.py
	$(PYTHON) tests/addresses.py $(REF_ELF) $@
.PRECIOUS: %.layout.json
IMAGE := $(OUT)/si.elf $(OUT)/si.bin $(OUT)/si.layout.json

# T=flash runs one test file, and K=erase the tests in what runs whose names
# match. TEST_JOBS is the number of emulator processes of each suite.
T ?=
K ?=
TEST_JOBS ?= 4
PYTEST := $(RUN) -m pytest -c tests/pytest.ini --rootdir tests $(if $(K),-k "$(K)")
PARALLEL := -n $(TEST_JOBS) --dist worksteal
# For comparisons, the first prerequisite is the ELF under test.
COMPARE = SI_REFERENCE_ELF="$(REF_ELF)" SI_ELF=$< F5_MAIN_ELF="$(MAIN_ELF)" $(PYTEST)

# Check the local platform declarations on every full test run. The optional
# SDK comparison also checks their types and initializers against another kit.
PROBE_CC := $(abspath $(PI32_CLANG)) $(TARGET_FLAGS) -ffreestanding -Oz -isystem $(abspath $(BIN)../include)
BOARD_CC := $(PROBE_CC) -std=gnu11
# The SPI probe compiles in its output directory. Make's abspath splits
# a quoted SDK name such as "BR23 SDK" into two paths.
SDK_PATH := $(if $(filter /%,$(firstword $(SDK_ROOT))),,$(CURDIR)/)$(SDK_ROOT)
# Match the firmware's include_lib search paths even after an in-place update.
SDK_INCLUDES = -I"$(SDK_PATH)/include_lib" -I"$(SDK_PATH)/include_lib/system" \
               -I"$(SDK_PATH)/include_lib/system/generic" -I"$(SDK_PATH)/include_lib/driver/cpu/br23"
BOARD_CHECKS := check-sdk-spi check-sdk-charge check-sdk-clock
.PHONY: check-board-abi check-sdk-headers check-sdk-board $(BOARD_CHECKS)
# Validate an external kit before it is used or exported. A stock build
# needs no test sources and checks the same declarations during CI.
BOARD_ABI := $(OUT)/tests/board-abi
ifneq ($(KIT),)
$(OUT)/si.elf sdk: | $(BOARD_ABI)
endif
check-board-abi check check-sdk verify check-package: $(BOARD_ABI)
$(BOARD_ABI): tests/sdk/board.c tests/sdk/clock.c tests/sdk/application.c tests/sdk/field.h \
              $(COMPILE_RULES) tests/Makefile.inc $(STAGED)
	@mkdir -p $(@D)
	$(BOARD_CC) $(PUBLIC_INCLUDES) -fsyntax-only $(filter %.c,$^)
	@touch $@
check-sdk-headers: tests/sdk/board.c check-board-abi
	$(if $(strip $(SDK_ROOT)),,$(error Set SDK_ROOT to the directory containing the SDK's include_lib))
	$(BOARD_CC) $(SDK_INCLUDES) -fsyntax-only $<
check-sdk-board: $(BOARD_CHECKS)
check-sdk-spi: $(APP)/board/br23/spi.c
check-sdk-charge: $(APP)/board/br23/charge.c
check-sdk-clock: tests/sdk/clock.c
$(BOARD_CHECKS): check-sdk-%: | check-sdk-headers
	@mkdir -p $(OUT)/board-check
	$(BOARD_CC) $(PUBLIC_INCLUDES) -c $< -o $(OUT)/board-check/$*.o
	$(BOARD_CC) $(SDK_INCLUDES) -c $< -o $(OUT)/board-check/$*.sdk.o
	cmp $(OUT)/board-check/$*.o $(OUT)/board-check/$*.sdk.o

# Only SPI2_ENABLE differs between Soundbox 0.0.6 and Earphone 0.2.1 spi.c.
# Recompile on every probe, including after an in-place SDK replacement.
SPI_PROBE := $(OUT)/tests/sdk-spi
$(SPI_PROBE)/spi.o: $(PLATFORM)/patches/spi-pins.patch FORCE | check-sdk-spi
	@mkdir -p $(@D)
	sed '/^#define SPI2_ENABLE /s/ 0 / 1 /' "$(SDK_ROOT)/cpu/br23/spi.c" > $(@D)/spi.c
	patch -s -f -F0 -r - $(@D)/spi.c $<
	cd $(@D) && $(PROBE_CC) -std=gnu11 -g -ffunction-sections -fdata-sections \
	    -DCONFIG_CPU_BR23 -D__GCC_PI32V2__ $(SB_FLAGS.cpu/br23/spi) \
	    $(SDK_INCLUDES) $(SB_APP) -c spi.c -o $(@F)
SPI_PLATFORM := $(filter-out $(SB)/cpu/br23/spi.o,$(PLATFORM_MEMBERS)) $(SPI_PROBE)/spi.o
# The gamepad never releases SPI2. Keep spi_close for the pin ownership test.
$(SPI_PROBE)/si.elf: private LIBCALLS += spi_close
$(SPI_PROBE)/si.elf: private PLATFORM_LIB := $(SPI_PLATFORM)
$(SPI_PROBE)/si.elf: $(APP_OBJECTS) $(filter-out $(PLATFORM_LIB),$(LINK_INPUTS)) $(SPI_PLATFORM) tests/Makefile.inc
	$(call link,$(APP_OBJECTS))
.PHONY: check-sdk-spi-driver
check-sdk-spi-driver: $(SPI_PROBE)/si.elf $(SPI_PROBE)/si.bin $(SPI_PROBE)/si.layout.json $(REF_LAYOUT) | $(EMU)
	SI_ELF=$< $(PYTEST) tests/test_bus.py tests/test_lighting.py tests/image/test_boot.py
	SI_REFERENCE_ELF="$(REF_ELF)" SI_ELF=$< $(PYTEST) tests/diff/test_diff_bus.py tests/diff/test_diff_lighting.py

ifeq ($(PREBUILT),)
# Only the scheduler comes from the candidate SDK. Read it on every probe
# because replacing system.a can preserve its modification time.
TASK_PROBE := $(OUT)/tests/sdk-tasks
TASK_KIT := $(if $(strip $(SDK_ROOT)),$(SDK_PATH),$(SOUNDBOX))
TASK_PLATFORM := $(filter-out $(call sdk_objects,$(PLATFORM)/kernel/tasks.c),$(PLATFORM_MEMBERS))
$(TASK_PROBE)/tasks.o: FORCE | $(STAGED)
	@mkdir -p $(@D)
	@set -eu; \
	    lib="$(TASK_KIT)/include_lib/liba/br23/system.a"; \
	    newer="$(TASK_KIT)/cpu/br23/liba/system.a"; \
	    if test -f "$$newer"; then \
	        test ! -f "$$lib" || { echo "Mixed BR23 archives: $$lib and $$newer" >&2; exit 1; }; \
	        lib=$$newer; \
	    fi; \
	    member=$$($(BIN)ar t "$$lib" | awk '/^tasks(\.c)?\.o$$/'); \
	    case "$$member" in tasks.o|tasks.c.o) ;; \
	        *) echo "Expected one tasks.o or tasks.c.o in $$lib" >&2; exit 1;; esac; \
	    $(BIN)ar p "$$lib" "$$member" > $@
	@test -s $@
$(TASK_PROBE)/si.elf: private PLATFORM_LIB := $(TASK_PLATFORM)
$(TASK_PROBE)/si.elf: private BR23_SELECTED += $(TASK_PROBE)/tasks.o
$(TASK_PROBE)/si.elf: $(APP_OBJECTS) $(filter-out $(PLATFORM_LIB),$(LINK_INPUTS)) $(TASK_PLATFORM) \
                      $(TASK_PROBE)/tasks.o tests/Makefile.inc
	$(call link,$(APP_OBJECTS))
TASK_IMAGE := $(addprefix $(TASK_PROBE)/,si.elf si.bin si.layout.json)
TASK_RAM := tests/test_layout.py::test_ram_code_stays_in_ram
.PHONY: check-sdk-tasks diff-sdk-tasks
check-sdk-tasks: $(TASK_IMAGE) $(REF_LAYOUT) | $(EMU) main-elf
	SI_ELF=$< $(PYTEST) tests/test_kernel.py::test_scheduler_ram $(TASK_RAM) \
	    tests/test_idle.py::test_preemption_during_task_creation
	$(COMPARE) tests/image/test_boot.py tests/main/test_exchange.py::test_scheduled_exchange \
	    tests/scenario/test_arm_switch.py tests/scenario/test_charger_home.py $(PARALLEL)

# Soundbox 0.0.6 asserts on late wake and idle task allocation failure.
# Keep those comparisons separate from the boot and exchange checks.
TASK_SUITES := kernel tasks context idle
diff-sdk-tasks: $(TASK_IMAGE) $(REF_LAYOUT) | $(EMU)
	$(COMPARE) $(TASK_SUITES:%=tests/diff/test_diff_%.py) tests/diff/test_diff_startup.py $(PARALLEL)
	SI_ELF=$< $(PYTEST) $(TASK_SUITES:%=tests/test_%.py) $(TASK_RAM) $(PARALLEL)
endif

# Exercise the task table, startup intent and REGISTER_APPLICATION. The idle
# callback passes no event data across the boundary between SDK versions.
# The BR23 Dongle project selects the PI32v2 port of FreeRTOS for task.h.
SDK_APP_FLAGS = $(SDK_INCLUDES) $(OS_FLAGS)
APP_PROBES := $(APP)/app_main $(APP)/app_idle $(APP)/hci_cmds $(APP)/btstack
.PHONY: check-sdk-app
check-sdk-app: $(addsuffix .c,$(APP_PROBES)) tests/sdk/application.c
	$(if $(strip $(SDK_ROOT)),,$(error Set SDK_ROOT to the directory containing the SDK's include_lib))
	@mkdir -p $(OUT)/board-check
	$(BOARD_CC) -I. $(SDK_APP_FLAGS) -fsyntax-only tests/sdk/application.c
	@set -e; for src in $(APP_PROBES); do \
	    obj="$(OUT)/board-check/$${src##*/}"; \
	    $(BOARD_CC) $(APP_INCLUDES) $(PUBLIC_INCLUDES) -c $$src.c -o "$$obj.o"; \
	    $(BOARD_CC) $(APP_INCLUDES) $(SDK_APP_FLAGS) -idirafter $(PLATFORM)/include_lib \
	        -c $$src.c -o "$$obj.sdk.o"; \
	    cmp "$$obj.o" "$$obj.sdk.o"; \
	done

# Boot the flat file that the loader starts.
.PHONY: verify
ifeq ($(PREBUILT),)
$(OUT)/tests/stock-rf.o: $(SB)/RF.o
	@mkdir -p $(@D)
	$(PI32_CLANG) $(TARGET_FLAGS) -Oz -c -x ir $< -o $@
endif
verify: $(IMAGE) $(if $(PREBUILT),,$(OUT)/tests/stock-rf.o) | $(EMU)
	SI_ELF=$< $(PYTEST) tests/image/test_boot.py $(if $(PREBUILT),,tests/image/test_soundbox.py)

# T names a file of any of these but native, K tests of the first two. verify has
# the file "boot".
CHECK_unit := $(wildcard tests/test_$(T).py)
CHECK_main := $(wildcard tests/main/test_$(T).py)
CHECK_verify := $(filter boot,$(T))
CHECK_development := $(filter development,$(T))
CHECK_minimal := $(filter minimal,$(T))
WITH_T := $(foreach suite,unit main development minimal,$(if $(CHECK_$(suite)),check-$(suite))) \
          $(if $(CHECK_verify),verify)
.PHONY: check check-unit check-main check-development check-named check-sdk check-package native FORCE
check: $(if $(T),$(or $(strip $(WITH_T)),$(if $(filter check,$(MAKECMDGOALS)),$(error \
           No file test_$(T).py in tests, tests/main or tests/image))),$(if \
           $(K),check-named,check-unit check-main check-development check-minimal native \
           $(if $(PREBUILT),,check-sdk check-package)))
check-sdk:
	$(if $(PREBUILT),$(error check-sdk needs the SI platform sources))
	SI_PLATFORM="$(abspath $(PLATFORM))" SI_SOUNDBOX="$(SOUNDBOX)" $(PYTHON) -B tools/test_sdk_build.py

EXPORT_TOOLS := PI32_CLANG="$(abspath $(PI32_CLANG))" \
                PYTHON="$(if $(findstring /,$(PYTHON)),$(abspath $(PYTHON)),$(PYTHON))"

# Only the compiler comes from the installation. Even the ROM map comes
# from the kit.
kit_make = $(MAKE) -C "$$root/consumer" APP=apps/example \
    OUT=out SDK_ROOT="$$root/br23-sdk" \
    ROM_SCRIPT="$$root/br23-sdk/linker/rom.ld" SDK_HEADERS_ONLY=0 BT_LIB_DIR= \
    F5_TOOLS="$$root/tools" $(EXPORT_TOOLS)

# Build $(1) under a different project name to catch fixed paths back into the checkout.
define package_image
mkdir -p "$$root/consumer/apps"; \
cp -R Makefile sdk.mk flash.ld tools "$$root/consumer/"; \
cp -R "$(1)" "$$root/consumer/apps/example"; \
tar xzf "$(2)" -C "$$root"; \
$(kit_make) image sdk; \
cmp "$(2)" "$$root/consumer/out/br23-sdk.tar.gz"
endef

# A retired header left after unpacking can still match an older external
# Bluetooth pair. The kit must reject it independently of the selected pair.
check-package: $(OUT)/si.bin sdk
	+@set -eu; root=$$(mktemp -d); trap 'rm -rf "$$root"' EXIT; \
	    mkdir "$$root/tools"; \
	    cp ../tools/toolchain.env "$$root/tools/"; \
	    $(call package_image,$(APP),$(SDK_PACKAGE)); \
	    cmp "$<" "$$root/consumer/out/si.bin"; \
	    kit="$$root/br23-sdk"; \
	    vendor="$$kit/include_lib/liba/br23"; \
	    set -- "$$vendor"/*.a; test "$$#" = 2; \
	    for lib in $(VENDOR_LIBS); do cmp "$$lib" "$$vendor/$${lib##*/}"; done; \
	    { (cd "$$kit/include_lib" && $(header_files) -print); \
	      $(if $(PATCHED_SUMS),sed 's|^[0-9a-f]*  |jieli/|' "$(PATCHED_SUMS)";) \
	    } | while read -r header; do \
	        $(BOARD_CC) $(call sdk_headers,$$kit/include_lib,$$kit/include_lib/jieli) -Wall -Wextra -Werror \
	            -include "$$kit/include_lib/$$header" -x c -fsyntax-only /dev/null; \
	    done; \
	    mkdir "$$root/old"; ln "$$kit"/liba/br23/bt*.a "$$root/old"; \
	    touch "$$kit/include_lib/retired.h"; \
	    (cd "$$kit"; $(call public_id,include_lib,include_lib/jieli) | sed 's/  -$$/  include_lib/'; tail -n +2 liba/br23/bluetooth.sha256) \
	        > "$$root/old/bluetooth.sha256"; \
	    if $(kit_make) BT_LIB_DIR="$$root/old" -n image > "$$root/log" 2>&1; then exit 1; fi; \
	    grep -q 'Inconsistent SI SDK' "$$root/log"; \
	    rm "$$kit/include_lib/retired.h"; \
	    cp "$$kit/liba/br23/btctrler.a" "$$kit/include_lib/liba/br23/btctrler.a"; \
	    if $(kit_make) -n image > "$$root/log" 2>&1; then exit 1; fi; \
	    grep -q 'Inconsistent SI SDK' "$$root/log"
check-unit: $(IMAGE) | $(EMU)
	SI_ELF=$< $(PYTEST) $(or $(CHECK_unit),tests)
check-named: $(IMAGE) | main-elf $(EMU)
	SI_ELF=$< F5_MAIN_ELF="$(MAIN_ELF)" $(PYTEST) $(sort $(wildcard tests/test_*.py tests/main/test_*.py))
check-main: $(IMAGE) | main-elf $(EMU)
	SI_ELF=$< F5_MAIN_ELF="$(MAIN_ELF)" $(PYTEST) tests/main

# A development image takes the place of cfg_tool.bin, so that it has room for
# more code. This one has a module that uses every registry.
DEV_OBJECTS := $(addprefix $(OUT)/tests/,link/development.o bluetooth/notification.o)
# Only the test calls the functions of that module, so no header declares them.
$(DEV_OBJECTS): CFLAGS += -I. -Wno-missing-prototypes
$(DEV_OBJECTS): $(OUT)/%.o: %.c $(COMPILE_RULES)
	$(compile)
DEV_ENTRIES := sample_select sample_report sample_mean sample_notification
$(OUT)/tests/development.elf: private LINK += --defsym=__relocate_cfg=1 $(addprefix -u ,$(DEV_ENTRIES))
$(OUT)/tests/development.elf: $(APP_OBJECTS) $(DEV_OBJECTS) $(LINK_INPUTS) tests/Makefile.inc
	$(call link,$(APP_OBJECTS) $(DEV_OBJECTS))
check-development: $(OUT)/tests/development.elf $(OUT)/tests/development.bin \
		$(OUT)/tests/development.layout.json | $(EMU)
	SI_ELF=$< $(PYTEST) tests/image/test_development.py

# Build the platform without the gamepad and package those same objects.
# Boot the monitor linked against the kit after comparing both flat images.
.PHONY: check-minimal
check-minimal: | $(EMU)
	@set -eu; root=$$(mktemp -d); trap 'rm -rf "$$root"' EXIT; \
	    mkdir "$$root/tools" "$$root/si"; \
	    cp ../tools/toolchain.env "$$root/tools/"; \
	    cp -R --parents Makefile sdk.mk flash.ld tools tests/link/minimal "$$root/si/"; \
	    cp -R "$(PLATFORM)" "$$root/$(if $(JIELI),si/sdk,kit)"; \
	    $(MAKE) -C "$$root/si" APP=tests/link/minimal OUT=out image $(if $(PREBUILT),,sdk) \
	        SDK_ROOT="$(or $(JIELI),$$root/kit)" SOUNDBOX="$(SOUNDBOX)" \
	        $(if $(filter command line,$(origin ROM_SCRIPT)),ROM_SCRIPT="$(abspath $(ROM_SCRIPT))") \
	        $(if $(BT_LIB_DIR),BT_LIB_DIR="$(abspath $(BT_LIB_DIR))") \
	        F5_TOOLS="$(abspath $(F5_TOOLS))" $(EXPORT_TOOLS); \
	    monitor="$$root/si/out/si"; \
	    if [ -z "$(PREBUILT)" ]; then \
	        $(call package_image,tests/link/minimal,$$root/si/out/br23-sdk.tar.gz); \
	        monitor="$$root/consumer/out/si"; \
	        cmp "$$root/si/out/si.bin" "$$monitor.bin"; \
	    fi; \
	    $(PYTHON) tests/addresses.py "$$monitor.elf" "$$monitor.layout.json"; \
	    SI_REFERENCE_ELF= SI_ELF="$$monitor.elf" $(PYTEST) tests/image/test_minimal.py

# Tests of code that touches no hardware, built for the machine that runs
# make and run there with the sanitizers on, as those of main/ are. Each names
# the firmware sources it links and defines what those need from other modules.
HOSTCC ?= cc
HOSTFLAGS ?= -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Werror -fno-strict-aliasing \
             -fsanitize=address,undefined -fno-sanitize-recover=all
NATIVE := $(OUT)/native
NATIVE_SDK := $(addprefix $(NATIVE)/test_,list smp)
NATIVE_TEST_FILES := $(patsubst tests/native/test_%.c,$(NATIVE)/test_%,$(wildcard tests/native/test_*.c))
NATIVE_APP := $(filter-out $(NATIVE_SDK),$(NATIVE_TEST_FILES))
NATIVE_TESTS := $(NATIVE_APP) $(if $(PREBUILT),,$(NATIVE_SDK))
$(NATIVE_APP): private HOST_INCLUDES := $(APP_INCLUDES) -iquote $(or $(PATCHED_HEADERS),$(JIELI_HEADERS))
$(NATIVE_SDK): private HOST_INCLUDES := -iquote $(PLATFORM)
$(NATIVE)/test_axis: $(APP)/profile/axis.c
$(NATIVE)/test_battery: $(APP)/power/battery.c | $(STAGED)
$(NATIVE)/test_frame: $(APP)/link/frame.c
$(NATIVE)/test_list: $(PLATFORM)/base/list.c
$(NATIVE)/test_reports: $(APP)/usb/reports.c
$(NATIVE)/test_smp: $(PLATFORM)/btstack/aes128.c $(PLATFORM)/btstack/smp_block.c
$(NATIVE)/test_%: tests/native/test_%.c tests/native/host.h FORCE
	@mkdir -p $(@D)
	@$(HOSTCC) $(HOSTFLAGS) -include tests/native/host.h -iquote $(PLATFORM)/include_lib \
	    $(HOST_INCLUDES) $(filter %.c,$^) -o $@
native: $(NATIVE_TESTS)
ifneq ($(PREBUILT),)
	@echo "Binary SDK. The SDK build tests and native list and smp tests need sources."
endif
	@set -e; for test in $(NATIVE_TESTS); do $$test; done

# Compare with the factory image, function by function and in whole scenarios.
# T=vm runs test_diff_vm.py, and T=arm_switch the scenario test_arm_switch.py.
# Only the complete suite writes the coverage report.
ONE_FILE := $(wildcard tests/diff/test_diff_$(T).py tests/scenario/test_$(T).py)
.PHONY: diff diff-file diff-suites
diff: $(if $(T),diff-file,diff-suites)
diff-file diff-suites: $(IMAGE) $(REF_LAYOUT) | $(EMU) main-elf
diff-file:
	$(if $(ONE_FILE),,$(error No comparison or scenario $(T) in tests))
	$(COMPARE) $(ONE_FILE) $(PARALLEL)
diff-suites:
	$(COMPARE) tests/diff tests/scenario $(if $(K),,--execution) $(PARALLEL)

# The lines of the sources that the comparisons execute in this image, see
# tests/lines.py. T names one file as for diff, and without it every scenario
# runs. D=apps/dongle/profile also lists the lines of that directory which none reached.
D ?=
LINES := $(OUT)/lines.json
.PHONY: lines
lines: $(IMAGE) $(REF_LAYOUT) | $(EMU) main-elf
	$(if $(T),$(if $(ONE_FILE),,$(error No comparison or scenario $(T) in tests)))
	$(COMPARE) $(or $(ONE_FILE),tests/scenario) --lines $(LINES) $(PARALLEL)
	SI_PLATFORM="$(abspath $(PLATFORM))" $(PYTHON) tests/lines.py $(OUT)/si.elf $(LINES) $(D)

# Whether the comparisons notice a change to the sources, see
# tools/mutations.py. M is the file of changes, and T the files of tests that
# run against each of them.
M ?=
.PHONY: mutations
mutations:
	$(if $(M),,$(error M names the file of changes, as in M=changes.txt T=flashplay_profiles))
	+SI_PLATFORM="$(abspath $(PLATFORM))" MAKE="$(MAKE)" $(PYTHON) tools/mutations.py "$(abspath $(M))" $(T)
