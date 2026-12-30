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
	$(BR23_BUILD) $(ADC_INCLUDES) -Dadc_init=adc_start -Dadc_isr=adc_irq \
	    -Dlocal_irq_disable=interrupt_lock -Dlocal_irq_enable=interrupt_unlock \
	    -Dp33_and_1byte=p33_and -Dp33_or_1byte=p33_or $(BR23_OBJECT)
$(DRIVER_OUT)/br23_adc.o: compat/br23_adc.c $(DRIVER_OUT)/include_lib/driver/cpu/br23/asm/adc_api.h
$(DRIVER_OUT)/br23_shared.o: compat/br23_shared.c
$(DRIVER_OUT)/br23_adc.o $(DRIVER_OUT)/br23_shared.o:
	$(PORT_CC) $(ADC_INCLUDES) -c $< -o $@
$(DRIVER_OUT)/charge.o: $(DRIVER_OUT)/cpu/br23/charge.c
	$(BR23_BUILD) $(BR23_CPU) -Dchg_con0=charger_control -Dp33_rx_1byte=p33_read -Dp33_tx_1byte=p33_write \
	    -Dlocal_irq_enable=interrupt_unlock -Dlocal_irq_disable=interrupt_lock \
	    -Dget_vbat_trim=battery_trim -Dusr_timer_del=timer_high_cancel $(BR23_OBJECT)
$(DRIVER_OUT)/br23_charge.o: compat/br23_charge.c
	$(PORT_CC) $(BR23_CPU) -c $< -o $@

USB_FLAGS := $(BR23_CPU) -isystem "$(SDK_PATH)/apps/common/usb" \
             -DCONFIG_RELEASE_ENABLE -DTCFG_PC_ENABLE=1
$(DRIVER_OUT)/usb_config.o: $(DRIVER_OUT)/apps/common/usb/usb_config.c
	$(BR23_BUILD) -I$(abspath $(APP))/include $(USB_FLAGS) -idirafter $(abspath $(PLATFORM)) \
	    -include usb_common_def.h $(BR23_OBJECT)
$(DRIVER_OUT)/br23_usb.o: compat/br23_usb.c
	$(PORT_CC) $(USB_FLAGS) -c $< -o $@
$(DRIVER_OUT)/debug.o: $(DRIVER_OUT)/apps/debug.c
	cd $(DRIVER_OUT) && $(BOARD_CC) -Werror -flto -fno-common -ffunction-sections -fdata-sections \
	    -I$(abspath $(APP))/include $(BR23_CPU) $(BR23_OBJECT)

# Only the early oscillator callback and RF setter belong to this comparison.
# Run LTO first so the rest of RF.o's shared .bt_rf_code section can be dropped.
CAP_REGISTRATION := __initcall_app_chip_set_osc_cap
$(DRIVER_OUT)/osc_cap.o: $(DRIVER_OUT)/cpu/br23/setup.c
	$(BR23_BUILD) -flto -Dapp_chip_set_osc_cap=radio_defaults $(BR23_CPU) \
	    -I"$(SDK_PATH)/include_lib/btctrler" -I"$(SDK_PATH)/apps/soundbox/include" \
	    -I"$(SDK_PATH)/apps/soundbox/board/br23" -I"$(SDK_PATH)/apps/common/usb" \
	    -I"$(SDK_PATH)/apps/config/include" $(BR23_SOURCE) -o $(abspath $(@D))/setup.bc
	$(BIN)ar p "$(SDK_PATH)/include_lib/liba/br23/btctrler.a" RF.o > $(@D)/RF.bc
	@echo "d248abeeb6eb40f1a6651efb6e7715c57a505d7b2f5625521fd3eef39ba46585  $(@D)/RF.bc" | sha256sum -c -
	$(BIN)lto-wrapper --gc-sections --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
	    --plugin-opt=obj-path=$(@D)/osc.o -u rf -u $(CAP_REGISTRATION) -e radio_defaults \
	    -o $(@D)/osc.elf $(@D)/setup.bc $(@D)/RF.bc
	$(BIN)ld -r -S --gc-sections -u $(CAP_REGISTRATION) -o $@ $(@D)/osc.o

# Preserve registration order and the single radio configuration table.
BR23_REPLACED := $(addprefix $(OUT)/sdk/cpu/br23/,adc.o charger.o charger_detect.o charger_start.o \
                 port_wkup.o spi.o spi_pins.o) $(OUT)/sdk/usb/config.o
BR23_DRIVERS := $(addprefix $(DRIVER_OUT)/,spi.o port_wkup.o br23_shared.o adc.o br23_adc.o charge.o br23_charge.o \
                usb_config.o br23_usb.o osc_cap.o)
$(BR23_DRIVERS) $(DRIVER_OUT)/debug.o: $(DRIVER_OUT)/.patched
DRIVER_PLATFORM := $(filter-out $(BR23_REPLACED),$(subst $(OUT)/sdk/cpu/br23/osc_cap.o,\
                   $(DRIVER_OUT)/osc_cap.o,$(PLATFORM_OBJECTS))) $(filter-out %/osc_cap.o,$(BR23_DRIVERS)) \
                   $(SPI_PROBE)/port.o
DRIVER_SUPPORT := $(subst $(OUT)/sdk/lib/debug.o,$(DRIVER_OUT)/debug.o,$(SDK_OBJECTS)) \
                  $(OUT)/sdk/uECC.o $(OUT)/sdk/params.o
$(DRIVER_OUT)/si.elf: private PLATFORM_LIB := $(DRIVER_PLATFORM)
$(DRIVER_OUT)/si.elf: private SUPPORT_LIB := $(DRIVER_SUPPORT)
$(DRIVER_OUT)/si.elf: private LINK += -u adc_add -u adc_next -u adc_sum
$(DRIVER_OUT)/si.elf: private VENDOR_LIBS += --defsym=rf=radio_config
$(DRIVER_OUT)/si.elf: $(APP_OBJECTS) $(filter-out $(PLATFORM_LIB) $(SUPPORT_LIB),$(LINK_INPUTS)) \
                       $(DRIVER_PLATFORM) $(DRIVER_SUPPORT) compat/soundbox.mk
	$(call link,$(APP_OBJECTS))

DRIVER_IMAGE := $(addprefix $(DRIVER_OUT)/si.,elf bin layout.json)
DRIVER_TEST := SI_ELF=$(DRIVER_OUT)/si.elf F5_MAIN_ELF="$(MAIN_ELF)" $(PYTEST)
.PHONY: check-sdk-drivers diff-sdk-drivers
check-sdk-drivers diff-sdk-drivers: $(DRIVER_IMAGE) | $(EMU) main-elf
check-sdk-drivers:
	$(DRIVER_TEST) tests/test_*.py tests/main tests/image/test_boot.py $(PARALLEL)
diff-sdk-drivers: $(REF_LAYOUT)
	SI_REFERENCE_ELF="$(REF_ELF)" $(DRIVER_TEST) tests/diff tests/scenario $(if $(K),,--execution) $(PARALLEL)
