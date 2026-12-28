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

# Keep each group of short calls in order. The linker uses the order of
# the bitcode inputs when joining functions in the same code section.
# RAM scheduler, mailbox and event services.
LTO := driver/p33.o driver/clock_name.o base/list.o system/list.o system/scheduler.o system/mailbox.o \
       system/queue_irq.o system/post.o usb/mass_sync.o system/application_wait.o \
       system/delay.o system/queue.o system/interrupt.o system/event_queue.o system/mutex.o \
       system/queue_init.o system/task.o usb/controller.o system/task_config.o \
       system/event_registry.o usb/events.o usb/mass_service.o system/semaphore.o \
       system/device.o storage/update_events.o system/task_stop.o system/event.o \
       system/task_exit.o system/message.o system/heap.o system/heap_release.o $(NOR)

# USB controller and BR23 peripheral drivers.
LTO += usb/receive.o usb/device.o system/fault.o usb/interface.o driver/crypto.o driver/ccm.o \
       driver/spi_route.o driver/gpio.o driver/spi.o driver/pll.o driver/clock_switch.o \
       driver/clock_boot.o driver/buttons.o driver/button_scan.o

# Switch commands and the gamepad update loop.
LTO += system/malloc.o switch/rumble_packet.o switch/motion.o switch/extended.o switch/mcu.o \
       switch/handshake.o switch/acknowledge.o switch/rumble_receive.o switch/subcommand.o \
       switch/payload.o feedback/profile.o feedback/level.o feedback/rumble.o input/stick.o \
       profile/index.o profile/start.o input/service.o input/feedback.o input/hid_reports.o \
       switch/request.o profile/frame.o profile/controls.o profile/motion.o profile/tick.o \
       profile/output.o profile/sequence.o profile/track.o profile/action.o

# Main SPI callbacks and frame dispatch.
LTO += link/bus_idle.o driver/spi_dma.o driver/trigger.o link/board.o link/frame.o \
       link/exchange.o link/bus_select.o link/command.o link/display.o link/identity.o \
       link/mode.o

# Timers, P33 sleep and wake transitions.
LTO += $(TIMERS) system/boot.o driver/charger_start.o driver/sleep_clock.o driver/sleep_timer.o \
       driver/power_io.o driver/regulator_sleep.o driver/power_restore.o driver/wake_timer.o \
       driver/power_wake.o driver/client_sleep.o

# LE radio, controller commands and the shared slot clock.
LTO += bluetooth/le_event_irq.o bluetooth/packet_pool.o bluetooth/le_slot_release.o \
       bluetooth/le_queue.o bluetooth/controller_port.o bluetooth/le_radio.o \
       bluetooth/le_deadline.o bluetooth/le_sleep.o bluetooth/radio_offset.o \
       bluetooth/le_slot.o bluetooth/le_timing.o bluetooth/le_rx.o bluetooth/le_tx.o \
       bluetooth/le_submit.o bluetooth/le_service.o bluetooth/bytes.o bluetooth/le_peripheral.o \
       bluetooth/le_config.o bluetooth/le_adv_radio.o bluetooth/le_adv_schedule.o \
       bluetooth/le_link_command.o bluetooth/le_adv_command.o bluetooth/le_host.o \
       bluetooth/le_command.o bluetooth/le_meta.o bluetooth/le_event.o bluetooth/le_procedure.o \
       bluetooth/le_connection.o bluetooth/le_pdu.o bluetooth/le_receive.o bluetooth/le_link.o \
       bluetooth/slots.o bluetooth/afh.o bluetooth/search.o bluetooth/sniff_config.o \
       bluetooth/sniff_window.o

# Board initialization, file services, update and persistent records.
LTO += system/app_task.o system/startup.o driver/gpio_start.o driver/power_setup.o \
       driver/board_power.o driver/adc_start.o system/kernel.o driver/mmu.o driver/debug.o \
       driver/crc.o storage/user_config.o storage/vfs.o storage/sd_path.o storage/sdfile.o \
       storage/update_flash.o storage/update_session.o storage/update_directory.o \
       storage/update.o storage/vm.o storage/vm_access.o system/idle.o system/task_state.o \
       system/stack_frame.o system/buffer.o $(LMP_COMMON)

# USB setup and endpoints.
LTO += usb/endpoint.o usb/control.o usb/memory.o usb/config.o usb/power.o usb/port.o usb/mode.o \
       usb/mass_setup.o usb/mass_worker.o usb/standard.o usb/request.o usb/descriptor.o \
       usb/report_select.o usb/setup.o

# Host ACL dispatch, voice buffers and services.
LTO += bluetooth/acl_transmit.o bluetooth/radio_frame.o bluetooth/voice.o \
       bluetooth/voice_port.o bluetooth/voice_schedule.o bluetooth/host_acl.o \
       bluetooth/classic_acl.o bluetooth/signaling.o bluetooth/le_acl.o bluetooth/gatt.o \
       bluetooth/attributes.o bluetooth/smp.o bluetooth/serial.o profile/command.o \
       bluetooth/voice_packet.o bluetooth/sdp.o bluetooth/services.o bluetooth/baseband.o \
       bluetooth/access_code.o bluetooth/audio_queue.o

# Radio calibration, frame dispatch, discovery and Classic interrupts.
LTO += bluetooth/radio_test.o bluetooth/radio_fcc.o bluetooth/activity.o bluetooth/radio_idle.o \
       bluetooth/radio_analog.o driver/delay.o bluetooth/radio_start.o bluetooth/radio_scan.o \
       bluetooth/radio_tx_iq.o bluetooth/radio_rx_iq.o bluetooth/radio_tx_dc.o \
       bluetooth/radio_dc.o bluetooth/agc.o bluetooth/radio_rx_dispatch.o bluetooth/radio_rx.o \
       bluetooth/radio_tracking.o bluetooth/radio_tx.o bluetooth/handoff.o \
       bluetooth/radio_link.o bluetooth/classic_clock.o bluetooth/radio_switch.o \
       bluetooth/inquiry.o bluetooth/tws_link.o bluetooth/tws_call.o bluetooth/tws_media.o \
       bluetooth/tws_keys.o bluetooth/tws_data.o bluetooth/tws_transmit.o bluetooth/tws_transfer.o \
       bluetooth/tws_complete.o bluetooth/discovery.o bluetooth/discovery_rx.o \
       bluetooth/search_activity.o bluetooth/classic_rx.o bluetooth/discovery_irq.o \
       bluetooth/random_page.o bluetooth/inquiry_rx.o bluetooth/radio_test_rx.o \
       bluetooth/radio_test_tx.o bluetooth/role_rx.o bluetooth/bulk.o bluetooth/sniff_cycle.o \
       bluetooth/sniff_start.o bluetooth/sniff_schedule.o bluetooth/sniff_request.o \
       bluetooth/lmp_switch.o bluetooth/lmp_role_result.o bluetooth/acl_receive.o \
       bluetooth/discovery_port.o

# Link manager, controller and task entry points.
LTO += bluetooth/lmp_handle.o bluetooth/lmp_name.o bluetooth/lmp_event.o \
       bluetooth/controller_mail.o bluetooth/controller.o bluetooth/controller_task.o \
       bluetooth/worker.o bluetooth/hci.o bluetooth/classic_information.o \
       bluetooth/classic_device.o bluetooth/lmp_forward.o bluetooth/link_control.o \
       bluetooth/link_policy.o input/battery.o lighting/indicator.o link/reconnect.o \
       link/user.o usb/status.o usb/transfer.o usb/scsi.o usb/irq.o

# The Classic decoder and voice handlers precede the SDK adapters.
# Keep the adapters ahead of their first use by the link manager.
LTO += bluetooth/lmp_receive.o bluetooth/lmp_voice.o
LTO := $(addprefix $(OUT)/,$(LTO)) $(ADAPTERS) \
       $(OUT)/bluetooth/lmp_combination.o $(OUT)/bluetooth/lmp_pin.o

OBJECTS := $(patsubst %.c,$(OUT)/%.o,$(SOURCES)) $(OUT)/system/switch.o
OBJECTS := $(LTO) $(filter-out $(LTO),$(OBJECTS))
LAYOUT_OBJECTS := $(OBJECTS) $(OUT)/system/reset.o
