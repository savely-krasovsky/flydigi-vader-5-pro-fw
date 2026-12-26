# The archive is PI32v2 LLVM IR. Keep its LTO unit separate from the native C objects.
TOOLBOX := $(WORK)/lib/crypto_toolbox_Osize.a
TOOLBOX_SHA := 7108471de3a0f41d8d22cf6c251a94004789d3cb811b52c3a38b1bf749edfa45
AC63 := https://raw.githubusercontent.com/Jieli-Tech/fw-AC63_BT_SDK/00efdd41b474a85c259bbab5ce1992e54df3a354

.PHONY: sdk
sdk: $(TOOLBOX)
	@echo "$(TOOLBOX_SHA)  $<" | sha256sum -c -

$(TOOLBOX):
	@mkdir -p $(@D)
	curl -fsSL --retry 3 "$(AC63)/include_lib/liba/br23/$(@F)" -o $@
	@echo "$(TOOLBOX_SHA)  $@" | sha256sum -c -

ifeq ($(SDK),1)
OUT ?= out/sdk
SDK_MODE := --sdk
SDK_INPUTS := $(OUT)/sdk/ssp.o $(TOOLBOX)
$(OUT)/sdk/ssp.o: CFLAGS += -flto
$(OUT)/sdk/ssp.o: sdk/Makefile.inc | sdk
-include $(OUT)/sdk/ssp.d
LINK = $(BIN)lto-wrapper --plugin-opt=mcpu=r3 --plugin-opt=obj-path=$@.lto.o \
       -u ssp_confirm -u ssp_compare -u ssp_check -u ssp_link_key
endif
