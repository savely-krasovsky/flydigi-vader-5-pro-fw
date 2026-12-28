# The archives contain PI32v2 LLVM IR. Download them into the ignored tree.
SDK_DIR := $(WORK)/lib
TOOLBOX := $(SDK_DIR)/crypto_toolbox_Osize.a
CONTROLLER := $(SDK_DIR)/btctrler.a
crypto_toolbox_Osize.a_SHA := 7108471de3a0f41d8d22cf6c251a94004789d3cb811b52c3a38b1bf749edfa45
btctrler.a_SHA := ea9756b001e23d2e1619bba31bb97a761f01036f3dfead57b44e52f71147be2c
AC63 := https://raw.githubusercontent.com/Jieli-Tech/fw-AC63_BT_SDK/00efdd41b474a85c259bbab5ce1992e54df3a354

# The host uses the single-curve micro-ecc interface from before v1.0.
UECC_DIR := $(SDK_DIR)/micro-ecc
UECC_URL := https://raw.githubusercontent.com/kmackay/micro-ecc/2bc81fd84556f01768f37fa60e85f2187ac00c8a
UECC_FILES := $(addprefix $(UECC_DIR)/,uECC.c uECC.h LICENSE.txt)
uECC.c_SHA := cc3bf31712f047d978825de131d8e54e4193cf1ef1ac8889be6bd675afd677f8
uECC.h_SHA := b79bc21e10462b888362616f3649e4874c351f5fc95e910fce89c5e77bbf5c81
LICENSE.txt_SHA := ffd8b033d2df7568c25a98866bd92b1656f7da82d7f813c0b2eb85ec36611193

.PHONY: sdk
sdk: $(TOOLBOX) $(CONTROLLER) $(UECC_FILES)
	@printf '%s\n' $(foreach file,$^,"$($(notdir $(file))_SHA)  $(file)") | sha256sum -c -

$(TOOLBOX) $(CONTROLLER): SDK_URL := $(AC63)/include_lib/liba/br23
$(UECC_FILES): SDK_URL := $(UECC_URL)
$(TOOLBOX) $(CONTROLLER) $(UECC_FILES):
	@mkdir -p $(@D)
	curl -fsSL --retry 3 "$(SDK_URL)/$(@F)" -o $@
	@echo "$($(@F)_SHA)  $@" | sha256sum -c -

ifeq ($(SDK),1)
OUT ?= out/sdk
SDK_MODE := --sdk
ADAPTERS := $(addprefix $(OUT)/sdk/,config.o ssp.o classic.o curve.o)
SDK_INPUTS := $(OUT)/sdk/uECC.o $(OUT)/sdk/params.o $(CONTROLLER) $(OUT)/sdk/bigint.o $(TOOLBOX)

# Link only the controller's pairing parameter. A relocatable LTO link
# exports all of lmp.o and would retain unrelated TWS policy tables.
$(OUT)/sdk/params.o: $(CONTROLLER) sdk/Makefile.inc | sdk
	@mkdir -p $(@D)
	$(BIN)lto-wrapper --gc-sections --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
	    --plugin-opt=obj-path=$@.lto.o -u local_private_key -e local_private_key -o $@.elf $<
	$(BIN)ld -r --gc-sections -u local_private_key -o $@ $@.lto.o

# Recompile the two count tests from the SDK's LLVM input. Resolve this
# member before the toolbox so the linker loads only one copy of bigint.
$(OUT)/sdk/bigint.o: $(TOOLBOX) sdk/counts.py sdk/Makefile.inc | sdk
	@mkdir -p $(@D)
	$(BIN)ar p $< bigint.o | $(PI32_CLANG) -target pi32v2 -mcpu=r3 -S -emit-llvm -x ir - -o $(@D)/bigint.ll
	$(PYTHON) sdk/counts.py < $(@D)/bigint.ll > $(@D)/counts.ll
	$(PI32_CLANG) -target pi32v2 -mcpu=r3 -c -emit-llvm -x ir $(@D)/counts.ll -o $@

# Use the generic multiplication routine for squaring, as in the BR23 build.
UECC_FLAGS := -I$(UECC_DIR) -DuECC_CURVE=uECC_secp192r1 -DuECC_SQUARE_FUNC=0
$(OUT)/sdk/curve.o: CFLAGS += $(UECC_FLAGS)
$(OUT)/sdk/curve.o: $(UECC_DIR)/uECC.h
# Supply BR23 entropy in the bare-metal port. Keep the downloaded
# source intact and compile the port only in the SDK output directory.
$(OUT)/sdk/uECC.c: $(UECC_DIR)/uECC.c sdk/br23-random.patch | sdk
	@mkdir -p $(@D)
	patch --batch --fuzz=0 --silent -o $@ $< sdk/br23-random.patch

$(OUT)/sdk/uECC.o: $(OUT)/sdk/uECC.c $(UECC_DIR)/uECC.h driver/br23.h sdk/Makefile.inc Makefile reconstruction/compiler.mk | sdk
	$(PI32_CLANG) $(CFLAGS) $(OPT) -flto $(UECC_FLAGS) -MMD -MP -c $< -o $@

$(ADAPTERS): sdk/Makefile.inc | sdk
-include $(OUT)/sdk/uECC.d
SDK_LINK := -u ssp_public_key -u ssp_shared_secret \
       -u ssp_confirm -u ssp_compare -u ssp_check -u ssp_link_key \
       -u classic_encryption_key -u classic_authenticate -u classic_initialization_key \
       -u classic_combination_key
endif
