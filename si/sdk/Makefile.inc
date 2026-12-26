# Both archives contain PI32v2 LLVM IR. Download them into the ignored tree.
SDK_DIR := $(WORK)/lib
TOOLBOX := $(SDK_DIR)/crypto_toolbox_Osize.a
CONTROLLER := $(SDK_DIR)/btctrler.a
crypto_toolbox_Osize.a_SHA := 7108471de3a0f41d8d22cf6c251a94004789d3cb811b52c3a38b1bf749edfa45
btctrler.a_SHA := ea9756b001e23d2e1619bba31bb97a761f01036f3dfead57b44e52f71147be2c
AC63 := https://raw.githubusercontent.com/Jieli-Tech/fw-AC63_BT_SDK/00efdd41b474a85c259bbab5ce1992e54df3a354

.PHONY: sdk
sdk: $(TOOLBOX) $(CONTROLLER)
	@printf '%s\n' $(foreach file,$^,"$($(notdir $(file))_SHA)  $(file)") | sha256sum -c -

$(TOOLBOX) $(CONTROLLER):
	@mkdir -p $(@D)
	curl -fsSL --retry 3 "$(AC63)/include_lib/liba/br23/$(@F)" -o $@
	@echo "$($(@F)_SHA)  $@" | sha256sum -c -

ifeq ($(SDK),1)
OUT ?= out/sdk
SDK_MODE := --sdk
SDK_REPLACED := bluetooth/format.c
LTO := $(OUT)/system/fault.o
ADAPTERS := $(addprefix $(OUT)/sdk/,config.o ssp.o classic.o curve.o)
SDK_INPUTS := $(ADAPTERS) $(OUT)/sdk/params.o $(CONTROLLER) $(TOOLBOX)
# Link only the controller's pairing parameter. A relocatable LTO link
# exports all of lmp.o and would retain unrelated TWS policy tables.
$(OUT)/sdk/params.o: $(CONTROLLER) sdk/Makefile.inc | sdk
	@mkdir -p $(@D)
	$(BIN)lto-wrapper --gc-sections --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
	    --plugin-opt=obj-path=$@.lto.o -u local_private_key -e local_private_key -o $@.elf $<
	$(BIN)ld -r --gc-sections -u local_private_key -o $@ $@.lto.o

$(LTO) $(ADAPTERS): CFLAGS += -flto
$(LTO) $(ADAPTERS): sdk/Makefile.inc | sdk
-include $(ADAPTERS:.o=.d)
LINK = $(BIN)lto-wrapper --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
       --plugin-opt=obj-path=$@.lto.o -u ssp_public_key -u ssp_shared_secret \
       -u ssp_confirm -u ssp_compare -u ssp_check -u ssp_link_key \
       -u classic_encryption_key -u classic_authenticate -u classic_initialization_key \
       -u classic_combination_key -u __vsprintf_len -u __vsprintf \
       --defsym=packet_size=__vsprintf_len --defsym=packet_encode=__vsprintf
endif
