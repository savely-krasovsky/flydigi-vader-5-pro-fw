# Run the gamepad with selected drivers from AC695N Soundbox 0.0.6.
# Each invocation starts from the user's originals, even after replacing an SDK
# in place. Keep the input tree read-only and the regular SI build separate.
DRIVER_OUT := $(OUT)/tests/soundbox
DRIVER_SOURCES := $(addprefix $(DRIVER_OUT)/,$(shell awk '{print $$2}' compat/soundbox/SHA256SUMS))
$(DRIVER_OUT)/.patched: FORCE | check-sdk-board
	@set -eu; while read -r hash file; do \
	    install -Dm644 "$(SDK_PATH)/$$file" "$(@D)/$$file"; \
	done < compat/soundbox/SHA256SUMS; \
	cd "$(@D)"; \
	sha256sum -c --quiet "$(CURDIR)/compat/soundbox/SHA256SUMS"; \
	while read -r name; do \
	    patch -s -f -F0 -p1 -r - < "$(CURDIR)/compat/soundbox/$$name"; \
	done < "$(CURDIR)/compat/soundbox/series"
	@touch $@
$(DRIVER_SOURCES): $(DRIVER_OUT)/.patched ;

BR23_CC := $(PROBE_CC) -std=gnu11 -g -ffunction-sections -fdata-sections -Werror \
           -DCONFIG_CPU_BR23 -D__GCC_PI32V2__ -DCONFIG_FREE_RTOS_ENABLE
PORT_CC := $(BR23_CC) -Wall -Wextra -Wmissing-prototypes \
           -iquote $(PLATFORM) -iquote $(PLATFORM)/include_lib
BR23_INC := $(SDK_PATH)/include_lib
BR23_CPU := -isystem "$(BR23_INC)" -isystem "$(BR23_INC)/system" -isystem "$(BR23_INC)/system/generic" \
            -isystem "$(BR23_INC)/driver/cpu/br23" -isystem "$(BR23_INC)/driver" \
            -isystem "$(BR23_INC)/driver/device"

# The SPI and charger assertions embed __FILE__ in the load image.
# Use names relative to the SDK root, independent of OUT.
BR23_BUILD := cd $(DRIVER_OUT) && $(BR23_CC)
BR23_SOURCE = -c $(patsubst $(DRIVER_OUT)/%,%,$<)
BR23_OBJECT = $(BR23_SOURCE) -o $(abspath $@)

$(DRIVER_OUT)/spi.o: $(DRIVER_OUT)/cpu/br23/spi.c
	$(BR23_BUILD) $(BR23_CPU) $(BR23_OBJECT)
$(DRIVER_OUT)/port_wkup.o: $(DRIVER_OUT)/cpu/br23/port_wkup.c
	$(BR23_BUILD) $(BR23_CPU) -include $(abspath $(PLATFORM))/include_lib/driver/port_wkup.h $(BR23_OBJECT)

ADC_INCLUDES := -I$(abspath $(DRIVER_OUT))/include_lib/driver/cpu/br23 $(BR23_CPU)
$(DRIVER_OUT)/adc.o: $(DRIVER_OUT)/cpu/br23/adc_api.c $(DRIVER_OUT)/include_lib/driver/cpu/br23/asm/adc_api.h
	$(BR23_BUILD) $(ADC_INCLUDES) $(BR23_OBJECT)
$(DRIVER_OUT)/br23_shared.o: compat/br23_shared.c $(DRIVER_OUT)/include_lib/driver/cpu/br23/asm/adc_api.h
	$(PORT_CC) $(ADC_INCLUDES) -c $< -o $@
$(DRIVER_OUT)/charge.o: $(DRIVER_OUT)/cpu/br23/charge.c
	$(BR23_BUILD) $(BR23_CPU) $(BR23_OBJECT)
$(DRIVER_OUT)/br23_charge.o: compat/br23_charge.c
	$(PORT_CC) $(BR23_CPU) -c $< -o $@

USB_FLAGS := $(BR23_CPU) -isystem "$(SDK_PATH)/apps/common/usb" \
             -DCONFIG_RELEASE_ENABLE
$(DRIVER_OUT)/usb_config.o: $(DRIVER_OUT)/apps/common/usb/usb_config.c
	$(BR23_BUILD) -I$(abspath compat/soundbox/include) $(USB_FLAGS) -idirafter $(abspath $(PLATFORM)) \
	    -include usb_common_def.h $(BR23_OBJECT)
$(DRIVER_OUT)/br23_usb.o: compat/br23_usb.c
	$(PORT_CC) $(USB_FLAGS) -c $< -o $@
$(DRIVER_OUT)/version.o: $(DRIVER_OUT)/apps/soundbox/version.c
	$(BR23_BUILD) -I$(abspath compat/soundbox/include) $(BR23_CPU) -DCONFIG_RELEASE_ENABLE $(BR23_OBJECT)
$(DRIVER_OUT)/debug.o: $(DRIVER_OUT)/apps/debug.c
	cd $(DRIVER_OUT) && $(BOARD_CC) -Werror -flto -fno-common -ffunction-sections -fdata-sections \
	    -I$(abspath compat/soundbox/include) $(BR23_CPU) $(BR23_OBJECT)

# Linking the entire RF module with the installed controller would pull in
# another scheduler. Retain only the BR23 setup and the radio API SI uses.
SOUNDBOX_LIB := $(DRIVER_OUT)/include_lib/liba/br23
SOUNDBOX_RF := $(addprefix $(DRIVER_OUT)/,RF.bc analog.bc)
$(SOUNDBOX_RF): $(DRIVER_OUT)/%.bc: $(SOUNDBOX_LIB)/btctrler.a
	$(BIN)ar p $< $*.o > $@

# The unused USB SOF handler would otherwise pull in CPU USB and GPIO drivers.
SOUNDBOX_CPU := $(addprefix $(DRIVER_OUT)/,p33.bc efuse.bc)
$(SOUNDBOX_CPU): $(DRIVER_OUT)/%.bc: $(SOUNDBOX_LIB)/cpu.a
	$(BIN)ar p $< $*.o > $@

SETUP_EXPORTS := __initcall_app_chip_set_osc_cap bt_set_osc_cap bt_max_pwr_set bt_pll_para \
                 get_bt_osc_offset_flag bt_osc_offset_set get_bta_pll_bank read_bt_osc_internal \
                 bta_pll_bank_scan RF_mdm_init
$(DRIVER_OUT)/br23_setup.bc: compat/br23_setup.c $(DRIVER_OUT)/.patched
	$(PORT_CC) $(BR23_CPU) -flto -c $< -o $@
$(DRIVER_OUT)/setup.o: $(DRIVER_OUT)/cpu/br23/setup.c $(DRIVER_OUT)/debug.o $(SOUNDBOX_RF) \
                       $(DRIVER_OUT)/br23_setup.bc compat/soundbox/include/board_config.h \
                       compat/soundbox/include/app_config.h
	$(BR23_BUILD) -flto -I$(abspath compat/soundbox/include) $(BR23_CPU) \
	    -include $(abspath compat/soundbox/include/board_config.h) \
	    -idirafter $(abspath $(PLATFORM))/include_lib \
	    -isystem "$(BR23_INC)/btctrler" -isystem "$(SDK_PATH)/apps/common/usb" \
	    -isystem "$(SDK_PATH)/apps/config/include" \
	    -Dstack_magic=__irq_stack_guard -Dstack_magic0=__irq_stack_upper_guard \
	    $(BR23_SOURCE) -o $(abspath $(@D))/setup.bc
	$(BIN)lto-wrapper --gc-sections --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
	    --plugin-opt=obj-path=$(@D)/setup.lto.o -u rf $(addprefix -u,$(SETUP_EXPORTS)) -e setup_arch \
	    -o $(@D)/setup.elf $(@D)/setup.bc $(SOUNDBOX_RF) $(@D)/br23_setup.bc $(@D)/debug.o \
	    $(addprefix -R,$(SETUP_SERVICES)) $(BIN)../lib/r3/libc.a
	$(BIN)ld -r --gc-sections -u setup_arch $(addprefix -u,$(SETUP_EXPORTS)) -o $@ $(@D)/setup.lto.o

# Leave the installed controller archive intact when substituting the RF and analog drivers.
$(DRIVER_OUT)/btctrler.a: $(BT_ROOT)/btctrler.a $(DRIVER_OUT)/.patched
	install -m644 $< $@
	$(BIN)ar d $@ rf.o analog.o radio_scan.o

# Preserve registration order and the single radio configuration table.
BR23_REPLACED := $(addprefix $(OUT)/sdk/cpu/br23/,adc.o charger.o charger_detect.o charger_start.o \
                 efuse.o hwi.o p33.o port_wkup.o setup.o spi.o spi_pins.o)
BR23_REPLACED += $(addprefix $(OUT)/sdk/,kernel/list.o usb/config.o system/version.o)
BR23_SYSTEM := $(SOUNDBOX_LIB)/system.a
BR23_DRIVERS := $(addprefix $(DRIVER_OUT)/,spi.o port_wkup.o br23_shared.o adc.o \
                charge.o br23_charge.o usb_config.o br23_usb.o version.o)
$(BR23_DRIVERS) $(DRIVER_OUT)/debug.o: $(DRIVER_OUT)/.patched
BR23_BASE := $(filter-out $(BR23_REPLACED),$(PLATFORM_OBJECTS))
DRIVER_PLATFORM := $(subst $(OUT)/sdk/cpu/br23/osc_cap.o,$(DRIVER_OUT)/setup.o,$(BR23_BASE)) \
                   $(BR23_DRIVERS) $(SPI_PROBE)/port.o
# Resolve setup_arch against BR23 services while reducing the LTO modules.
# The final link supplies request_irq from the original system library.
$(DRIVER_OUT)/hwi-symbols.o: $(BR23_SYSTEM)
	$(BIN)ar p $< hwi.o | $(PI32_CLANG) $(TARGET_FLAGS) -Oz -c -x ir - -o $@
SETUP_SERVICES := $(addprefix $(OUT)/sdk/cpu/br23/,clock.o clock_boot.o crc.o debug.o delay.o reset.o) \
                  $(addprefix $(OUT)/sdk/kernel/,kernel.o tick.o timer_list.o) \
                  $(LIB_DIR)/switch.o $(DRIVER_OUT)/hwi-symbols.o
$(DRIVER_OUT)/setup.o: $(SETUP_SERVICES)
DRIVER_SUPPORT := $(subst $(OUT)/sdk/lib/debug.o,$(DRIVER_OUT)/debug.o,$(SDK_OBJECTS)) \
                  $(OUT)/sdk/uECC.o $(OUT)/sdk/params.o
$(DRIVER_OUT)/si.elf: private BT_LIBS := $(BT_ROOT)/btstack.a $(DRIVER_OUT)/btctrler.a
$(DRIVER_OUT)/si.elf: private PLATFORM_LIB := $(DRIVER_PLATFORM)
$(DRIVER_OUT)/si.elf: private SUPPORT_LIB := $(DRIVER_SUPPORT)
$(DRIVER_OUT)/si.elf: private VENDOR_LIBS += $(BR23_SYSTEM) $(SOUNDBOX_CPU)
$(DRIVER_OUT)/si.elf: $(APP_OBJECTS) $(filter-out $(PLATFORM_LIB) $(SUPPORT_LIB),$(LINK_INPUTS)) \
                       $(DRIVER_PLATFORM) $(DRIVER_SUPPORT) $(BR23_SYSTEM) $(SOUNDBOX_CPU) \
                       $(DRIVER_OUT)/btctrler.a compat/soundbox.mk
	$(call link,$(APP_OBJECTS))

DRIVER_IMAGE := $(addprefix $(DRIVER_OUT)/si.,elf bin layout.json)
DRIVER_TEST := SI_ELF=$(DRIVER_OUT)/si.elf F5_MAIN_ELF="$(MAIN_ELF)" $(PYTEST)
.PHONY: check-sdk-drivers diff-sdk-drivers
check-sdk-drivers diff-sdk-drivers: $(DRIVER_IMAGE) | $(EMU) main-elf check-sdk-app
check-sdk-drivers:
	$(DRIVER_TEST) tests/test_*.py tests/main tests/image/test_boot.py \
	    tests/image/test_soundbox.py $(PARALLEL)
diff-sdk-drivers: $(REF_LAYOUT)
	SI_REFERENCE_ELF="$(REF_ELF)" $(DRIVER_TEST) tests/diff tests/scenario $(if $(K),,--execution) $(PARALLEL)
