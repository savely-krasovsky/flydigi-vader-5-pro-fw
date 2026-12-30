# Build only the Soundbox modules used by SI. The installed tree stays read-only.
PATCHES := $(PLATFORM)/patches
PATCH_LIST := $(addprefix $(PATCHES)/,$(file <$(PATCHES)/series))
SB_LIB := $(SOUNDBOX)/include_lib/liba/br23
SB_INC := $(SOUNDBOX)/include_lib
SB_CONFIG := $(abspath $(PLATFORM))/include
SB_SYSTEM := -isystem $(SB_INC) -isystem $(SB_INC)/system -isystem $(SB_INC)/system/generic \
             -isystem $(SB_INC)/driver/cpu/br23 -isystem $(SB_INC)/driver -isystem $(SB_INC)/driver/device

# Verify the patched sources before reusing a previous build. Include the
# entire header list so a stray header cannot shadow an SDK declaration.
STAGED := $(SB)/.patched
ifneq ($(strip $(file <$(PATCHED_SUMS))),$(strip $(shell cd "$(SB)" 2>/dev/null && \
        sha256sum -c --status .patched 2>/dev/null && $(call header_sums,$(PATCHED_HEADERS)))))
.PHONY: $(STAGED)
# Make must recheck a repaired header before deciding whether to rebuild its users.
$(PATCHED_HEADERS)/%.h: $(STAGED) ;
endif

# An SDK update can preserve file dates. The toolchain stamp includes the source tree.
$(STAGED): $(PATCHED_SUMS) $(COMPILE_RULES) $(PATCHES)/SHA256SUMS $(PATCHES)/series $(PATCH_LIST)
	@mkdir -p $(@D)
	@set -eu; cd "$(SOUNDBOX)"; \
	    sha256sum -c --quiet "$(abspath $(PATCHES))/SHA256SUMS"; \
	    inputs=$$(awk '/\.[ch]$$/ {print $$2}' "$(abspath $(PATCHES))/SHA256SUMS"); \
	    dst="$(abspath $(@D))"; tmp=$$(mktemp -d "$$dst/.stage.XXXXXX"); \
	    trap 'rm -rf "$$tmp"' EXIT; \
	    cp --parents -t "$$tmp" $$inputs; cd "$$tmp"; \
	    for p in $(abspath $(PATCH_LIST)); do patch -s -f -F0 -p1 -r - < "$$p"; done; \
	    for f in $$inputs; do \
	        cmp -s "$$f" "$$dst/$$f" || cp --parents -t "$$dst" "$$f"; \
	    done; \
	    $(call header_sums,$(PATCHED_HEADERS)) | cmp -s "$(abspath $(PATCHED_SUMS))" - || \
	        { echo "Unexpected patched headers in $(PATCHED_HEADERS)" >&2; exit 1; }; \
	    sha256sum $$inputs > "$$dst/.patched"

# Assertions in the stock drivers embed __FILE__ in the image. Compile from
# the staged SDK so the strings are relative to its root on every machine.
SB_DEFINES := -DCONFIG_CPU_BR23 $(OS_FLAGS)
SB_CC = $(abspath $(PI32_CLANG)) $(TARGET_FLAGS) -ffreestanding -Oz -std=gnu11 -g \
        $(PI32_HEADERS) -ffunction-sections -fdata-sections -Werror \
        $(SB_DEFINES) \
        -Xclang -fdebug-compilation-dir -Xclang si \
        -fdebug-prefix-map=$(SOUNDBOX)/=soundbox/ -fdebug-prefix-map=$(abspath $(PLATFORM))/=sdk/
SB_HEADERS := -I$(SB_CONFIG) $(SB_SYSTEM) -isystem $(SOUNDBOX)/apps/common/usb
SB_APP := -idirafter $(abspath $(PLATFORM))/include_lib
SB_ADC := -I$(PATCHED_HEADERS)/driver/cpu/br23
SB_DRIVERS := $(addprefix $(SB)/,cpu/br23/spi.o cpu/br23/port_wkup.o cpu/br23/adc_api.o \
              cpu/br23/charge.o apps/common/usb/usb_config.o apps/soundbox/version.o)
# These two drivers stop on a failed ASSERT. The system library resets instead.
SB_DRIVER_ASSERT := -Dconfig_asser=config_driver_asser
SB_FLAGS.cpu/br23/spi := $(SB_DRIVER_ASSERT)
SB_FLAGS.cpu/br23/charge := $(SB_DRIVER_ASSERT)
SB_FLAGS.cpu/br23/adc_api := $(SB_ADC)
SB_FLAGS.apps/common/usb/usb_config := -DCONFIG_RELEASE_ENABLE -idirafter $(abspath $(PLATFORM))
SB_FLAGS.apps/soundbox/version := -DCONFIG_RELEASE_ENABLE
SB_FLAGS.apps/debug := -flto -fno-common
SB_FLAGS.cpu/br23/setup := -Werror=date-time \
    -isystem $(SB_INC)/btctrler -isystem $(SOUNDBOX)/apps/config/include
SB_OBJECTS := $(SB_DRIVERS) $(SB)/apps/debug.o $(ARCH_SETUP)
sb_flags = $(SB_FLAGS.$(1)) $(SB_HEADERS) $(SB_APP)
$(SB)/apps/common/usb/usb_config.o: $(PLATFORM)/usb/config.h
$(SB_OBJECTS): $(SB)/%.o: $(STAGED)
	cd $(SB) && $(SB_CC) -fdebug-prefix-map=$(dir $*)=soundbox/$(dir $*) \
	    $(call sb_flags,$*) -c $*.c -o $*.o

# Driver and VFS bindings depend on Soundbox's private structures.
# The charger also needs the user timer API missing in Earphone.
PORT_SOURCES := $(addprefix $(PLATFORM)/,cpu/br23/driver_api.c cpu/br23/charge_event.c \
                cpu/br23/clock_boot.c usb/allocation.c storage/vm_write.c \
                storage/file.c storage/vfs.c storage/sd_mount.c storage/sd_path.c storage/sdfile.c)
# These files share private FreeRTOS types with queue.o. Newer AC63 headers
# expose task and list declarations that conflict with the Soundbox port.
SCHEDULER_SOURCES := $(addprefix $(PLATFORM)/kernel/,idle.c scheduler.c scheduler_state.c task.c)
PORT_SOURCES += $(SCHEDULER_SOURCES) $(addprefix $(PLATFORM)/kernel/,kernel.c mailbox.c message.c \
                mutex.c os_task.c semaphore.c timer.c)
PORT_OBJECTS := $(call sdk_objects,$(PORT_SOURCES))
PORT_FLAGS.$(PLATFORM)/cpu/br23/driver_api.c := $(SB_ADC)
PORT_FLAGS.$(PLATFORM)/usb/allocation.c := -DCONFIG_RELEASE_ENABLE
# MODULE_VERSION_EXPORT includes the build date in non-release logs.
PORT_FLAGS.$(PLATFORM)/storage/sd_mount.c := -DCONFIG_RELEASE_ENABLE -Werror=date-time
PORT_HEADERS := -include base/jieli.h -iquote $(abspath $(PLATFORM))/include_lib $(SB_HEADERS)
$(PORT_OBJECTS): $(OUT)/sdk/%.o: $(PLATFORM)/%.c $(STAGED)
	@mkdir -p $(@D)
	$(SB_CC) -Wall -Wextra -Wmissing-prototypes $(PORT_FLAGS.$<) $(SDK_FLAGS) \
	    $(PORT_HEADERS) -MD -MP -MT $@ -c ./$*.c -o $(abspath $@)

# Import only the BR23 drivers and kernel services used by SI.
SB_SYSTEM_OBJECTS := $(addprefix $(SB)/,list.o hwi.o init.o app_core.o memory.o pmalloc.o sbrk.o \
                            lbuf.o main.o task.o queue.o syscfg_api.o cfg_bin.o cfg_btif.o \
                            circular_buf.o ASCII_lib.o device_api.o)
SB_CPU_OBJECTS := $(addprefix $(SB)/,crc16.o wdt.o misc_hw.o p33.o efuse.o gpio.o lp_timer_hw.o power_hw.o \
                         rtc.o usb.o usb_phy.o)
SB_RADIO := $(addprefix $(SB)/,RF.o analog.o)
SB_MEMBERS := $(SB_SYSTEM_OBJECTS) $(SB_CPU_OBJECTS) $(SB_RADIO) $(SB)/authentication.o
$(SB_SYSTEM_OBJECTS): $(SB_LIB)/system.a
$(SB_CPU_OBJECTS): $(SB_LIB)/cpu.a
$(SB_RADIO): $(SB_LIB)/btctrler.a
# AC63 2.4 preserves the .c suffix on object names.
$(SB)/authentication.o: private SB_MEMBER = $(filter authentication.o authentication.c.o,\
    $(shell $(BIN)ar t $(filter %.a,$^)))
$(SB)/authentication.o: $(BR23_LIB)/btctrler.a
$(SB_MEMBERS): $(STAGED)
	$(BIN)ar p $(filter %.a,$^) "$(or $(SB_MEMBER),$(@F))" > $@
	@test -s $@
$(BR23_SELECTED): $(SB_MEMBERS)
	@mkdir -p $(@D)
	$(RM) $@
	$(BIN)ar rcsD $@ $^
