# The archives contain PI32v2 LLVM IR. Download them into the ignored tree.
SDK_DIR := $(WORK)/lib
TOOLBOX := $(SDK_DIR)/crypto_toolbox_Osize.a
SYSTEM := $(SDK_DIR)/system.a
system.a_SHA := b0e5ace9499f02a704f12ce218c6e1be171d6dbfa5edfb1dd6d7d46cfa6ac665
CONTROLLER := $(SDK_DIR)/btctrler.a
crypto_toolbox_Osize.a_SHA := 7108471de3a0f41d8d22cf6c251a94004789d3cb811b52c3a38b1bf749edfa45
btctrler.a_SHA := ea9756b001e23d2e1619bba31bb97a761f01036f3dfead57b44e52f71147be2c
AC63 := https://raw.githubusercontent.com/Jieli-Tech/fw-AC63_BT_SDK/00efdd41b474a85c259bbab5ce1992e54df3a354

.PHONY: sdk
sdk: $(TOOLBOX) $(CONTROLLER) $(SYSTEM)
	@printf '%s\n' $(foreach file,$^,"$($(notdir $(file))_SHA)  $(file)") | sha256sum -c -

$(TOOLBOX) $(CONTROLLER) $(SYSTEM):
	@mkdir -p $(@D)
	curl -fsSL --retry 3 "$(AC63)/include_lib/liba/br23/$(@F)" -o $@
	@echo "$($(@F)_SHA)  $@" | sha256sum -c -

ifeq ($(SDK),1)
OUT ?= out/sdk
SDK_MODE := --sdk
SDK_REPLACED := bluetooth/format.c
ADAPTERS := $(addprefix $(OUT)/sdk/,config.o ssp.o classic.o curve.o)
SDK_INPUTS := $(ADAPTERS) $(OUT)/sdk/params.o $(OUT)/sdk/printf.o $(OUT)/sdk/vsprintf.o $(CONTROLLER) $(TOOLBOX)

# The controller formatter uses ordinary copies instead of the REP
# lowering used by the application. Compile its SDK IR separately.
$(OUT)/sdk/vsprintf.o: $(CONTROLLER) sdk/Makefile.inc | sdk
	@mkdir -p $(@D)
	$(BIN)ar p $(CONTROLLER) vsprintf.o | $(PI32_CLANG) -target pi32v2 -mcpu=r3 \
	    -ffunction-sections $(OPT) -c -x ir - -o $@

# Link only the controller's pairing parameter. A relocatable LTO link
# exports all of lmp.o and would retain unrelated TWS policy tables.
$(OUT)/sdk/params.o: $(CONTROLLER) sdk/Makefile.inc | sdk
	@mkdir -p $(@D)
	$(BIN)lto-wrapper --gc-sections --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
	    --plugin-opt=obj-path=$@.lto.o -u local_private_key -e local_private_key -o $@.elf $<
	$(BIN)ld -r --gc-sections -u local_private_key -o $@ $@.lto.o

# The HID SDK lets LTO drop unused libc exports. Keep the system
# formatter in its own translation unit so its string pool stays intact.
$(OUT)/sdk/printf-stdarg.o: $(SYSTEM) sdk/Makefile.inc | sdk
	@mkdir -p $(@D)
	$(BIN)ar p $< printf-stdarg.o > $@

$(OUT)/sdk/printf.o: $(OUT)/sdk/log.o $(OUT)/sdk/printf-stdarg.o | sdk
	$(BIN)lto-wrapper --gc-sections --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
	    --plugin-opt=-dont-used-symbol-list=malloc,free,sprintf,printf,puts,putchar \
	    --plugin-opt=obj-path=$@ -u vprintf -u perror -e vprintf -o $@.elf $^

$(ADAPTERS) $(OUT)/sdk/log.o: CFLAGS += -flto
$(ADAPTERS) $(OUT)/sdk/log.o: sdk/Makefile.inc | sdk
-include $(ADAPTERS:.o=.d)
SDK_LINK := -u ssp_public_key -u ssp_shared_secret \
       -u ssp_confirm -u ssp_compare -u ssp_check -u ssp_link_key \
       -u classic_encryption_key -u classic_authenticate -u classic_initialization_key \
       -u classic_combination_key -u __vsprintf_len -u __vsprintf \
       --defsym=packet_size=__vsprintf_len --defsym=packet_encode=__vsprintf
endif
