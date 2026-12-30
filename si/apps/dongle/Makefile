# Select the BR23 board and the modules of the SI application.
APP_DIRS := board/br23 bt feedback input log_config lighting link power profile settings state switch usb

# Only the command table imports the vendor event codes. Earphone omits this header.
ifneq ($(wildcard $(JIELI_HEADERS)/btstack/bluetooth.h),)
$(OUT)/$(APP)/hci_cmds.o: private PUBLIC_INCLUDES = \
    $(call jieli_headers,$(JIELI_HEADERS)) -idirafter $(abspath $(PLATFORM))/include_lib
endif
