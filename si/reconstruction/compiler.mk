OPT := -Oz
CFLAGS := -target pi32v2 -mcpu=r3 -g -fdebug-prefix-map=$(abspath ..)=. \
          -std=c11 -ffreestanding -fno-common -fdata-sections -mllvm -pi32v2-enable-rep-memop \
          -Wall -Wextra -Werror -I. -isystem $(BIN)../include

# Clang resolves its builtin headers through the toolchain's physical path.
ifneq ($(realpath $(F5_TOOLS)),)
CFLAGS += -fdebug-prefix-map=$(realpath $(F5_TOOLS))/=./work/toolchain/
endif

# Keep short calls within complete, contiguous translation units. Other
# modules have one section per function for the layout comparison.
MODULES := bluetooth/aes128 bluetooth/classic_irq \
           bluetooth/hci_event bluetooth/hid_input bluetooth/host_start bluetooth/inquiry_event \
           bluetooth/le_alloc \
           bluetooth/le_close bluetooth/le_disconnect bluetooth/le_period bluetooth/le_release \
           bluetooth/le_watchdog bluetooth/le_window bluetooth/lmp_encryption_timer \
           bluetooth/lmp_challenge bluetooth/lmp_command bluetooth/lmp_encryption \
           bluetooth/lmp_pair_check bluetooth/lmp_pair_number \
           bluetooth/lmp_role_request bluetooth/lmp_scan bluetooth/lmp_slave_key \
           bluetooth/scan_retry bluetooth/scan_stop bluetooth/smp_block \
           bluetooth/sniff_offset bluetooth/sniff_wake \
           bluetooth/lmp_slots bluetooth/radio_sync bluetooth/rx_control bluetooth/tws_sbc \
           driver/adc_conversion driver/board_io driver/board_off driver/board_sleep driver/charger_detect \
           driver/clock_divider driver/flash driver/flash_read \
           driver/regulator driver/sfc driver/soft_off driver/standby driver/wake_source \
           feedback/request input/gamepad lighting/animation lighting/led_transfer lighting/render \
           link/wireless \
           profile/axis profile/mapping profile/report profile/source \
           storage/address storage/config storage/file_open storage/router \
           storage/vm_flash storage/vm_write \
           switch/calibration system/application system/diagnostic \
           system/scheduler_boot usb/bus usb/endpoint_config usb/features

# Most modules use -Oz. -Os inlines the transport dispatch paths,
# request and report builders, and the Flashplay position updates.
OPT_SIZE := bluetooth/classic_radio.o \
        bluetooth/discovery_irq.o bluetooth/host_acl.o bluetooth/le_acl.o \
        bluetooth/le_event.o bluetooth/le_watchdog.o bluetooth/lmp_authentication.o \
        bluetooth/lmp_cipher.o bluetooth/lmp_encryption.o bluetooth/lmp_forward.o \
        bluetooth/lmp_io.o bluetooth/lmp_legacy.o \
        bluetooth/lmp_pair_number.o bluetooth/lmp_pair_role.o bluetooth/lmp_role_request.o \
        bluetooth/lmp_tx.o bluetooth/radio_rx.o bluetooth/radio_test_rx.o \
        bluetooth/radio_tracking.o bluetooth/random_page.o bluetooth/role_rx.o \
        driver/board_off.o feedback/profile.o \
        feedback/request.o input/feedback.o input/hid_reports.o link/bluetooth.o \
        link/identity.o link/mode.o profile/follow.o profile/frame.o \
        profile/output.o profile/sequence.o switch/motion.o \
        switch/rumble_packet.o switch/subcommand.o system/apps.o system/heap.o \
        usb/report_select.o usb/standard.o

# Unroll fixed-size register transfers, record copies and the two motors.
OPT_SPEED := bluetooth/lmp_challenge.o driver/button_scan.o driver/buttons.o driver/ccm.o \
         driver/crypto.o driver/power_io.o driver/power_restore.o driver/rtc_gpio.o \
         feedback/rumble.o storage/profiles.o switch/rumble.o

$(addprefix $(OUT)/,$(OPT_SIZE)): OPT := -Os
$(addprefix $(OUT)/,$(OPT_SPEED)): OPT := -O2

# Clang normally defers static declarations until first use.
# Preserve source order for the H4 callbacks, HCI and ATT tables, the
# controller buffers and the sleep controls around the private tick count.
$(addprefix $(OUT)/bluetooth/,commands.o att.o transport.o controller.o) \
$(OUT)/system/tick.o: CFLAGS += -femit-all-decls

# The BR23 SDK allows ordinary helpers in kernel RAM, controller, timer and clock sections.
$(addprefix $(OUT)/system/,queue.o queue_irq.o scheduler.o interrupt.o mutex.o semaphore.o heap.o heap_release.o) \
$(addprefix $(OUT)/driver/,clock_switch.o clock_boot.o) \
$(OUT)/bluetooth/controller_port.o \
$(addprefix $(OUT)/,$(TIMERS)): CFLAGS += -mllvm -inline-normal-into-special-section=true
# RF_ble.o uses Jieli's allow-nullptr-deref attribute. The TX failure
# path writes the packet header in low RAM before asserting.
# ll_adv.o uses the same policy when releasing the advertising context.
$(addprefix $(OUT)/bluetooth/,le_tx.o le_submit.o le_connection.o): CFLAGS += -fallow-pointer-null
# bredr_dut.o polls the started byte in low RAM after TEST_OFF.
$(addprefix $(OUT)/bluetooth/,radio_test_rx.o radio_test_tx.o): CFLAGS += -fallow-pointer-null
# context_irq already saved every register. Apply the naked calling
# convention after C lowering so the backend emits only RTS at the handoff.
$(OUT)/system/stack.o: CFLAGS += -mllvm -force-attribute=stack_switch:naked
# Keep the loopback copy before the bank selector in the Classic IRQ.
$(OUT)/bluetooth/radio_test_rx.o: CFLAGS += -mllvm -likely-branch-weight=2
# Keep the LT_ADDR search test at the head of the page retry loop.
$(OUT)/bluetooth/discovery_irq.o: CFLAGS += -mllvm -rotation-max-header-size=0
# Preserve the small receive bank loops around the role transition.
$(OUT)/bluetooth/role_rx.o: CFLAGS += -mllvm -rotation-max-header-size=2
# Give the clocked search path a small branch weight advantage.
$(OUT)/bluetooth/random_page.o: CFLAGS += -mllvm -likely-branch-weight=5 -mllvm -unlikely-branch-weight=4
# Inline the LMP state handlers at link time, after simplifying each loop.
$(addprefix $(OUT)/bluetooth/,lmp_master.o lmp_slave.o): CFLAGS += -flto -mllvm -inline-threshold=-10000
# Keep a shared return for wireless presets. A moderate branch weight keeps
# the history expansion out of line without moving the low-band read.
$(OUT)/switch/rumble.o: CFLAGS += -mllvm -disable-tail-duplicate -mllvm -likely-branch-weight=6
# Keep the USB and SPI reply tails within short-jump range. The same
# bias makes both invalid chord keys join at the common loop advance.
$(OUT)/switch/subcommand.o $(OUT)/profile/controls.o: CFLAGS += -mllvm -likely-branch-weight=6 -mllvm -unlikely-branch-weight=5
# Check the initial RX bank before advancing the snapshot. Keep one
# sync test for both paths past the optional TX refill.
$(OUT)/bluetooth/radio_rx.o: CFLAGS += -mllvm -rotation-max-header-size=0 -mllvm -jump-threading-threshold=0
# Keep the LE channel checks in SMP then signaling order.
$(OUT)/bluetooth/host_acl.o: CFLAGS += -mllvm -likely-branch-weight=1
$(OUT)/bluetooth/le_acl.o: CFLAGS += -mllvm -rotation-max-header-size=0
# Keep the verification wait ahead of the descriptor and fragment callbacks.
$(OUT)/bluetooth/serial.o: CFLAGS += -mllvm -likely-branch-weight=20 -mllvm -unlikely-branch-weight=3
# Check the profile write family before the sparse configuration commands.
$(OUT)/profile/command.o: CFLAGS += -mllvm -likely-branch-weight=2
# Keep control acknowledgements close to the HID handlers.
$(OUT)/bluetooth/classic_acl.o: CFLAGS += -mllvm -likely-branch-weight=3
# Keep the HID profile on the main ATT request path. The same bias
# places the extended feature reply before the fixed channel list.
$(addprefix $(OUT)/bluetooth/,le_acl.o attributes.o gatt.o signaling.o): CFLAGS += \
    -mllvm -likely-branch-weight=4 -mllvm -unlikely-branch-weight=3
# Preserve the host inbox and four saved reply pointers in the BR23 task frame.
$(OUT)/bluetooth/host.o: CFLAGS += -mllvm -likely-branch-weight=51 -mllvm -unlikely-branch-weight=7
# Preserve the mailbox case order and test the two HID copy loops before entry.
$(OUT)/link/bluetooth.o: CFLAGS += -mllvm -likely-branch-weight=4 -mllvm -static-likely-prob=82 \
    -mllvm -pi32v2-sched-type=0 -mllvm -rotation-max-header-size=0
# Small biases in the sampling path keep the four report modes in order.
$(OUT)/input/feedback.o $(OUT)/input/service.o: CFLAGS += \
    -mllvm -likely-branch-weight=51 -mllvm -unlikely-branch-weight=50
# Keep the selected motion path ahead of the raw stick fallback.
$(OUT)/profile/motion.o: CFLAGS += -mllvm -likely-branch-weight=3
# Test the track index before flushing previously active touch contacts.
$(OUT)/profile/output.o: CFLAGS += -mllvm -rotation-max-header-size=0
# The button maps and feedback bindings test the index before the loop.
$(OUT)/input/hid_reports.o $(OUT)/profile/frame.o: CFLAGS += -mllvm -rotation-max-header-size=0
# Keep the NFC branch separate from the common status response.
$(OUT)/switch/request.o: CFLAGS += -mllvm -likely-branch-weight=7 -mllvm -unlikely-branch-weight=2
$(LTO): CFLAGS += -flto
$(OUT)/input/motion.o $(OUT)/driver/board_io.o $(OUT)/system/tick.o: CFLAGS += -mllvm -enable-ipra
$(filter-out $(addprefix $(OUT)/,$(addsuffix .o,$(MODULES))),$(OBJECTS)): CFLAGS += -ffunction-sections
