JIELI_HEADERS := $(JIELI)/include_lib
KIT_INPUTS := $(JIELI_HEADERS)
BR23_HEADERS := $(JIELI_HEADERS)/driver/cpu/br23
REQUIRED := $(addprefix $(BR23_HEADERS)/asm/,gpio.h spi.h charge.h clock.h power_interface.h efuse.h) \
            $(JIELI_HEADERS)/btctrler/hci_transport.h $(JIELI_HEADERS)/system/init.h \
            $(JIELI_HEADERS)/system/generic/typedef.h $(JIELI_HEADERS)/system/syscfg_id.h
MISSING := $(filter-out $(wildcard $(REQUIRED)),$(REQUIRED))
ifneq ($(MISSING),)
$(error Expected the SI source tree or a BR23 SDK at SDK_ROOT=$(JIELI). Missing $(firstword $(MISSING)))
endif
ifeq ($(wildcard $(PLATFORM)/kernel/reset.S),)
$(error A JieLi distribution needs the reconstructed SI platform in $(PLATFORM))
endif

ifneq ($(SDK_HEADERS_ONLY),1)
# AC63 moved the BR23 archives to cpu/br23 in 2.0. After an upgrade in
# place either directory can contain files from the previous release.
BR23_DIRS := $(JIELI_HEADERS)/liba/br23 $(JIELI)/cpu/br23/liba
# AC63 2.1 moved sfc_suspend into cpu.a. The SI flash driver still uses the
# mask ROM entry, so a board can supply its own map with the new libraries.
JIELI_ROM := $(abspath $(or $(ROM_SCRIPT),$(JIELI)/cpu/br23/maskrom_stubs.ld))
ifeq ($(wildcard $(JIELI_ROM)),)
$(error Missing $(JIELI_ROM). Set ROM_SCRIPT to the board map or SDK_HEADERS_ONLY=1 for headers alone)
endif
endif
