# A source build and a packaged SDK supply the same files to the linker.
LIB_DIR := $(or $(PREBUILT),$(OUT)/liba/br23)
PLATFORM_LIB := $(LIB_DIR)/platform.a
SUPPORT_LIB := $(LIB_DIR)/support.a
STARTUP := $(addprefix $(LIB_DIR)/,switch.o reset.o)
BT_ROOT := $(if $(strip $(BT_LIB_DIR)),$(abspath $(BT_LIB_DIR)),$(LIB_DIR))
BT_LIBS := $(addprefix $(BT_ROOT)/,btstack.a btctrler.a)
BT_MANIFEST := $(BT_ROOT)/bluetooth.sha256
BR23_SELECTED := $(if $(PREBUILT),$(wildcard $(LIB_DIR)/br23.a),$(LIB_DIR)/br23.a)
SDK_LIBS := $(BR23_SELECTED) $(PLATFORM_LIB) $(BT_LIBS) $(BT_MANIFEST) $(STARTUP) $(SUPPORT_LIB)

# These two BR23 libraries contain PI32v2 LLVM IR. The vendor controller
# contributes only selected routines. SI has a controller of its own.
$(filter-out $(wildcard $(VENDOR_LIBS)),$(VENDOR_LIBS)):
	$(error Missing $@. Check SDK_ROOT or run tools/setup.sh)

.PHONY: libs
libs: $(BT_LIBS) $(BT_MANIFEST)

# A kit unpacked over a previous release may still contain retired headers.
# Check the file list as well as the hashes, even with an external BT_LIB_DIR.
sdk_checksums = find -L include_lib liba linker -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum

# Never apply a recipe to an input archive, even when sources have changed.
ifneq ($(PREBUILT),)
$(filter-out $(wildcard $(SDK_LIBS)),$(SDK_LIBS)):
	$(error Incomplete SI SDK. Missing $@)
# support.a is built against the vendor controller. A replacement can
# still link with the old support library and produce a different image.
ifneq ($(shell cd "$(PLATFORM)" && $(sdk_checksums) | cmp -s sdk.sha256 - && echo ok),ok)
$(error Inconsistent SI SDK in $(PLATFORM). Extract a complete br23-sdk package)
endif
else
sdk_objects = $(patsubst $(PLATFORM)/%.c,$(OUT)/sdk/%.o,$(1))
COMPILE_RULES += $(PLATFORM)/soundbox.mk
include $(PLATFORM)/soundbox.mk

# Registries follow link order. USB polls before the kernel idle targets.
# Early init runs crystal settings, event service and SD file system in order.
DIRS := base cpu/br23 driver usb kernel system storage
PLATFORM_SOURCES := $(wildcard $(addprefix $(PLATFORM)/,$(addsuffix /*.c,$(DIRS))))
PLATFORM_SOURCES := $(filter-out $(PORT_SOURCES),$(PLATFORM_SOURCES))
PLATFORM_OBJECTS := $(call sdk_objects,$(PLATFORM_SOURCES))
PLATFORM_MEMBERS := $(SB)/setup.o $(PLATFORM_OBJECTS) $(SB_DRIVERS) \
                    $(filter-out $(OUT)/sdk/cpu/br23/clock_init.o,$(PORT_OBJECTS))
$(PLATFORM_LIB): $(PLATFORM_MEMBERS)

ifneq ($(strip $(BT_LIB_DIR)),)
$(filter-out $(wildcard $(BT_LIBS)),$(BT_LIBS)):
	$(error Missing SI archive $@. Build both with "make -C si libs" first)
else
BT_SOURCES := $(wildcard $(PLATFORM)/btstack/*.c $(PLATFORM)/btctrler/*.c)
BT_OBJECTS := $(call sdk_objects,$(BT_SOURCES))
BT_OUTPUTS := $(BT_LIBS)
$(LIB_DIR)/btstack.a: $(filter $(OUT)/sdk/btstack/%,$(BT_OBJECTS))
$(LIB_DIR)/btctrler.a: $(filter $(OUT)/sdk/btctrler/%,$(BT_OBJECTS))
endif

# Switching applications must not invalidate the SDK archives. Only a change
# in the SDK sources can remove a member or move it to another library.
SDK_LIST := $(OUT)/.sdk-sources
SDK_SOURCES := $(strip $(PLATFORM_SOURCES) $(PORT_SOURCES) $(BT_SOURCES))
ifneq ($(SDK_SOURCES),$(strip $(file <$(SDK_LIST))))
.PHONY: $(SDK_LIST)
endif
$(SDK_LIST):
	@mkdir -p $(@D)
	@printf '%s\n' $(SDK_SOURCES) > $@

# Start empty to drop removed members and keep objects with duplicate names.
$(PLATFORM_LIB) $(BT_OUTPUTS) $(SUPPORT_LIB): $(SDK_LIST)
	$(if $(filter %.o,$^),,$(error No SI sources for $@ under $(PLATFORM)))
	@mkdir -p $(@D)
	$(RM) $@
	$(BIN)ar rcsD $@ $(filter %.o,$^)

$(STARTUP): $(LIB_DIR)/%.o: $(PLATFORM)/kernel/%.S $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(PI32_CLANG) $(TARGET_FLAGS) -MMD -MP -c $< -o $@

# Low RAM starts at address zero, so a null packet or link is still a place to
# write to. The controller of the SDK does so, before it asserts.
$(addprefix $(OUT)/sdk/btctrler/,le_tx.o le_submit.o le_connection.o radio_test_rx.o radio_test_tx.o): \
    CFLAGS += -fallow-pointer-null
# context_irq has saved every register, so stack_switch must save none.
$(OUT)/sdk/kernel/stack.o: CFLAGS += -mllvm -force-attribute=stack_switch:naked

# The host uses the single-curve micro-ecc interface from before v1.0.
UECC_DIR := $(F5_TOOLS)/micro-ecc
UECC_INPUTS := $(UECC_DIR)/uECC.c $(UECC_DIR)/uECC.h
$(filter-out $(wildcard $(UECC_INPUTS)),$(UECC_INPUTS)):
	$(error Missing $@. Run tools/setup.sh or use "make doctor" to check the installation)

SDK_OBJECTS := $(addprefix $(OUT)/sdk/lib/,classic.o curve.o)
$(SDK_OBJECTS): CFLAGS += -flto
$(SUPPORT_LIB): $(SB)/apps/debug.o $(SDK_OBJECTS) $(OUT)/sdk/uECC.o $(OUT)/sdk/params.o

# Link only the controller's pairing parameter. Its object would bring in all of
# the SDK's link manager.
$(OUT)/sdk/params.o: $(BR23_LIB)/btctrler.a $(COMPILE_RULES)
	@mkdir -p $(@D)
	$(BIN)lto-wrapper --gc-sections --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
	    --plugin-opt=obj-path=$@.lto.o -u local_private_key -e local_private_key -o $@.elf $<
	$(BIN)ld -r --gc-sections -u local_private_key -o $@ $@.lto.o

# The routine for squaring is as large as the one for multiplication.
UECC_FLAGS := -I$(realpath $(UECC_DIR)) -DuECC_CURVE=uECC_secp192r1 -DuECC_SQUARE_FUNC=0
$(OUT)/sdk/lib/curve.o: CFLAGS += $(UECC_FLAGS)
$(OUT)/sdk/lib/curve.o: $(UECC_DIR)/uECC.h
# Supply BR23 entropy in the bare-metal port. The downloaded source stays as it is.
$(OUT)/sdk/uECC.c: $(UECC_DIR)/uECC.c $(PLATFORM)/lib/br23-random.patch $(TOOLS_FILE)
	@mkdir -p $(@D)
	patch --batch --fuzz=0 --silent -o $(abspath $@) $< $(PLATFORM)/lib/br23-random.patch
$(OUT)/sdk/uECC.o: $(OUT)/sdk/uECC.c $(UECC_DIR)/uECC.h $(PLATFORM)/include_lib/driver/br23.h $(COMPILE_RULES)
	$(call compile,sdk/uECC.c,$(UECC_FLAGS) -working-directory $(abspath $(OUT)) -fdebug-prefix-map=$(abspath $(OUT))/=./)
endif

# An external pair must match both the public headers and each other.
BT_SAVED := $(strip $(file <$(BT_MANIFEST)))
bt_checksums = cd "$(BT_ROOT)" && sha256sum btstack.a btctrler.a
BT_CURRENT := $(PUBLIC_ID) include_lib $(strip $(if $(BT_SAVED),$(shell $(bt_checksums) 2>/dev/null)))
ifneq ($(strip $(PREBUILT)$(BT_LIB_DIR)),)
ifeq ($(BT_SAVED),)
$(error Missing $(BT_MANIFEST). Rebuild the pair with make -C si libs)
else ifneq ($(firstword $(BT_SAVED)),$(PUBLIC_ID))
$(error Bluetooth libraries in $(BT_ROOT) do not match $(PLATFORM)/include_lib)
else ifneq ($(BT_SAVED),$(BT_CURRENT))
$(error Mismatched Bluetooth archives in $(BT_ROOT). Copy both libraries and bluetooth.sha256 together)
endif
else
# Only a source build owns the archives and may replace them.
ifneq ($(BT_SAVED),$(BT_CURRENT))
.PHONY: $(BT_LIBS)
endif
$(BT_MANIFEST): $(BT_LIBS)
	@{ echo "$(PUBLIC_ID)  include_lib"; $(bt_checksums); } > "$@"
endif

# Publish a fresh tree on every export. No removed header or archive member
# can leak through from a previous build. Keep the two controllers separate.
copy_headers = (mkdir -p "$(2)" && cd "$(1)" && $(header_files) -exec cp --parents -t "$(2)" {} +)
SDK_PACKAGE := $(OUT)/br23-sdk.tar.gz
.PHONY: sdk
sdk: $(SDK_LIBS) $(VENDOR_LIBS) $(ROM_SCRIPT) $(BOARD_ABI)
	@mkdir -p $(OUT)
	@set -eu; root=$$(mktemp -d); trap 'rm -rf "$$root"' EXIT; \
	    kit="$$root/br23-sdk"; mkdir -p "$$kit/liba/br23" "$$kit/include_lib/liba/br23"; \
	    $(call copy_headers,$(PLATFORM)/include_lib,$$kit/include_lib); \
	    (cd "$(PLATFORM)" && cp --parents -t "$$kit" linker/*.ld); \
	    cp "$(ROM_SCRIPT)" "$$kit/linker/rom.ld"; \
	    $(call copy_headers,$(JIELI_HEADERS),$$kit/include_lib/jieli); \
	    $(if $(PATCHED_HEADERS),$(call copy_headers,$(PATCHED_HEADERS),$$kit/include_lib/jieli);) \
	    cp $(SDK_LIBS) "$$kit/liba/br23/"; \
	    cp $(VENDOR_LIBS) "$$kit/include_lib/liba/br23/"; \
	    (cd "$$kit" && $(sdk_checksums) > sdk.sha256); \
	    tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner --mode=u+rwX,go+rX,go-w \
	        -czf "$$root/sdk.tar.gz" -C "$$root" br23-sdk; \
	    mv "$$root/sdk.tar.gz" "$(SDK_PACKAGE)"
	@echo "$(SDK_PACKAGE)"
