# Controller radio and USB receiver of the Flydigi Vader 5 Pro, for the Telink
# B80. TARGET names the one to build. The Makefile at the top of the repository
# runs this one with the paths of the machine; on its own it builds into out/
# here with the tools in ../work/toolchain.
SHELL := sh
.DELETE_ON_ERROR:
.DEFAULT_GOAL := all

include ../tools/toolchain.env

# tools/setup.sh and tools/setup.ps1 install the SDK and compiler here.
F5_TOOLS ?= ../work/toolchain
F5_SDK ?= $(F5_TOOLS)/sdk/$(F5_SDK_VERSION)
F5_BIN ?= $(F5_TOOLS)/tc32/bin
# The tests read the same paths.
export F5_SDK F5_BIN
CROSS ?= $(abspath $(F5_BIN))/tc32-elf-
# The Windows compiler loads DLLs that sit next to it.
ifeq ($(OS)$(MAKELEVEL),Windows_NT0)
export PATH := $(abspath $(F5_BIN));$(PATH)
endif
HOSTCC ?= cc
PYTHON ?= python3
CLANG_TIDY ?= clang-tidy
CHIP := $(F5_SDK)/chip/B80
DRIVERS := $(CHIP)/drivers
CALIB := $(F5_SDK)/demo/vendor/common/B80/calibration
SDK_LIB := $(DRIVERS)/lib/libdriver_b80.a
LINK_SCRIPT := $(F5_SDK)/project/tlsr_tc32/B80/boot.link

TARGET ?= controller
OUT ?= out
ifeq ($(strip $(OUT)),)
$(error OUT is empty)
endif
override BUILD := $(OUT)/$(TARGET)
ifneq ($(TARGET),controller)
ifneq ($(TARGET),dongle)
$(error Unknown TARGET. Choose controller or dongle)
endif
endif

CFLAGS := -std=gnu99 -O2 -fshort-enums -fshort-wchar -fpack-struct \
          -ffunction-sections -fdata-sections -finline-small-functions -fms-extensions
# SDK headers are system headers, so their warnings stay out of this build.
CPPFLAGS := -DMCU_CORE_B80=1 -I$(TARGET) -Icommon -isystem $(DRIVERS) -isystem $(DRIVERS)/lib/include \
            -isystem $(F5_SDK)/common -isystem $(CALIB)
# The SDK's startup code turns off programming through USB D+ unless told
# not to. Without a debug pin that is the only way to reflash a dead device.
ASFLAGS := -DMCU_STARTUP_FLASH -DDP_THROUGH_SWIRE_DIS=0

CONFIG := Makefile ../tools/toolchain.env $(TARGET)/target.mk
include $(TARGET)/target.mk

# Say what is missing before make reports a rule it cannot find.
ifeq ($(wildcard $(SDK_LIB)),)
$(error No Telink SDK $(F5_SDK_VERSION) in "$(F5_SDK)". Run tools/setup.sh or tools/setup.ps1, or set F5_SDK; "make doctor" lists what is missing)
endif
ifeq ($(wildcard $(CROSS)gcc $(CROSS)gcc.exe),)
$(error No tc32-elf-gcc in "$(F5_BIN)". Run tools/setup.sh or tools/setup.ps1, or set F5_BIN; "make doctor" lists what is missing)
endif
IMAGE := $(BUILD)/$(NAME)

# flash_common lists every supported flash chip, so their drivers link too.
FLASH_CHIPS := 114485 1160c8 1164c8 13325e 136085 1360c8
SDK := string adc analog bsp clock flash flash_common $(addprefix flash_mid,$(FLASH_CHIPS)) \
       gpio timer $(SDK_EXTRA) usbhw watchdog calibration
SOURCES := $(wildcard common/*.c $(TARGET)/*.c)
MODULES := cstartup_flash div_mod $(SDK) $(basename $(notdir $(SOURCES)))
OBJECTS := $(addprefix $(BUILD)/,$(addsuffix .o,$(MODULES)))
vpath %.c $(TARGET) common $(DRIVERS) $(DRIVERS)/flash $(F5_SDK)/common $(CALIB)
vpath %.S $(CHIP)/boot $(F5_SDK)/common

.PHONY: all both controller dongle verify check link compile-commands lint inspect
all: $(IMAGE).bin

both: controller dongle
controller dongle:
	$(MAKE) TARGET=$@ all

# The tests read the image to test from F5_TARGET and OUT.
PYTEST = F5_TARGET=$(1) OUT="$(OUT)" $(PYTHON) -B -m pytest

verify: all
	$(call PYTEST,$(TARGET)) tests/test_image.py

# T=update runs tests/test_update.py alone, and K=reply the tests in what runs
# whose names match. test_link.py runs the two images against each other, so
# it has a target of its own, which waits for both.
T ?=
K ?=
check: all
	@test -z "$(T)" || test -f "tests/test_$(T).py" || \
		{ echo "No test $(T). The tests are: $(patsubst tests/test_%.py,%,$(wildcard tests/test_*.py))" >&2; exit 1; }
	$(call PYTEST,$(TARGET)) $(if $(T),tests/test_$(T).py,tests --ignore=tests/test_link.py) $(if $(K),-k "$(K)")

link: both
	$(call PYTEST,dongle) tests/test_link.py

# TARGET selects which build the shared sources are analyzed as. The file goes
# to the top of the repository, where clangd and CLion look for it.
compile-commands:
	$(PYTHON) -B tools/compile-commands.py "$(F5_SDK)" "$(F5_BIN)" $(TARGET)

# The shared sources are checked once per target, each time with its defines.
lint: compile-commands
	$(CLANG_TIDY) -p .. --quiet $(SOURCES)

$(BUILD):
	@mkdir -p $@

$(BUILD)/%.o: %.c $(CONFIG) | $(BUILD)
	$(CROSS)gcc $(CPPFLAGS) $(CFLAGS) -Werror=implicit-function-declaration -MMD -MP -c $< -o $@

$(BUILD)/%.o: %.S $(CONFIG) | $(BUILD)
	$(CROSS)gcc $(CPPFLAGS) $(ASFLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)

# The SDK sources are built as they are. Only this project is held to warnings.
$(addprefix $(BUILD)/,$(addsuffix .o,$(basename $(notdir $(SOURCES))))): CFLAGS += -Wall -Wextra -Werror

$(IMAGE).elf: $(OBJECTS) $(SDK_LIB) $(LINK_SCRIPT)
	$(CROSS)ld --gc-sections -T $(LINK_SCRIPT) -Map=$(IMAGE).map -o $@ $(OBJECTS) $(SDK_LIB)
	$(CROSS)size $@

$(IMAGE).raw: $(IMAGE).elf
	$(CROSS)objcopy -O binary $< $@

$(BUILD)/image-crc.exe: tools/image-crc.c $(CONFIG) | $(BUILD)
	$(HOSTCC) -O2 -std=c99 -Wall -Wextra $< -o $@

$(IMAGE).bin: $(IMAGE).raw $(BUILD)/image-crc.exe
	$(BUILD)/image-crc.exe $< $@

$(IMAGE).lst: $(IMAGE).elf
	$(CROSS)objdump -d $< > $@

$(BUILD)/symbols.txt: $(IMAGE).elf
	$(CROSS)nm -n -S $< > $@

inspect: $(IMAGE).bin $(IMAGE).lst $(BUILD)/symbols.txt
