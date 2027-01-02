# Interface comparisons need just the candidate headers. Building an image
# takes the complete platform, including its reset code and linker scripts.
PLATFORM := sdk
SOUNDBOX ?= $(abspath $(F5_TOOLS)/$(F5_SOUNDBOX_DIR))
SDK_HEADERS_ONLY ?= 0
ifneq ($(SDK_HEADERS_ONLY),0)
ifneq ($(SDK_HEADERS_ONLY),1)
$(error Set SDK_HEADERS_ONLY to 0 or 1)
endif
ifeq ($(strip $(SDK_ROOT)),)
$(error SDK_HEADERS_ONLY=1 needs SDK_ROOT pointing to a JieLi release)
endif
endif
SDK_PROBES := check-sdk-app check-sdk-board check-sdk-headers check-sdk-spi check-sdk-charge check-sdk-clock
SDK_PROBES += check-sdk-spi-driver check-sdk-tasks diff-sdk-tasks
ifneq ($(and $(strip $(SDK_ROOT)),$(filter-out $(SDK_PROBES),$(or $(MAKECMDGOALS),all))),)
KIT := $(abspath $(SDK_ROOT))
ifneq ($(words $(KIT)),1)
$(error Use a path without spaces for SDK_ROOT)
endif
ifneq ($(wildcard $(KIT)/linker/image.ld),)
ifeq ($(SDK_HEADERS_ONLY),1)
$(error SDK_HEADERS_ONLY=1 is only for a JieLi release)
endif
PLATFORM := $(KIT)
KIT_INPUTS := $(KIT)
else
ifneq ($(and $(filter 0,$(SDK_HEADERS_ONLY)),$(wildcard $(KIT)/apps/soundbox/version.c)),)
override SOUNDBOX := $(KIT)
BR23_DIRS := $(KIT)/include_lib/liba/br23
else
JIELI := $(KIT)
endif
endif
endif

# A binary SDK keeps the original vendor archives alongside the SI libraries.
PREBUILT := $(wildcard $(PLATFORM)/liba/br23)
ifneq ($(PREBUILT),)
ifneq ($(wildcard $(PLATFORM)/kernel/reset.S),)
$(error Mixed SI sources and binary SDK in $(PLATFORM). Unpack br23-sdk into a separate directory)
endif
BR23_DIRS := $(PLATFORM)/include_lib/liba/br23
KIT_INPUTS := $(PLATFORM)
endif

JIELI_HEADERS := $(if $(PREBUILT),$(abspath $(PLATFORM))/include_lib/jieli,$(or $(JIELI),$(SOUNDBOX))/include_lib)
ifeq ($(wildcard $(JIELI_HEADERS)/system/generic/typedef.h),)
$(error Missing $(JIELI_HEADERS)/system/generic/typedef.h. Run tools/setup.sh or use a complete BR23 SDK)
endif
ifneq ($(JIELI),)
KIT_INPUTS := $(JIELI_HEADERS)
BR23_HEADERS := $(JIELI_HEADERS)/driver/cpu/br23
REQUIRED := $(addprefix $(BR23_HEADERS)/asm/,gpio.h spi.h charge.h clock.h wdt.h crc16.h power_interface.h efuse.h power/p33.h) \
            $(JIELI_HEADERS)/btctrler/hci_transport.h $(JIELI_HEADERS)/system/init.h \
            $(JIELI_HEADERS)/system/generic/circular_buf.h $(JIELI_HEADERS)/system/syscfg_id.h \
            $(JIELI_HEADERS)/system/timer.h $(JIELI_HEADERS)/system/fs/sdfile.h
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
endif

# A kit must supply one complete pair. Soundbox ships the speed build,
# AC63 the size build. Neither may be left over from a previous unpack.
ifneq ($(BR23_DIRS),)
BR23_FILES := btctrler.a crypto_toolbox_Osize.a crypto_toolbox_Ospeed.a
BR23_ARCHIVES := $(foreach d,$(BR23_DIRS),$(wildcard $(addprefix $(d)/,$(BR23_FILES))))
BR23_LIB := $(sort $(patsubst %/,%,$(dir $(BR23_ARCHIVES))))
BR23_TOOLBOX := $(notdir $(filter-out %/btctrler.a,$(BR23_ARCHIVES)))
ifneq ($(or $(word 2,$(BR23_LIB)),$(word 2,$(BR23_TOOLBOX))),)
$(error Mixed BR23 archives in $(BR23_LIB). Unpack one release into an empty directory)
endif
ifneq ($(words $(BR23_ARCHIVES)),2)
$(error Missing BR23 archives under $(KIT)$(if $(JIELI),. Set SDK_HEADERS_ONLY=1 to keep the installed pair))
endif
else
BR23_LIB := $(F5_TOOLS)/$(F5_BR23_DIR)
BR23_TOOLBOX := $(F5_BR23_TOOLBOX)
endif
VENDOR_LIBS := $(addprefix $(BR23_LIB)/,btctrler.a $(BR23_TOOLBOX))
ifeq ($(PREBUILT),)
# A source build can use installed libraries even with external headers.
KIT_INPUTS += $(abspath $(wildcard $(VENDOR_LIBS) $(SOUNDBOX) $(PLATFORM)/patches $(PLATFORM)/include))
ROM_SCRIPT := $(or $(JIELI_ROM),$(SOUNDBOX)/cpu/br23/maskrom_stubs.ld)
else
ROM_SCRIPT := $(PLATFORM)/linker/rom.ld
endif

SB := $(OUT)/soundbox
PATCHED_HEADERS := $(if $(PREBUILT),,$(abspath $(SB))/include_lib)
PATCHED_SUMS := $(if $(PREBUILT),,$(PLATFORM)/patches/headers.sha256)

# An archive unpacked over the same path may restore old modification times.
# The inode change time still records the replacement. A nested output
# directory must not make the build depend on its own stamp.
input_id = $(if $(1),$(firstword $(shell find -L $(1) -path "$(abspath $(OUT))" -prune -o \
           -type f -printf '%p %i %C@ %s\n' | LC_ALL=C sort | sha256sum)))
KIT_ID := $(call input_id,$(KIT_INPUTS))
# A shared struct can change while the names of all its accessors stay the
# same. Rebuild both sides of the interface, even after restoring old dates.
# Hash local and vendor paths separately so a relocated kit has the same ID.
header_files = find -L . -path ./jieli -prune -o -name '*.h'
header_sums = (cd "$(1)" && $(header_files) -print0 | LC_ALL=C sort -z | xargs -0r sha256sum)
# The first entry for a path wins, as in the compiler's include search.
# The exported kit already has the Soundbox headers in place.
public_id = { $(call header_sums,$(1)); { $(if $(3),cat "$(3)";) $(call header_sums,$(2)); } | LC_ALL=C sort -su -k2; } | sha256sum
PUBLIC_ID := $(firstword $(shell $(call public_id,$(PLATFORM)/include_lib,$(JIELI_HEADERS),$(PATCHED_SUMS))))
TOOL_PATHS := $(strip $(abspath $(F5_TOOLS) $(PI32_CLANG) $(PLATFORM) $(JIELI_HEADERS) $(BR23_LIB)) \
                     $(KIT_ID) $(PUBLIC_ID))
TOOLS_FILE := $(OUT)/.toolchain
ifneq ($(TOOL_PATHS),$(strip $(file <$(TOOLS_FILE))))
.PHONY: $(TOOLS_FILE)
else
# An older SDK may no longer exist. Its dependency files name its sources.
READ_DEPS := yes
endif
$(TOOLS_FILE): ../tools/toolchain.env $(PI32_CLANG)
	@mkdir -p $(@D)
	@$(RM) $(OUT)/sdk/*/*.d $(OUT)/sdk/*/*/*.d
	@$(RM) $(OUT)/liba/br23/switch.d $(OUT)/liba/br23/reset.d
	@printf '%s\n' $(TOOL_PATHS) > $@

COMPILE_RULES := Makefile sdk.mk $(TOOLS_FILE)
SOURCE_LIST := $(OUT)/.sources

# A source build and a packaged SDK supply the same files to the linker.
LIB_DIR := $(or $(PREBUILT),$(OUT)/liba/br23)
PLATFORM_LIB := $(LIB_DIR)/platform.a
SUPPORT_LIB := $(LIB_DIR)/support.a
STARTUP := $(addprefix $(LIB_DIR)/,switch.o reset.o)
ARCH_SETUP := $(if $(PREBUILT),$(LIB_DIR)/setup.o,$(SB)/cpu/br23/setup.o)
BT_ROOT := $(if $(strip $(BT_LIB_DIR)),$(abspath $(BT_LIB_DIR)),$(LIB_DIR))
BT_LIBS := $(addprefix $(BT_ROOT)/,btstack.a btctrler.a)
BT_MANIFEST := $(BT_ROOT)/bluetooth.sha256
BR23_SELECTED := $(LIB_DIR)/br23.a
SDK_LIBS := $(ARCH_SETUP) $(BR23_SELECTED) $(PLATFORM_LIB) $(BT_LIBS) $(BT_MANIFEST) $(STARTUP) $(SUPPORT_LIB)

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
PLATFORM_MEMBERS := $(PLATFORM_OBJECTS) $(SB_DRIVERS) $(PORT_OBJECTS)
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
UECC_FLAGS := -I$(realpath $(UECC_DIR)) -fdebug-prefix-map=$(realpath $(UECC_DIR))/=./work/toolchain/micro-ecc/ \
              -DuECC_CURVE=uECC_secp192r1 -DuECC_SQUARE_FUNC=0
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
sdk: $(SDK_LIBS) $(VENDOR_LIBS) $(ROM_SCRIPT)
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
	    tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner --mode=u=rw,go=r,a+X \
	        -czf "$$root/sdk.tar.gz" -C "$$root" br23-sdk; \
	    mv "$$root/sdk.tar.gz" "$(SDK_PACKAGE)"
	@echo "$(SDK_PACKAGE)"
