# What tools/setup.sh installs beside the compiler. The archives of the BR23
# SDK contain PI32v2 LLVM IR. The host uses the single-curve micro-ecc
# interface from before v1.0.
TOOLBOX := $(F5_TOOLS)/br23/crypto_toolbox_Osize.a
CONTROLLER := $(F5_TOOLS)/br23/btctrler.a
UECC_DIR := $(F5_TOOLS)/micro-ecc

ifeq ($(SDK),1)
ifneq ($(words $(wildcard $(TOOLBOX) $(CONTROLLER) $(UECC_DIR)/uECC.c)),3)
$(error No BR23 libraries or micro-ecc in "$(F5_TOOLS)". Run tools/setup.sh; "make doctor" lists what is missing)
endif
OUT ?= out/sdk
SDK_MODE := --sdk
ADAPTERS := $(addprefix $(OUT)/sdk/,config.o ssp.o classic.o curve.o)
SDK_INPUTS := $(OUT)/sdk/uECC.o $(OUT)/sdk/params.o $(CONTROLLER) $(OUT)/sdk/bigint.o $(TOOLBOX)

# Link only the controller's pairing parameter. A relocatable LTO link
# exports all of lmp.o and would retain unrelated TWS policy tables.
$(OUT)/sdk/params.o: $(CONTROLLER) sdk/Makefile.inc
	@mkdir -p $(@D)
	$(BIN)lto-wrapper --gc-sections --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
	    --plugin-opt=obj-path=$@.lto.o -u local_private_key -e local_private_key -o $@.elf $<
	$(BIN)ld -r --gc-sections -u local_private_key -o $@ $@.lto.o

# Recompile the two count tests from the SDK's LLVM input. Resolve this
# member before the toolbox so the linker loads only one copy of bigint.
$(OUT)/sdk/bigint.o: $(TOOLBOX) sdk/counts.py sdk/Makefile.inc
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
$(OUT)/sdk/uECC.c: $(UECC_DIR)/uECC.c sdk/br23-random.patch
	@mkdir -p $(@D)
	patch --batch --fuzz=0 --silent -o $@ $< sdk/br23-random.patch

$(OUT)/sdk/uECC.o: $(OUT)/sdk/uECC.c $(UECC_DIR)/uECC.h driver/br23.h sdk/Makefile.inc Makefile reconstruction/compiler.mk
	$(PI32_CLANG) $(CFLAGS) $(OPT) -flto $(UECC_FLAGS) -MMD -MP -c $< -o $@

$(ADAPTERS): sdk/Makefile.inc
-include $(OUT)/sdk/uECC.d
SDK_LINK := -u ssp_public_key -u ssp_shared_secret \
       -u ssp_confirm -u ssp_compare -u ssp_check -u ssp_link_key \
       -u classic_encryption_key -u classic_authenticate -u classic_initialization_key \
       -u classic_combination_key
endif
