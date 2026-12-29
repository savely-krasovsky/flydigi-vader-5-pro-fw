# Stock BR23 releases share a subset of the SI interfaces. Import those
# headers explicitly. All other names keep the SI definitions, even when
# the distribution has an unrelated header with the same name.
JIELI_HEADERS := $(JIELI)/include_lib
KIT_INPUTS := $(JIELI_HEADERS)
BR23_HEADERS := $(JIELI_HEADERS)/driver/cpu/br23
REQUIRED := $(addprefix $(BR23_HEADERS)/asm/,gpio.h spi.h charge.h clock.h power_interface.h) \
            $(JIELI_HEADERS)/btctrler/hci_transport.h $(JIELI_HEADERS)/system/init.h \
            $(JIELI_HEADERS)/system/generic/typedef.h
MISSING := $(filter-out $(wildcard $(REQUIRED)),$(REQUIRED))
ifneq ($(MISSING),)
$(error Expected the SI source tree or a BR23 SDK at SDK_ROOT=$(JIELI). Missing $(firstword $(MISSING)))
endif
ifeq ($(wildcard $(PLATFORM)/kernel/reset.S),)
$(error A JieLi distribution needs the reconstructed SI platform in $(PLATFORM))
endif

# The adapter includes the original declaration with angle brackets. This
# skips the SI include paths even when both headers share a relative name.
JIELI_FLAGS := -iquote $(CURDIR)/compat/include_lib -I$(CURDIR)/compat \
               -idirafter $(JIELI_HEADERS) -idirafter $(JIELI_HEADERS)/system \
               -idirafter $(JIELI_HEADERS)/system/generic -idirafter $(BR23_HEADERS)
# -idirafter marks the original SDK headers as system headers. Include
# them in dependency files so a change to a board declaration rebuilds SI.
DEPFLAGS := -MD -MP
BOARD_ABI := $(OUT)/compat/board.o

ifneq ($(SDK_HEADERS_ONLY),1)
# AC63 moved the BR23 archives to cpu/br23 in 2.0.
BR23_LIB := $(firstword $(dir $(wildcard $(JIELI_HEADERS)/liba/br23/btctrler.a \
                                          $(JIELI)/cpu/br23/liba/btctrler.a)))
BR23_LIB := $(patsubst %/,%,$(BR23_LIB))
ifeq ($(wildcard $(BR23_LIB)/crypto_toolbox_Osize.a),)
$(error Missing BR23 archives under $(JIELI). Set SDK_HEADERS_ONLY=1 to keep the installed pair)
endif
# AC63 2.1 moved sfc_suspend into cpu.a. The SI flash driver still uses the
# mask ROM entry, so a board can supply its own map with the new libraries.
JIELI_ROM := $(abspath $(or $(ROM_SCRIPT),$(JIELI)/cpu/br23/maskrom_stubs.ld))
ifeq ($(wildcard $(JIELI_ROM)),)
$(error Missing $(JIELI_ROM). Set ROM_SCRIPT to the board map or SDK_HEADERS_ONLY=1 for headers alone)
endif
KIT_INPUTS += $(BR23_LIB)/btctrler.a $(BR23_LIB)/crypto_toolbox_Osize.a $(JIELI_ROM)
endif
