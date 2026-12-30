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
        -isystem $(abspath $(BIN)../include) -ffunction-sections -fdata-sections -Werror \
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
$(SB_DRIVERS) $(SB)/apps/debug.o: $(SB)/%.o: $(STAGED)
	cd $(SB) && $(SB_CC) $(SB_FLAGS) $(SB_HEADERS) -c $*.c -o $*.o

# The SI side of the driver interfaces sees both sets of declarations.
PORT_SOURCES := $(addprefix $(PLATFORM)/,cpu/br23/driver_api.c cpu/br23/charge_event.c \
                cpu/br23/spi_gpio.c cpu/br23/clock_init.c usb/allocation.c)
PORT_OBJECTS := $(call sdk_objects,$(PORT_SOURCES))
$(OUT)/sdk/cpu/br23/driver_api.o: private PORT_FLAGS := $(SB_ADC)
$(OUT)/sdk/cpu/br23/clock_init.o: private PORT_FLAGS := -flto
$(OUT)/sdk/usb/allocation.o: private PORT_FLAGS := $(SB_USB)
$(PORT_OBJECTS): $(OUT)/sdk/%.o: $(PLATFORM)/%.c $(STAGED)
	@mkdir -p $(@D)
	$(SB_CC) -Wall -Wextra -Wmissing-prototypes $(PORT_FLAGS) $(SDK_FLAGS) \
	    -iquote $(abspath $(PLATFORM))/include_lib $(SB_HEADERS) -MD -MP -MT $@ -c ./$*.c -o $(abspath $@)

# Pull the library members used by the SI FreeRTOS port, device API and power
# drivers. Importing all of cpu.a would also pull in unused USB handlers.
SB_SYSTEM_OBJECTS := $(addprefix $(SB)/,list.o hwi.o memory.o circular_buf.o ASCII_lib.o device_api.o)
SB_CPU_OBJECTS := $(addprefix $(SB)/,p33.o efuse.o)
SB_RADIO := $(addprefix $(SB)/,RF.o analog.o)
$(SB_SYSTEM_OBJECTS): $(SB_LIB)/system.a
$(SB_CPU_OBJECTS): $(SB_LIB)/cpu.a
$(SB_RADIO): $(SB_LIB)/btctrler.a
$(SB_SYSTEM_OBJECTS) $(SB_CPU_OBJECTS) $(SB_RADIO): $(STAGED)
	$(BIN)ar p $(filter %.a,$^) $(@F) > $@
	@test -s $@
$(BR23_SELECTED): $(SB_SYSTEM_OBJECTS) $(SB_CPU_OBJECTS)
	@mkdir -p $(@D)
	$(RM) $@
	$(BIN)ar rcsD $@ $^

# Keep just the oscillator, PLL and modem entry points from the controller.
# Resolve startup against SI services without bundling a second scheduler.
$(SB)/hwi-symbols.o: $(SB)/hwi.o
	cd $(@D) && $(abspath $(PI32_CLANG)) $(TARGET_FLAGS) -Oz -c -x ir $(<F) -o $(@F)
SETUP_SERVICES := $(addprefix $(OUT)/sdk/cpu/br23/,clock.o clock_boot.o crc.o debug.o delay.o reset.o) \
                  $(addprefix $(OUT)/sdk/kernel/,kernel.o tick.o timer_list.o) \
                  $(LIB_DIR)/switch.o $(SB)/hwi-symbols.o
SETUP_EXPORTS := __initcall_app_chip_set_osc_cap bt_set_osc_cap bt_max_pwr_set bt_pll_para \
                 get_bt_osc_offset_flag bt_osc_offset_set get_bta_pll_bank read_bt_osc_internal \
                 bta_pll_bank_scan RF_mdm_init
$(SB)/setup.o: $(STAGED) $(SB)/apps/debug.o $(SB_RADIO) $(OUT)/sdk/cpu/br23/clock_init.o \
               $(SETUP_SERVICES)
	cd $(SB) && $(SB_CC) -flto $(SB_HEADERS) -include $(SB_CONFIG)/board_config.h \
	    -idirafter $(abspath $(PLATFORM))/include_lib -isystem $(SB_INC)/btctrler \
	    -isystem $(SOUNDBOX)/apps/common/usb -isystem $(SOUNDBOX)/apps/config/include \
	    -Dstack_magic=__irq_stack_guard -Dstack_magic0=__irq_stack_upper_guard \
	    -c cpu/br23/setup.c -o setup.bc
	$(BIN)lto-wrapper --gc-sections --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
	    --plugin-opt=obj-path=$(@D)/setup.lto.o -u rf $(addprefix -u,$(SETUP_EXPORTS)) -e setup_arch \
	    -o $(@D)/setup.elf $(@D)/setup.bc $(SB_RADIO) $(OUT)/sdk/cpu/br23/clock_init.o \
	    $(@D)/apps/debug.o $(addprefix -R,$(SETUP_SERVICES)) $(BIN)../lib/r3/libc.a
	$(BIN)ld -r --gc-sections -u setup_arch $(addprefix -u,$(SETUP_EXPORTS)) -o $@ $(@D)/setup.lto.o
