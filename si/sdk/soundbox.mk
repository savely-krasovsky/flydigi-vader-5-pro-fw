# Build only the Soundbox modules used by SI. The installed tree stays read-only.
SB := $(OUT)/soundbox
PATCHES := $(PLATFORM)/patches
PATCH_LIST := $(addprefix $(PATCHES)/,$(file <$(PATCHES)/series))
SB_LIB := $(SOUNDBOX)/include_lib/liba/br23
SB_INC := $(SOUNDBOX)/include_lib
SB_CONFIG := $(abspath $(PLATFORM))/include
SB_SYSTEM := -isystem $(SB_INC) -isystem $(SB_INC)/system -isystem $(SB_INC)/system/generic \
             -isystem $(SB_INC)/driver/cpu/br23 -isystem $(SB_INC)/driver -isystem $(SB_INC)/driver/device

# A missing staged header must never fall back to the unpatched SDK.
STAGED := $(SB)/.patched
ifneq ($(wildcard $(STAGED)),)
ifneq ($(strip $(file <$(PATCHED_SUMS))),$(strip $(if $(wildcard $(PATCHED_HEADERS)),\
        $(shell $(call header_sums,$(PATCHED_HEADERS))))))
.PHONY: $(STAGED)
endif
endif

# An SDK update can preserve file dates. The toolchain stamp includes the source tree.
$(STAGED): $(PATCHED_SUMS) $(COMPILE_RULES) $(PATCHES)/SHA256SUMS $(PATCHES)/series $(PATCH_LIST)
	@mkdir -p $(@D)
	@set -eu; cd "$(SOUNDBOX)"; \
	    sha256sum -c --quiet "$(abspath $(PATCHES))/SHA256SUMS"; \
	    cp --parents -t "$(abspath $(@D))" $$(awk '/\.[ch]$$/ {print $$2}' "$(abspath $(PATCHES))/SHA256SUMS"); \
	    cd "$(abspath $(@D))"; \
	    for p in $(abspath $(PATCH_LIST)); do patch -s -f -F0 -p1 -r - < "$$p"; done; \
	    $(call header_sums,$(PATCHED_HEADERS)) | cmp -s "$(abspath $(PATCHED_SUMS))" - || \
	        { echo "Unexpected patched headers in $(PATCHED_HEADERS)" >&2; exit 1; }
	@touch $@

# Assertions in the stock drivers embed __FILE__ in the image. Compile from
# the staged SDK so the strings are relative to its root on every machine.
SB_CC = $(abspath $(PI32_CLANG)) $(TARGET_FLAGS) -ffreestanding -Oz -std=gnu11 -g \
        $(PI32_HEADERS) -ffunction-sections -fdata-sections -Werror \
        -DCONFIG_CPU_BR23 -D__GCC_PI32V2__ -DCONFIG_FREE_RTOS_ENABLE \
        -Xclang -fdebug-compilation-dir -Xclang soundbox \
        -fdebug-prefix-map=$(SOUNDBOX)/=soundbox/ -fdebug-prefix-map=$(abspath $(PLATFORM))/=sdk/
SB_HEADERS := -I$(SB_CONFIG) $(SB_SYSTEM)
SB_USB := -isystem $(SOUNDBOX)/apps/common/usb -DCONFIG_RELEASE_ENABLE
SB_ADC := -I$(PATCHED_HEADERS)/driver/cpu/br23
SB_DRIVERS := $(addprefix $(SB)/,cpu/br23/spi.o cpu/br23/port_wkup.o cpu/br23/adc_api.o \
              cpu/br23/charge.o apps/common/usb/usb_config.o apps/soundbox/version.o)
$(SB)/cpu/br23/port_wkup.o: private SB_FLAGS := -include $(abspath $(PLATFORM))/include_lib/driver/port_wkup.h
$(SB)/cpu/br23/adc_api.o: private SB_FLAGS := $(SB_ADC)
$(SB)/apps/common/usb/usb_config.o: private SB_FLAGS := $(SB_USB) -idirafter $(abspath $(PLATFORM)) -include usb_common_def.h
$(SB)/apps/soundbox/version.o: private SB_FLAGS := -DCONFIG_RELEASE_ENABLE
$(SB)/apps/debug.o: private SB_FLAGS := -flto -fno-common
$(SB)/cpu/br23/setup.o: private SB_FLAGS := -Werror=date-time -include $(SB_CONFIG)/board_config.h \
    -idirafter $(abspath $(PLATFORM))/include_lib -isystem $(SB_INC)/btctrler \
    -isystem $(SOUNDBOX)/apps/common/usb -isystem $(SOUNDBOX)/apps/config/include \
    -Dstack_magic=__irq_stack_guard -Dstack_magic0=__irq_stack_upper_guard
$(SB_DRIVERS) $(SB)/apps/debug.o $(SB)/cpu/br23/setup.o: $(SB)/%.o: $(STAGED)
	cd $(SB) && $(SB_CC) $(SB_FLAGS) $(SB_HEADERS) -c $*.c -o $*.o

# The SI side of the driver interfaces sees both sets of declarations.
PORT_SOURCES := $(addprefix $(PLATFORM)/,cpu/br23/driver_api.c cpu/br23/charge_event.c \
                cpu/br23/spi_gpio.c cpu/br23/clock_init.c usb/allocation.c)
PORT_OBJECTS := $(call sdk_objects,$(PORT_SOURCES))
$(OUT)/sdk/cpu/br23/driver_api.o: private PORT_FLAGS := $(SB_ADC)
$(OUT)/sdk/usb/allocation.o: private PORT_FLAGS := $(SB_USB)
$(PORT_OBJECTS): $(OUT)/sdk/%.o: $(PLATFORM)/%.c $(STAGED)
	@mkdir -p $(@D)
	$(SB_CC) -Wall -Wextra -Wmissing-prototypes $(PORT_FLAGS) $(SDK_FLAGS) \
	    -iquote $(abspath $(PLATFORM))/include_lib $(SB_HEADERS) -MD -MP -MT $@ -c ./$*.c -o $(abspath $@)

# Import only the BR23 drivers and kernel services used by SI.
SB_SYSTEM_OBJECTS := $(addprefix $(SB)/,list.o hwi.o init.o memory.o \
                            syscfg_api.o cfg_bin.o cfg_btif.o circular_buf.o ASCII_lib.o device_api.o)
SB_CPU_OBJECTS := $(addprefix $(SB)/,crc16.o p33.o efuse.o gpio.o lp_timer_hw.o usb.o usb_phy.o)
SB_RADIO := $(addprefix $(SB)/,RF.o analog.o)
SB_MEMBERS := $(SB_SYSTEM_OBJECTS) $(SB_CPU_OBJECTS) $(SB_RADIO) $(SB)/authentication.o
$(SB_SYSTEM_OBJECTS): $(SB_LIB)/system.a
$(SB_CPU_OBJECTS): $(SB_LIB)/cpu.a
$(SB_RADIO): $(SB_LIB)/btctrler.a
# AC63 2.4 preserves the .c suffix on object names.
$(SB)/authentication.o: private SB_MEMBER = $(filter authentication.o authentication.c.o,\
    $(shell $(BIN)ar t $(filter %.a,$^)))
$(SB)/authentication.o: $(BR23_LIB)/btctrler.a
$(SB_MEMBERS): $(STAGED)
	$(BIN)ar p $(filter %.a,$^) "$(or $(SB_MEMBER),$(@F))" > $@
	@test -s $@
$(BR23_SELECTED): $(SB_MEMBERS)
	@mkdir -p $(@D)
	$(RM) $@
	$(BIN)ar rcsD $@ $^
