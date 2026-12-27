SHELL := sh
.DELETE_ON_ERROR:
F5_TOOLS ?= ../work/toolchain
PI32_CLANG ?= $(abspath $(F5_TOOLS)/jieli-linux-toolchains-20260730.1/pi32v2/bin/clang)
export PI32_CLANG
WORK := ../work/si
PYTHON ?= $(WORK)/venv/bin/python
REF ?= $(WORK)/app.bin

.PHONY: venv reference audit
venv:
	python3 -m venv $(WORK)/venv
	$(PYTHON) -m pip install -r tools/requirements.txt

reference:
	PYTHON="$(abspath $(PYTHON))" sh tools/reference.sh $(if $(UFW),"$(UFW)")

audit:
	$(PYTHON) research/audit.py "$(REF)"

.DEFAULT_GOAL := all
BIN := $(dir $(PI32_CLANG))
ifneq ($(filter image check-image compare-image practical,$(MAKECMDGOALS)),)
SDK ?= 1
endif
include sdk/Makefile.inc
OUT ?= out
# The BR23 timer services share one section. Keep dispatch before the
# task loop and the public API entries that branch back to both queues.
TIMERS := system/timer_list.o system/timer.o system/timer_dispatch.o system/user_timer.o \
          system/task_timer.o system/timer_cancel.o system/timer_api.o
# SPI0 helpers and the NOR command path must remain in RAM after SFC
# hands the flash pins to SPI0. Keep their short branches in one section.
NOR := driver/nor_transfer.o driver/nor_bus.o driver/nor_spi.o driver/flash_window.o \
       driver/nor_program.o driver/nor.o
# The short branches in the common Classic section span all seven objects.
# Define its packet helpers after the buffer API and before radio callers.
LMP_COMMON := driver/random.o bluetooth/classic_event.o bluetooth/lmp_packet.o \
              bluetooth/lmp_tx.o bluetooth/lmp_free.o bluetooth/lmp_alloc.o bluetooth/lmp_io.o
# BR23 cpu.a retains its RAM SPI API even when a client inlines a call.
NOR_API := flash_address flash_cache_drop flash_offset nor_busy nor_cache_prime nor_delay \
           nor_dma nor_enter nor_erase nor_exit_continuous nor_invalidate nor_leave \
           nor_program nor_read nor_read_data nor_read_id nor_read_lane nor_receive_byte \
           nor_receive_lanes nor_resume nor_resume_continuous nor_select nor_select_delay \
           nor_send_address nor_send_byte nor_send_lane nor_send_lanes nor_sleep \
           nor_suspend nor_wait nor_wait_ready nor_wake nor_write_enable
# The RAM scheduler, queue and posting services share short calls.
# Keep their objects together ahead of the application and USB clients.
# The P33 sleep and wake paths share short calls across the I/O and
# regulator transitions. Link the participating modules in execution order.
# Keep the Classic slot, search and sniff operations together ahead of
# their startup and idle callers so the native clock uses a local branch.
# LE startup, link commands, advertising and host transfer share short
# branches. The reset entry at the end jumps back to LE startup.
LTO := $(addprefix $(OUT)/,driver/p33.o base/list.o system/list.o system/scheduler.o system/mailbox.o \
                   system/queue_irq.o system/post.o usb/mass_sync.o system/application_wait.o \
                   system/delay.o system/queue.o system/interrupt.o system/event_queue.o system/mutex.o \
                   system/queue_init.o system/task.o usb/controller.o \
                   system/task_config.o system/event_registry.o usb/events.o \
                   usb/mass_service.o system/semaphore.o system/device.o \
                   storage/update_events.o system/task_stop.o system/event.o \
                   system/task_exit.o system/message.o system/heap.o system/heap_release.o $(NOR) \
                   usb/receive.o usb/device.o system/fault.o usb/interface.o \
                   driver/crypto.o driver/ccm.o \
                   driver/spi_route.o driver/gpio.o driver/spi.o driver/pll.o \
                   driver/clock_switch.o driver/clock_boot.o \
                   driver/buttons.o driver/button_scan.o \
                   system/malloc.o switch/rumble_packet.o switch/motion.o switch/extended.o switch/mcu.o \
                   switch/handshake.o switch/acknowledge.o switch/rumble_receive.o \
                   switch/subcommand.o switch/payload.o feedback/profile.o feedback/level.o \
                   feedback/rumble.o input/stick.o profile/index.o \
                   profile/start.o input/service.o input/feedback.o input/hid_reports.o switch/request.o \
                   profile/frame.o profile/controls.o profile/motion.o profile/tick.o \
                   profile/output.o profile/sequence.o profile/track.o profile/action.o \
                   link/bus_idle.o driver/spi_dma.o driver/trigger.o link/board.o \
                   link/frame.o link/exchange.o link/bus_select.o link/command.o link/display.o \
                   link/identity.o link/mode.o \
                   $(TIMERS) \
                   system/boot.o driver/charger_start.o driver/sleep_clock.o driver/sleep_timer.o \
                   driver/power_io.o driver/regulator_sleep.o driver/power_restore.o driver/wake_timer.o \
                   driver/power_wake.o driver/client_sleep.o bluetooth/le_event_irq.o bluetooth/packet_pool.o \
                   bluetooth/le_slot_release.o bluetooth/le_queue.o bluetooth/controller_port.o bluetooth/le_radio.o \
                   bluetooth/le_deadline.o bluetooth/le_sleep.o \
                   bluetooth/radio_offset.o bluetooth/le_slot.o \
                   bluetooth/le_timing.o bluetooth/le_rx.o bluetooth/le_tx.o bluetooth/le_submit.o \
                   bluetooth/le_service.o bluetooth/bytes.o bluetooth/le_peripheral.o bluetooth/le_config.o \
                   bluetooth/le_adv_radio.o bluetooth/le_adv_schedule.o \
                   bluetooth/le_link_command.o bluetooth/le_adv_command.o bluetooth/le_host.o bluetooth/le_command.o \
                   bluetooth/le_meta.o bluetooth/le_event.o bluetooth/le_procedure.o \
                   bluetooth/le_connection.o bluetooth/le_pdu.o bluetooth/le_receive.o bluetooth/le_link.o \
                   bluetooth/slots.o bluetooth/afh.o bluetooth/search.o bluetooth/sniff_config.o bluetooth/sniff_window.o \
                   system/app_task.o system/startup.o driver/gpio_start.o driver/power_setup.o \
                   driver/board_power.o driver/adc_start.o system/kernel.o driver/mmu.o driver/debug.o driver/crc.o \
                   storage/user_config.o storage/vfs.o storage/sd_path.o storage/sdfile.o \
                   storage/update_flash.o storage/update_session.o storage/update_directory.o \
                   storage/update.o storage/vm.o storage/vm_access.o \
                   system/idle.o system/task_state.o system/stack_frame.o system/buffer.o \
                   $(LMP_COMMON) \
                   usb/endpoint.o usb/control.o \
                   usb/memory.o usb/config.o usb/power.o usb/port.o usb/mode.o \
                   usb/mass_setup.o usb/mass_worker.o usb/standard.o usb/request.o usb/descriptor.o \
                   usb/report_select.o usb/setup.o \
                   bluetooth/acl_transmit.o bluetooth/radio_frame.o \
                   bluetooth/voice.o bluetooth/voice_port.o bluetooth/voice_schedule.o \
                   bluetooth/host_acl.o bluetooth/classic_acl.o bluetooth/signaling.o \
                   bluetooth/le_acl.o bluetooth/gatt.o bluetooth/attributes.o bluetooth/smp.o \
                   bluetooth/serial.o profile/command.o \
                   bluetooth/voice_packet.o bluetooth/sdp.o bluetooth/services.o bluetooth/baseband.o \
                   bluetooth/access_code.o bluetooth/audio_queue.o \
                   bluetooth/radio_test.o bluetooth/radio_fcc.o \
                   bluetooth/activity.o bluetooth/radio_idle.o bluetooth/radio_analog.o driver/delay.o \
                   bluetooth/radio_start.o bluetooth/radio_scan.o bluetooth/radio_tx_iq.o \
                   bluetooth/radio_rx_iq.o bluetooth/radio_tx_dc.o bluetooth/radio_dc.o \
                   bluetooth/agc.o \
                   bluetooth/radio_rx_dispatch.o bluetooth/radio_rx.o bluetooth/radio_tracking.o \
                   bluetooth/radio_tx.o bluetooth/handoff.o bluetooth/radio_link.o \
                   bluetooth/classic_clock.o bluetooth/radio_switch.o bluetooth/inquiry.o \
                   bluetooth/tws_link.o bluetooth/tws_media.o bluetooth/tws_keys.o bluetooth/tws_data.o \
                   bluetooth/tws_transmit.o bluetooth/tws_transfer.o bluetooth/tws_complete.o \
                   bluetooth/discovery.o bluetooth/discovery_rx.o bluetooth/search_activity.o \
                   bluetooth/classic_rx.o bluetooth/discovery_irq.o bluetooth/random_page.o \
                   bluetooth/inquiry_rx.o bluetooth/radio_test_rx.o bluetooth/radio_test_tx.o \
                   bluetooth/role_rx.o bluetooth/bulk.o bluetooth/sniff_cycle.o \
                   bluetooth/sniff_start.o bluetooth/sniff_schedule.o bluetooth/sniff_request.o \
                   bluetooth/lmp_switch.o bluetooth/lmp_role_result.o \
                   bluetooth/acl_receive.o \
                   bluetooth/lmp_handle.o bluetooth/lmp_name.o bluetooth/lmp_event.o \
                   bluetooth/controller_mail.o \
                   bluetooth/controller.o bluetooth/controller_task.o bluetooth/worker.o bluetooth/hci.o \
                   bluetooth/classic_information.o bluetooth/classic_device.o \
                   bluetooth/lmp_forward.o bluetooth/link_control.o \
                   bluetooth/link_policy.o \
                   input/battery.o lighting/indicator.o link/reconnect.o link/user.o \
                   usb/status.o usb/transfer.o usb/scsi.o usb/irq.o)
# The Classic decoder shares the packet readers and synchronous request handlers.
LTO += $(OUT)/bluetooth/lmp_receive.o $(OUT)/bluetooth/lmp_voice.o
# Keep the SDK entry points in the adapter order before their first
# cross-module use by the Classic link manager.
LTO += $(ADAPTERS) $(OUT)/bluetooth/lmp_combination.o $(OUT)/bluetooth/lmp_pin.o
USB_CONTROL_API := usb_control_status usb_control_write usb_ack_status usb_ack_data \
                   usb_stall usb_send_status usb_control_tx
# Keep public APIs and the SDFILE registry available to the emulator.
LINK = $(BIN)lto-wrapper -L$(OUT) -u ccm_transfer -u aes_encrypt_block \
       -u radio_voice_disable -u radio_voice_slots -u radio_voice_yield \
       -u classic_baseband_command -u classic_link_policy -u classic_link_control \
       -u packet_alloc -u le_dma_alloc -u le_rx_alloc -u le_tx_alloc -u le_set_filter -u le_adv_timeout \
       -u le_set_adv_channels -u le_register_power \
       -u le_adv_packet -u le_adv_start -u le_local_address -u le_adv_local -u le_adv_schedule \
       -u le_send_acl -u le_adv_enable -u le_adv_disable -u le_adv_parameters \
       -u le_suggested_tx_octets -u le_suggested_tx_time -u le_read_channels \
       -u le_accept_add -u le_accept_remove -u le_write_default_length \
       -u le_adv_data -u le_scan_response -u le_message -u le_hold_connection -u max_length_fields \
       -u le_timer_start -u le_timer_bind -u random_bytes \
       -u random_fill_words -u lmp_format_packet -u transmit_alloc -u transmit_release \
       -u controller_voice_request -u radio_tx_empty -u lmp_report_key_sizes -u radio_clock_offset \
       -u radio_acl_enable -u radio_frame_edr -u radio_frame_calibrate \
       -u lmp_calibrating -u lmp_update_flags -u autotest_fields -u calibration_fields \
       -u sco_lengths -u remote_page_fields -u name_complete_fields -u name_fragment_fields \
       -u controller_process -u hci_controller -u classic_reset -u hci_read_buffers -u hci_read_status \
       -u controller_launch -u controller_wait_ready -u controller_route_acl -u lmp_send_acl \
       -u worker_name_id -u workers_run -u workers_dispatch \
       -u radio_voice_space -u radio_bit_offset -u classic_request_sleep -u classic_cancel_supervision \
       -u radio_rx_pointer -u radio_sniff_init -u receive_limit -u receive_capacity \
       -u radio_allocate_address -u radio_stop_random_page -u radio_prepare_rx \
       -u discovery_cancel_alarm -u radio_test_configure -u test_pattern \
       -u early_init -u gpio_ports -u timer_user_start \
       -u spi_enable -u spi_disable -u exchange_report \
       -u gamepad_service -u feedback_ticks -u feedback_left -u feedback_right \
       -u switch_end_write -u switch_send_extended -u switch_mcu_response \
       -u hid_send_address -u hid_process -u track_load_step \
       -u buttons_trigger -u frame_checksum -u frame_stage -u frame_send -u frame_init -u board_update_pairing \
       -u sdp_services -u device_name_compare -u devices_start -u device_write \
       -u sdfile_ops -u sd_path_component -u timer_clock_start -u timer_user_cancel -u timer_set_argument \
       -u buffer_size -u buffer_shrink \
       -u le_anchor_stop -u le_enable_interrupts -u le_suspend \
       -u le_rx_frame -u le_rx_refill -u le_tx_service -u le_tx_wake \
       -u power_cancel_sleep -u le_arbitrate -u le_hold -u le_latency_disable \
       -u le_start -u le_set_public_address -u le_queue_procedure -u le_start_response_timer \
       -u le_send_control -u le_update_compensation -u sleep_accuracy_ppm \
       -u le_features_complete -u le_encryption_change -u le_refresh_complete \
       -u le_finish_procedure -u le_find -u le_control_pdu -u le_push_acl \
       -u le_accepted -u le_filter_request -u le_initial_tx_octets -u le_initial_tx_time \
       -u le_cancel_power -u le_radio_free -u key_request_fields -u synchronous_fields \
       -u lmp_query_name -u lmp_event -u timer_add \
       -u le_slot_alloc -u le_radio_alloc -u le_attach -u le_standby \
       -u radio_tx_power -u radio_tx_settings -u tws_esco_countdown -u tws_media_channel -u tws_keys_channel \
       -u kernel_start -u mailbox_init -u scheduler_start -u timeout_start \
       -u list_remove -u list_append -u queue_send -u application_wait \
       -u mass_send -u mass_task -u usb_read_packet -u usb_take_rx \
       -u append_listener -u events -u task_spawn -u clock_set \
       -u mass_start -u mass_stop -u gpio_input -u gpio_digital \
       -u usb_rx_status $(addprefix -u ,$(USB_CONTROL_API) $(NOR_API)) \
       --plugin-opt=mcpu=r3 --plugin-opt=-function-sections \
       --plugin-opt=-data-sections --plugin-opt=-enable-ipra --plugin-opt=-pi32v2-enable-rep-memop \
       --plugin-opt=obj-path=$@.lto.o $(SDK_LINK)
# Cross-bank calls wrap at the 25-bit PC boundary. Verify their decoded
# destinations against the retained relocation records after each link.
LINK += --dont-complain-call-overflow --emit-relocs
OPT := -Oz
CFLAGS := -target pi32v2 -mcpu=r3 -g -fdebug-prefix-map=$(abspath ..)=. \
          -std=c11 -ffreestanding -fno-common -fdata-sections -mllvm -pi32v2-enable-rep-memop \
          -Wall -Wextra -Werror -I. -isystem $(BIN)../include
DIRS := base bluetooth driver feedback input lighting link profile reconstruction storage switch system usb
SOURCES := $(sort $(wildcard $(addsuffix /*.c,$(DIRS))))
HEADERS := $(sort $(wildcard $(addsuffix /*.h,$(DIRS))))
OBJECTS := $(patsubst %.c,$(OUT)/%.o,$(SOURCES)) $(OUT)/system/switch.o
OBJECTS := $(LTO) $(filter-out $(LTO),$(OBJECTS))
# Keep short calls within complete, contiguous translation units. Other
# modules still have independently placed functions in the partial link.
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
           bluetooth/lmp_slots bluetooth/radio_sync bluetooth/rx_control bluetooth/tws_call bluetooth/tws_sbc \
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
# Share the report builders and sequence updates with the input loop.
$(addprefix $(OUT)/,input/feedback.o input/hid_reports.o profile/frame.o \
                    profile/output.o profile/sequence.o): OPT := -Os
# Inline the position and tick updates for each Flashplay movement mode.
$(OUT)/profile/follow.o $(OUT)/profile/tick.o: OPT := -Os
# Inline the heap split path and the two charger event producers.
$(OUT)/system/heap.o $(OUT)/system/apps.o: OPT := -Os
# Specialize the two event queues for radio and worker callbacks.
$(OUT)/bluetooth/le_watchdog.o: OPT := -Os
# Specialize the peer result decoder at each HCI event.
$(OUT)/bluetooth/le_event.o: OPT := -Os
# Specialize the two motor profiles and their request paths.
$(OUT)/feedback/profile.o $(OUT)/feedback/request.o: OPT := -Os
# Specialize the two motor advances and unroll their timeout checks in the input loop.
$(OUT)/feedback/rumble.o: OPT := -O2
# Specialize the Switch sample, reply templates and dual motor fields.
$(OUT)/switch/motion.o $(OUT)/switch/subcommand.o $(OUT)/switch/rumble_packet.o: OPT := -Os
# Specialize the HID interface descriptor selectors.
$(OUT)/usb/report_select.o: OPT := -Os
# Inline the standard endpoint state checks into the setup filter.
$(OUT)/usb/standard.o: OPT := -Os
# Expand the constant switch and USB pad settings in the power-off hook.
$(OUT)/driver/board_off.o: OPT := -Os
# The Classic receive IRQ specializes both DMA banks, discovery states and
# the two directions of a link power request. Inquiry history and the DUT
# transmit queue use the default -Oz for their bounded loops.
$(addprefix $(OUT)/bluetooth/,discovery_irq.o random_page.o \
           radio_rx.o radio_tracking.o radio_test_rx.o role_rx.o): OPT := -Os
# Inline both voice port setup sequences during Classic startup.
$(OUT)/bluetooth/classic_radio.o: OPT := -Os
# Share the inbound ACL frame across Classic, ATT and Flashplay.
# The serial fragment loop uses the default -Oz for bytewise accumulation.
$(addprefix $(OUT)/bluetooth/,host_acl.o classic_acl.o signaling.o le_acl.o gatt.o \
           attributes.o smp.o) $(OUT)/profile/command.o: OPT := -Os
# Decode little-endian fields at the LMP packet access sites.
$(OUT)/bluetooth/lmp_io.o: OPT := -Os
# Inline the common switch request with either the native or piconet clock.
$(OUT)/bluetooth/lmp_role_request.o: OPT := -Os
# Share the epilogue between the two completion and packet dispatch paths.
$(addprefix $(OUT)/bluetooth/,lmp_authentication.o lmp_cipher.o lmp_encryption.o): OPT := -Os
# Inline the Classic link manager calls to the controller SDK.
$(addprefix $(OUT)/bluetooth/,lmp_master.o lmp_slave.o lmp_legacy.o): OPT := -Os
$(OUT)/bluetooth/lmp_pair_number.o $(OUT)/bluetooth/lmp_pair_role.o: OPT := -Os
# Inline allocation and connection checks at both Classic request entry points.
$(OUT)/bluetooth/lmp_tx.o $(OUT)/bluetooth/lmp_forward.o: OPT := -Os
# Specialize model access and wireless actions before linking the dispatcher.
$(OUT)/link/identity.o $(OUT)/link/mode.o: OPT := -Os
# Unroll the fixed register sequences in the board I/O drivers and input report.
$(OUT)/driver/buttons.o $(OUT)/driver/power_io.o $(OUT)/driver/power_restore.o $(OUT)/driver/rtc_gpio.o \
$(OUT)/driver/button_scan.o: OPT := -O2
# The fixed-width BR23 peripheral ports transfer four words per block.
$(OUT)/driver/crypto.o $(OUT)/driver/ccm.o: OPT := -O2
# Inline the fixed-size LMP message preparation and link status updates.
$(OUT)/bluetooth/lmp_challenge.o: OPT := -O2
# Inline Classic peer selection and record copies.
$(OUT)/storage/profiles.o: OPT := -O2
# Keep the three saved-action switches and the six-byte page address copy in the task.
$(OUT)/link/bluetooth.o: OPT := -Os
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
$(LTO): CFLAGS += -flto
$(OUT)/input/motion.o $(OUT)/driver/board_io.o $(OUT)/system/tick.o: CFLAGS += -mllvm -enable-ipra
$(filter-out $(addprefix $(OUT)/,$(addsuffix .o,$(MODULES))),$(OBJECTS)): CFLAGS += -ffunction-sections
# Load the R3 archive members before assigning the mask ROM aliases.
RUNTIME := $(addprefix $(BIN)../lib/r3/,libc.a libcompiler-rt.a)
LIBCALLS := abs memcmp memcpy memset strchr strcmp strcpy strlen __adddf3 __fixdfsi \
            __fixunsdfsi __floatsidf __floatunsidf __muldf3 __subdf3
LDLIBS := $(foreach name,$(LIBCALLS),-u $(name)) $(RUNTIME)
LINK_SCRIPTS := $(addprefix reconstruction/,rom.ld ram.ld ramcode.ld spi.ld file_systems.ld stores.ld timers.ld \
                                        devices.ld init.ld tws_channels.ld) $(OUT)/catalog.ld
ELF := $(OUT)/component.elf
.PHONY: all
all: $(ELF)

# Expose the individual sampling stages in the component test image.
$(ELF): LINK += -u rumble_tick -u flashplay_frame -u mapping_controls -u mapping_motion \
                -u mapping_tick -u flashplay_output -u switch_requests -u switch_update -u xbox_update
$(ELF): $(OBJECTS) $(SDK_INPUTS) $(RUNTIME) reconstruction/component.ld reconstruction/data.ld reconstruction/imports.ld $(LINK_SCRIPTS) tools/relocations.py
	$(LINK) $(LDLIBS) -T reconstruction/component.ld \
	    -Map $(OUT)/component.map -o $@ $(OBJECTS) $(SDK_INPUTS)
	$(PYTHON) tools/relocations.py $@

$(OUT)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(PI32_CLANG) $(CFLAGS) $(OPT) -MMD -MP -c $< -o $@

$(OUT)/%.o: %.S Makefile
	@mkdir -p $(@D)
	$(PI32_CLANG) -target pi32v2 -mcpu=r3 -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)

export PI32V2_EMU_BUILD := $(abspath $(WORK)/emu-build)
EMU := $(WORK)/test-cpu/pi32v2_emu/emu.c
TESTS := check check-main diff diff-axis diff-rumble $(if $(filter 1,$(SDK)),check-image compare-image practical)
$(TESTS): export PYTHONPATH := $(abspath $(WORK)/test-cpu)$(if $(PYTHONPATH),:$(PYTHONPATH))
$(TESTS): | $(EMU)
$(EMU): tools/emulator.py tools/requirements.txt
	PYTHONPATH= $(PYTHON) tools/emulator.py $@

CLANG_FORMAT ?= ../work/venv/bin/clang-format

.PHONY: diff format format-check
format:
	$(CLANG_FORMAT) -i $(SOURCES) $(HEADERS) sdk/*.c sdk/*.h

format-check:
	$(CLANG_FORMAT) --dry-run -Werror $(SOURCES) $(HEADERS) sdk/*.c sdk/*.h

DIFF_FLAGS := $(SDK_MODE) $(if $(DIFF_JOBS),-j $(DIFF_JOBS))
diff: $(OUT)/layout.elf $(ELF)
	$(PYTHON) tests/diff.py $< "$(REF)" --component $(ELF) $(DIFF_FLAGS)

.PHONY: check check-main
check: $(ELF) $(OUT)/layout.elf
	SI_ELF=$(ELF) $(PYTHON) -m unittest discover -s tests
	SI_ELF=$(OUT)/layout.elf $(PYTHON) -m unittest discover -s tests

.PHONY: main-elf
main-elf:
	$(MAKE) -C ../main OUT=../out/main all ../out/main/layout.txt

check-main: $(ELF) $(OUT)/layout.elf $(if $(filter 1,$(SDK)),$(OUT)/application.elf) | main-elf
	set -e; for elf in $^; do \
	    $(PYTHON) tests/interop.py ../out/main/main.elf "$$elf"; \
	done

LAYOUT_OBJECTS := $(OBJECTS) $(OUT)/system/reset.o
.PHONY: layout match
layout: $(OUT)/layout.elf

$(OUT)/catalog.ld: reconstruction/catalog.ld.in
	@mkdir -p $(@D)
	sed 's|@OUT@|$(OUT)|g' $< > $@

$(OUT)/probe.ld: $(LAYOUT_OBJECTS) tools/layout.py reconstruction/layout.map reconstruction/sdk.map
	$(PYTHON) tools/layout.py plan $(SDK_MODE) $(OUT)/probe.ld $(filter-out $(LTO),$(LAYOUT_OBJECTS))

$(OUT)/layout.ld: $(OUT)/probe.elf tools/place.py
	$(PYTHON) tools/layout.py place $(SDK_MODE) $< $@

$(OUT)/probe.elf $(OUT)/layout.elf: $(OUT)/%.elf: $(OUT)/%.ld reconstruction/imports.ld reconstruction/reset.ld \
                                  $(LINK_SCRIPTS) tools/relocations.py $(LAYOUT_OBJECTS) $(SDK_INPUTS) $(RUNTIME)
	$(LINK) $(LDLIBS) -T $< -Map $(@:.elf=.map) -o $@ $(LAYOUT_OBJECTS) $(SDK_INPUTS)
	$(PYTHON) tools/relocations.py $@

match: $(OUT)/layout.elf
	$(PYTHON) tools/layout.py check $(SDK_MODE) $< "$(REF)" $(OUT)/matches.json $(if $(V),-v)

.PHONY: diff-axis
diff-axis: $(OUT)/layout.elf
	$(PYTHON) tests/diff_axis.py $< "$(REF)"

.PHONY: diff-rumble
diff-rumble: $(OUT)/layout.elf
	$(PYTHON) tests/diff_rumble.py $< "$(REF)"

.PHONY: regions
regions: match diff
	PYTHONPATH=tests $(PYTHON) research/regions.py "$(REF)" $(OUT)

ifeq ($(SDK),1)
.PHONY: image check-image compare-image
IMAGE ?= layout
image: $(OUT)/$(IMAGE).bin

$(OUT)/application.elf: $(LAYOUT_OBJECTS) $(SDK_INPUTS) $(RUNTIME) $(LINK_SCRIPTS) tools/relocations.py \
                         reconstruction/application.ld reconstruction/reset.ld reconstruction/data.ld
	$(LINK) $(LDLIBS) -T reconstruction/application.ld \
	    -Map $(OUT)/application.map -o $@ $(LAYOUT_OBJECTS) $(SDK_INPUTS)
	$(PYTHON) tools/relocations.py $@

$(OUT)/%.bin: $(OUT)/%.elf tools/image.py
	$(PYTHON) tools/image.py $< $@

# Run every comparison with a public entry point on the same ELF.
.PHONY: practical
practical: $(OUT)/application.bin | main-elf
	$(RM) $(OUT)/application-execution.json
	SI_ELF=$(OUT)/application.elf $(PYTHON) -m unittest discover -s tests
	$(PYTHON) tests/interop.py ../out/main/main.elf $(OUT)/application.elf
	$(PYTHON) tests/image_boot.py $(OUT)/application.elf $< "$(REF)"
	$(PYTHON) tests/spi_sampling.py $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/xinput_sampling.py $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/xinput_configuration.py $(OUT)/application.elf "$(REF)"
	$(PYTHON) tests/diff_axis.py $(OUT)/application.elf "$(REF)"
	SI_RAM_ORDER=1 $(PYTHON) tests/diff.py $(OUT)/application.elf "$(REF)" --standalone $(DIFF_FLAGS)

check-image: $(OUT)/$(IMAGE).bin
	$(PYTHON) tests/image_boot.py $(OUT)/$(IMAGE).elf $<

compare-image: $(OUT)/$(IMAGE).bin
	$(PYTHON) tests/image_boot.py $(OUT)/$(IMAGE).elf $< "$(REF)"
ifeq ($(IMAGE),application)
	$(PYTHON) tests/diff_hci.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(PYTHON) tests/diff_classic_start.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(PYTHON) tests/diff_le_schedule.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(PYTHON) tests/diff_le.py $(OUT)/$(IMAGE).elf "$(REF)"
	$(PYTHON) tests/diff_le_worker.py $(OUT)/$(IMAGE).elf "$(REF)"
endif
endif
