# The two libraries built from SI sources. Some objects register TWS channels
# but export no functions, so the link reads every member of these archives
# before --gc-sections discards unused code.
BT_ARCHIVES := btstack.a btctrler.a
ifneq ($(strip $(BT_LIB_DIR)),)
# A separate SI build owns these files. Never apply the archive recipe
# to an input, even when the list of application sources has changed.
BT_LIBS := $(addprefix $(abspath $(BT_LIB_DIR))/,$(BT_ARCHIVES))
$(filter-out $(wildcard $(BT_LIBS)),$(BT_LIBS)):
	$(error Missing SI archive $@. Build both with "make -C si libs" first)
else
BT_SOURCES := $(wildcard $(PLATFORM)/btstack/*.c $(PLATFORM)/btctrler/*.c)
BT_OBJECTS := $(call sdk_objects,$(BT_SOURCES))
BT_OUTPUTS := $(addprefix $(OUT)/liba/br23/,$(BT_ARCHIVES))
BT_LIBS := $(BT_OUTPUTS)

$(OUT)/liba/br23/btstack.a: $(filter $(OUT)/sdk/btstack/%,$(BT_OBJECTS))
$(OUT)/liba/br23/btctrler.a: $(filter $(OUT)/sdk/btctrler/%,$(BT_OBJECTS))
# Start with an empty archive so a renamed or removed member cannot survive.
$(BT_OUTPUTS): $(SOURCE_LIST)
	$(if $(filter %.o,$^),,$(error No SI sources for $@ under $(PLATFORM)))
	@mkdir -p $(@D)
	$(RM) $@
	$(BIN)ar rcsD $@ $(filter %.o,$^)
endif

.PHONY: libs
libs: $(BT_LIBS)

# By default tools/setup.sh installs these files. The archives of the BR23
# SDK contain PI32v2 LLVM IR. The host uses the single-curve micro-ecc
# interface from before v1.0.
TOOLBOX := $(BR23_LIB)/crypto_toolbox_Osize.a
VENDOR_CONTROLLER := $(BR23_LIB)/btctrler.a
UECC_DIR := $(F5_TOOLS)/micro-ecc
VENDOR_INPUTS := $(VENDOR_CONTROLLER) $(TOOLBOX) $(UECC_DIR)/uECC.c $(UECC_DIR)/uECC.h
$(filter-out $(wildcard $(VENDOR_INPUTS)),$(VENDOR_INPUTS)):
	$(error Missing $@. Run tools/setup.sh or use "make doctor" to check the installation)

SDK_OBJECTS := $(addprefix $(OUT)/sdk/lib/,config.o classic.o curve.o)
# The libraries test the settings in config.c. As LLVM IR they are constants,
# and the link drops the assertions that they switch off.
$(SDK_OBJECTS): CFLAGS += -flto
SDK_INPUTS := $(SDK_OBJECTS) $(OUT)/sdk/uECC.o $(OUT)/sdk/params.o $(VENDOR_CONTROLLER) $(TOOLBOX)

# Link only the controller's pairing parameter. Its object would bring in all of
# the SDK's link manager.
$(OUT)/sdk/params.o: $(VENDOR_CONTROLLER) $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(BIN)lto-wrapper --gc-sections --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
	    --plugin-opt=obj-path=$@.lto.o -u local_private_key -e local_private_key -o $@.elf $<
	$(BIN)ld -r --gc-sections -u local_private_key -o $@ $@.lto.o

# The routine for squaring is as large as the one for multiplication.
UECC_FLAGS := -I$(UECC_DIR) -DuECC_CURVE=uECC_secp192r1 -DuECC_SQUARE_FUNC=0
$(OUT)/sdk/lib/curve.o: CFLAGS += $(UECC_FLAGS)
$(OUT)/sdk/lib/curve.o: $(UECC_DIR)/uECC.h
# Supply BR23 entropy in the bare-metal port. The downloaded source stays as it is.
$(OUT)/sdk/uECC.c: $(UECC_DIR)/uECC.c $(PLATFORM)/lib/br23-random.patch $(TOOLS_FILE)
	@mkdir -p $(@D)
	patch --batch --fuzz=0 --silent -o $@ $< $(PLATFORM)/lib/br23-random.patch
$(OUT)/sdk/uECC.o: $(OUT)/sdk/uECC.c $(UECC_DIR)/uECC.h $(PLATFORM)/driver/br23.h $(COMPILE_RULES)
	$(PI32_CLANG) $(CFLAGS) $(UECC_FLAGS) -MMD -MP -c $< -o $@
