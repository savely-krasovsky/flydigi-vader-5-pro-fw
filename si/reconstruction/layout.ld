/* Recovered section order for the fixed BR23 image. The linker
 * computes function and object addresses from its regular inputs. */
INCLUDE reconstruction/rom.ld
kernel_alignment = 4;
__ram_load = __flash_start + __fixed_code_size;
INCLUDE reconstruction/startup.ld
SECTIONS
{
    .text.startup __flash_start : AT(__flash_start) {
        /* Reset and USB endpoints */
        *(.text.si_reset)
        *.lto.o(.text)
        *(.text.usb_stage .text.hid_descriptor_length)
        *.lto.o(.text.hid_*)
        */usb/features.o(.text .text.*)
        *(.text.mass_configure)
        *(.text.usb_write_tx_csr)
        */usb/endpoint_config.o(.text .text.*)
        *(.text.mass_setup)
        *(.text.mass_reset .text.mass_receive)
        *(.text.mass_wake .text.usb_tx_status)
        *(.text.mass_ready)
        *(.text.mass_stall_tx)

        /* Storage worker and endpoint callbacks */
        *(.text.power.watchdog)
        *(.text.mass_stage)
        *(.text.mass_task)
        *.lto.o(.gpio_ram)
        *(.text.mass_stop .text.usb_set_part .text.mass_start)
        *(.text.mass_notify)
        *(.text.mass_close_media)
        *(.text.mass_shutdown .text.usb_disable)
        *(.text.bluetooth_disconnect)
        *(.text.usb_request_reset .text.usb_read_power)
        *(.text.usb_idle)
        */usb/bus.o(.text .text.*)
        *(.text.usb_control_status .text.usb_irq)

        /* SPI, board setup and persistent profiles */
        *(.text.crc16)
        *(.text.records_load_model)
        *.lto.o(.spi_code)
        *(.text.spi_open)
        */lighting/animation.o(.text .text.*)
        *(.text.board_wake_init)
        */driver/rtc_gpio.o(.text .text.*)
        *(.text.buttons_init)
        */driver/board_io.o(.text .text.*)
        */input/gamepad.o(.text .text.*)
        *(.text.profiles_load_peers)
        */switch/calibration.o(.text .text.*)
        *(.text.records_load_settings)
        *(.text.channels_reset)
        *(.text.spi_interrupt .text.spi_disable)
        */profile/mapping.o(.text .text.*)
        *(.text.mapping_index)
        *(.text.dongle_transition)
        */system/apps.o(.text .text.*)

        /* Update and link commands */
        *(.text.update_ack .text.update_restart .text.update_complete .text.update_cancel)
        */driver/board_sleep.o(.text .text.*)
        */driver/board_off.o(.text .text.*)
        *(.text.board_home_released)
        *(.text.dongle_random)
        *(.text.board_wake_held .text.buttons_trigger)
        *(.text.spi_*)
        *(.text.command_ack)
        */link/wireless.o(.text .text.*)
        *(.text.display_loop .text.identity_model)
        *(.text.upload_append)
        *(.text.command_receive)
        *(.text.bus_dma_irq)

        /* Stick, motion and battery sampling */
        *(.text.sample_battery)
        *(.text.sample_*)
        *(.text.patterns_upload)
        */lighting/led_transfer.o(.text .text.*)
        *(.text.board_boot_check)
        *(.text.mode_update)
        *(.text.records_save_mode)
        *(.text.adc_sum)
        *(.text.motion_push)
        *(.text.indicator_refresh)
        *(.text.bluetooth_connect)

        /* Bluetooth activity and HID reports */
        *(.text.detach_activity .text.activity_adjust .text.link_task_code)
        *(.text.input.stick)
        *(.text.usb_send_report)
        *(.text.xinput_update)
        */bluetooth/hid_input.o(.text .text.*)
        *(.text.rumble_level)
        */feedback/request.o(.text .text.*)
        *(.text.switch_end_write)
        *(SORT_BY_NAME(.text.switch_rumble_*))
        *(.text.switch.reports .text.switch_subcommand)
        *(.text.hid_process)
        *(.text.switch_send_standard)
        */profile/report.o(.text .text.*)

        /* Profile tracks and gamepad loop */
        *(.text.track_start_button)
        *.lto.o(.text.profile.step) */profile/step.o(.text.profile.step)
        *(.text.track_start_motion .text.mapping_press)
        */profile/axis.o(.text .text.*)
        *(.text.track_start_axis)
        *(.text.axis_direction)
        */profile/source.o(.text .text.*)
        */profile/response.o(.text .text.*)
        */profile/follow.o(.text .text.*)
        *(.text.track_*)
        */profile/touch.o(.text.flashplay_*)
        *(.text.gamepad_service)
        */lighting/render.o(.text .text.*)

        /* User and Bluetooth tasks */
        *(.text.user_task)
        *(.text.profiles_save)
        *(.text.mode_reset .text.board_disconnect_usb)
        */bluetooth/host_start.o(.text .text.*)
        *(.text.shutdown_signal)
        */driver/regulator.o(.text .text.*)
        *(.text.wake_pin_fault)
        *(.text.falling_edge .text.rising_edge)
        */driver/wakeup.o(.text)
        *(.text.wake_pins_configure)
        *(.text.charger_update)
        */driver/wake_source.o(.text .text.*)
        */driver/soft_off.o(.text .text.*)
        *(.text.bluetooth_task)
        *(.text.user_tick)

        /* ADC, charger, bus interrupt and timers */
        */driver/adc_conversion.o(.text .text.*)
        */driver/charger_detect.o(.text .text.*)
        *(.text.charger_start)
        *(.text.board_clock_*)
        *(.text.motor_output)
        *(.text.bus_port_irq)
        *(.text.radio_defaults)
        *(.text.board_early_init)
        */driver/spi_pins.o(.text .text.*)
        *(.text.io_*)
        */driver/clock.o(.text.timer_*)
        *(.text.timer_clock_irq)
        *(.text.fault_reset)
        *(.text.wake_irq)
        *(.text.power.clock .text.power.rc)

        /* Flash records, sleep and wakeup */
        *(.text.otg_idle)
        */driver/flash*.o(.text .text.*)
        */storage/vm_flash.o(.text .text.*)
        *(.text.vm_erased)
        */storage/vm_collect.o(.text .text.*)
        *(.text.vm_start)
        *(.text.vm_accept)
        *(.text.vm.access)
        */storage/vm_write.o(.text .text.*)
        *(.text.power.resume .text.sleep_system_irq)
        *(.text.power_timeout)
        *(.text.sleep_timer_*)
        *(.text.power.interval)
        *(.text.watchdog_set)
        *(.text.flash_open .text.delay)
        *(.text.debug_*)
        *(.text.early_init)
        *(.text.list_add_tail)
        *(.text.wake_configure)
        *(.text.adc_add)
        *(.text.power_request_sleep)

        /* LE packet pools and controller transport */
        *(.text.le.pool .text.le_queue_push .text.le_set_flag)
        *(.text.le.queue .text.bt_read16)
        */bluetooth/le_alloc.o(.text .text.*)
        *(.text.le_add_tail)
        */bluetooth/format.o(.text .text.*)
        *(.text.packet_push)
        *(.text.worker_wake)
        *(.text.list_detach)
        */bluetooth/le_release.o(.text .text.*)
        *(.text.le_count_sent)
        *(.text.le_timer_cancel)
        *(.text.packet_pop .text.le_consume_sent)
        *(.text.aes_encrypt_block .text.bt_reverse)
        *(.text.controller.port)

        /* Activity queues and idle handlers */
        *(.text.activity_restart .text.radio_idle_set_deadline)
        *(.text.activity_enable .text.activity_run)
        *(.text.activity_run_for)
        *(SORT_BY_NAME(.text.radio_queue_*))
        *(.text.list_join .text.activity_remove .text.radio_test_enqueue)
        *(.text.activity_run_others)
        *(.text.tws_list_*)
        *(.text.tws_media_sync_code)
        *(.text.packet_pool_init .text.thread .text.bt_read24)
        *(.text.bt_read32)
        *(.text.worker_remove)
        *(.text.packet_pool_clear .text.idle_timeout)
        *(.text.idle_*)
        *(.text.ccm_transfer)

        /* Update client, ATT replies and host tasks */
        *(.text.update_crc .text.update_header_crc .text.update_erase .text.update.directory)
        *(.text.update_task)
        *(.text.att_notify_*)
        *(.text.host_initialize)
        *(.text.channels_connect)
        *(.text.host_resume_advertising)
        */bluetooth/aes128.o(.text .text.*)
        */bluetooth/smp_block.o(.text .text.*)
        *(.text.att_mtu .text.att_services .text.le_request_parameters .text.att_error)
        *(.text.att_serial_characteristic .text.att_descriptors .text.att_descriptor)
        *(.text.att_write_complete)
        *(.text.update.client)
        *(.text.flashplay_status)
        */bluetooth/att.o(.text .text.*)
        *(.text.channels_configure)
        *(.text.sdp.reply)
        *(.text.hid_handshake)
        *(.text.host_*)
    }
    .runtime.text.libc : { *libc.a:*(.text) }
    .runtime.text.compiler_rt : { *libcompiler-rt.a:*(.text) }

    .rodata.board ALIGN(16) : {
        *(.rodata.mass_interface)
        . = ALIGN(16);
        *(.rodata.endpoint_direction .rodata.wireless_name)
        *(.rodata.dongle_ops .rodata.idle_app_ops)
        *(.rodata.task_configs)
        *(.rodata.wake_policy)
        *(.rodata.xinput_buttons)
        *(.rodata.create_connection)
        *(.rodata.charger_ops)
        *(.rodata.indexed_records)
        *(.rodata.advertising_offsets .rodata.scan_gains)
        *(.rodata.sco_types .rodata.idle_ops)
        *(.rodata.connection_request)
        *(.rodata.parameter_request)
        *(.rodata.mtu_reply .rodata.service_reply .rodata.write_reply .rodata.zero_reply)
        *(.rodata.error_reply)
        *(.rodata.address_reply)
        board_catalog = ALIGN(16);
    }
    INCLUDE reconstruction/catalog.ld
    .rodata.descriptors . : {
        *(.rodata.sdp_services)
        . = ALIGN(4);
        *(.rodata.otg_port)
        *(.rodata.idle_app_name)
        *(.rodata.charger_name)
        *(.rodata.create_fields .rodata.handle_byte .rodata.address_only)
        *(.rodata.address_byte .rodata.address_key .rodata.address_pin)
        *(.rodata.handle_word .rodata.handle_only .rodata.address_caps .rodata.event_mask)
        *(.rodata.name_field .rodata.class_field .rodata.extended_response)
        *(.rodata.advertising_parameters .rodata.advertising_data .rodata.handle_key)
        *(.rodata.usb_name .rodata.otg_name)
        *(.rodata.event_name)
    }
    /* The empty command format shares the terminator of "(null)". */
    .rodata.no_fields : {
        */bluetooth/commands.o(.rodata.str1.1)
        */system/diagnostic.o(.rodata.str1.1)
    }
    .rodata.formats : {
        *(.rodata.high_timer_name)
        *(.rodata.le_sleep_name .rodata.update_fields .rodata.connection_fields)
        *(.rodata.handle_four_words)
        *(.rodata.key_response_fields .rodata.notification_fields .rodata.connection_request_fields)
        *(.rodata.response_fields)
        *(.rodata.pause_fields)
        *(.rodata.lmp_start_fields)
        *(.rodata.stop_fields)
        *(.rodata.io_fields)
        *(.rodata.slots_fields)
        *(.rodata.esco_disconnect_fields)
    }
    /* Merge the file mode "r" into the suffix of "edr". */
    .rodata.classic_names : {
        */bluetooth/classic_sleep.o(.rodata.str1.1)
        */storage/address.o(.rodata.str1.1)
    }
    .rodata.names : {
        *(.rodata.tws_name)
        *(.rodata.controller_name)
        *(.rodata.h4_name)
        *(.rodata.hci_worker_name .rodata.buffer_fields)
    }
    .sdk.data.hash_name : { *.lto.o(.rodata.str1.1) }
    .rodata.tables ALIGN(32) : {
        */input/reports.o(.rodata.cst32)
        *(.rodata.gpio_ports)
        */bluetooth/radio_pll.o(.rodata.pll_*)
        *(.rodata.power_table .rodata.settings_table .rodata.gain_program)
        *(.rodata.gain_offset)
    }

    .text.radio : {
        *(.text.radio_set_clock)
        *(.text.radio_tx_power .text.radio_tx_settings)
        */bluetooth/radio_config.o(.text.radio_set_*)
        */bluetooth/radio_sleep.o(SORT_BY_NAME(.text.*))
        *(.text.classic_rf_code.offset)
        *(.text.radio_read_trim .text.radio_next_slot)
        *(.text.radio_modem_start)
        *(.text.radio_analog_*)
        *(.text.radio_pll_bank)
        *(.text.radio_apply_trim)
        *(.text.radio_rx_trim_start)
        *(.text.radio_pll_start)
        *(.text.bt_rf_code)
        */bluetooth/radio_pll.o(.text .text.*)
        *(.text.radio_test_power)
    }
    .rodata.harmony_response : { *(.rodata.harmony_response) }
    .text.vendor : { *(.text.vendor_command) }
    .rodata.h4_controller ALIGN(4) : { *(.rodata.h4_controller) }
    .text.controller : {
        *(.text.hci_command .text.controller_launch .text.controller_wait_ready)
        *(.text.hci_send_acl)
        */bluetooth/hci_event.o(.text .text.*)
        *(.text.controller_post .text.controller_voice_request)
        *(.text.controller_post_link)
        *(.text.hci_init_version)
        *(.text.hci_command_complete)
        *(.text.controller_task)
        *(.text.controller_start .text.controller_stop .text.controller_wait)
        *(.text.controller_wake)
        *(.text.h4_init .text.h4_open .text.h4_close)
        */bluetooth/transport.o(.text .text.*)
        *(.text.controller_receive)
        *(SORT_BY_NAME(.text.controller_*))
    }
    .rodata.le_power_ops : { *(.rodata.le_power_ops) }
    .text.le : {
        *(.text.le.radio .text.le.tx .text.le_rx_irq)
        *(.text.le.sleep)
        *(.text.le_sleep_*)
        *(.text.le_set_instant .text.le_set_window)
        *(.text.le_set_channels .text.le_set_mode .text.le_set_widening .text.le_clear_timeout)
        */bluetooth/le_period.o(.text .text.*)
        */bluetooth/le_control.o(.text .text.*)
        *(.text.le_rx_deliver .text.le.submit)
        *(.text.le.slot .text.le_update_compensation .text.le_set_callbacks)
        *(.text.le.slot.open .text.le_set_filter .text.le_adv_timeout)
        *(.text.le_set_adv_channels .text.le_prepare_rx .text.le_adv_packet)
        *(.text.le_register_power .text.le_adv_start)
        *(.text.le_next_slot .text.le_radio_start)
        *(.text.le_send_data)
        *(.text.le_radio_stop)
        *(.text.le_release_acl)
    }
    .rodata.le ALIGN(8) : {
        *(.rodata.sleep_accuracy_ppm)
        *(.rodata.le_link_callbacks)
        . = ALIGN(8);
        *(.rodata.feature_exchange .rodata.terminate_link)
        *(.rodata.version_exchange)
        *(.rodata.refresh_encryption .rodata.start_encryption)
        *(.rodata.refresh_reply .rodata.start_reply .rodata.length_exchange)
        *(.rodata.advertiser_callbacks)
    }
    .text.link ALIGN(8) : {
        */bluetooth/le_window.o(.text .text.*)
        *(.text.le.meta)
        *(.text.le_apply_channels)
        *(.text.le_narrow_window)
        */bluetooth/le_disconnect.o(.text .text.*)
        */bluetooth/le_callbacks.o(.text .text.*)
        */bluetooth/le_watchdog.o(.text .text.*)
        *(.text.le.procedure .text.le_response_expired)
        *(.text.le_control_action)
        *(.text.le.requests)
        */bluetooth/le_close.o(.text .text.*)
        *(.text.le_process)
        *(.text.le_deliver_acl .text.le_instant_passed .text.send_response)
        */bluetooth/le_length.o(.text .text.*)
        *(.text.le_packet .text.peripheral_update_complete .text.pause_data)
        *(.text.le.connection)
        *(.text.le_directed_timeout)
        *(.text.le.filter)
        *(.text.le_directed_peer)
        *(.text.le.advertising)
        *(.text.le_wake)
        *(.text.le.host)
        *(.text.le_accept_*)
        *(.text.le_read_channels .text.le_write_default_length .text.le_receive_data)
        *(.text.le_set_public_address .text.le_message .text.le_push_acl)
        *(.text.le_*)
    }

    /* Leave the three SDK libraries unmapped in the comparison
     * profile that imports their services from flash. */
    .sdk.data.ssp : { *(.classic_lmp_const) }
    . += SIZEOF(.sdk.data.ssp) ? 0 : 24;
    .rodata.autotest_name : { *(.rodata.autotest_name) }
    .text.lmp : {
        /* Classic link manager */
        *(.text.bt_malloc)
        *(.text.classic_clock_ahead .text.radio_access_parity .text.classic_clock_add)
        *(.text.classic_lmp_code.common)
        *(.text.endian_change .text.lmp_has_esco)
        *(.text.lmp_detach .text.lmp_setup_complete)
        *(.text.lmp_role_changed)
        *(.text.lmp_active_esco)
        *(.text.transmit_front .text.lmp_power_increase)
        *(.text.lmp_connection_complete .text.lmp_role_open)
        *(.text.lmp_receive_public_key)
        *(.text.lmp_decode .text.lmp_connection_request)
        */bluetooth/lmp_role_request.o(.text .text.*)
        *(.text.lmp_combine)
        *(.text.lmp_key_*)
        *(.text.lmp_select_protocol)
        *(.text.lmp_find)
        *(.text.receive_release .text.receive_alloc .text.receive_enqueue)
        *(.text.lmp_prepare_public_key)
        */bluetooth/lmp_pair_check.o(.text .text.*)
        *(.text.lmp_set_handler)
        *(.text.lmp_encryption_enabled)
        *(.text.bt_free)
        */bluetooth/lmp_slots.o(.text .text.*)
        *(.text.lmp_resume_encryption)
        *(.text.lmp_role_close)

        /* Link setup, scan and connection events */
        *(.text.lmp_slave)
        *(.text.classic_lmp_code.result)
        *(.text.lmp_request_*)
        */bluetooth/lmp_pair_number.o(.text .text.*)
        */bluetooth/lmp_master.o(.text .text.*)
        *(.text.classic_lmp_code.switch)
        */bluetooth/scan_retry.o(.text .text.*)
        *(.text.classic_lmp_code.name)
        *(.text.classic_lmp_code.receive)
        *(.text.receive_limit)
        */bluetooth/lmp_scan.o(.text .text.*)
        *(.text.lmp_release_connections .text.lmp_connection_timeout)
        */bluetooth/lmp_page.o(.text .text.*)
        *(.text.classic_clock_elapsed .text.receive_available .text.classic_lmp_code.audio)
        *(.text.transmit_shrink)
        *(.text.bulk_start)
        *(.text.lmp_reset_connections)
        *(.text.lmp_event)
        */bluetooth/lmp_command.o(.text .text.*)
        *(.text.classic_lmp_code.handle)
        *(.text.lmp_read_version)
        *(.text.classic_lmp_code.link .text.classic_link_policy)
        *(.text.classic_reset .text.classic_baseband_command)
        *(.text.hci_read_*)
        *(.text.classic_vendor_command)
        *(.text.hci_set_address)
        *(.text.classic_release_acl)
    }
    .sdk.data.auth : { *(.classic_lmp_auth_const) }
    .text.auth : { *(.classic_lmp_auth_code) }
    . += SIZEOF(.text.auth) ? 0 : 0xb3c;

    .rodata.classic : {
        *(.rodata.general_inquiry_* .rodata.inquiry_scan_ops)
        *(.rodata.page_scan_ops)
        *(.rodata.inquiry_ops .rodata.train_repetitions .rodata.page_ops)
        *.lto.o(.rodata.cst8 .rodata.basic_acl .rodata.enhanced_acl)
        *(.rodata.connection_ops)
        *(.rodata.search_frequencies)
        *(.rodata.h2_sequence)
        *(.rodata.msbc_silence)
        *(.rodata.search_ops)
        *(.rodata.classic_power_ops)
        *(.rodata.basic_limits .rodata.enhanced_limits .rodata.enhanced_voice_limits)
        *(.rodata.basic_voice_limits .rodata.fcc_*)
    }
    .text.classic : {
        /* Classic radio and receive interrupts */
        *(.text.classic_rf_code.frame)
        *.lto.o(.text.classic_rf_code)
        *(.text.radio_idle_enable)
        *(.text.radio_link_clocks)
        *(.text.classic_rf_code.tx .text.radio_tx_clear .text.radio_fill_tx)
        *(.text.radio_tx_empty)
        *(.text.radio_link_clock .text.radio_slot_offset)
        *(.text.radio_block_rx)
        */bluetooth/rx_control.o(.text .text.*)
        */bluetooth/radio_sync.o(.text .text.*)
        *(.text.classic_rf_code.afh .text.radio_drain_rx .text.radio_resume_rx)
        *(.text.classic_rf_code.voice .text.radio_set_lt_address)
        *(.text.radio_set_format)
        *(.text.radio_set_*)
        *(.text.discovery_alarm .text.classic_rf_code.scan)
        *(.text.radio_fhs .text.radio_tx_pointer .text.radio_role_page)
        *(.text.radio_start_page_scan .text.radio_start_inquiry_scan .text.radio_release_packet)
        *(.text.radio_release_address)
        *(.text.classic_rf_code.dut .text.classic_rf_code.link)
        */bluetooth/scan_stop.o(.text .text.*)
        *(.text.radio_start_page)
        *(.text.classic_rf_code.page)
        *(.text.discovery_*)
        *(.text.classic_rf_code.handoff .text.radio_open_link)
        *(.text.radio_frame_select .text.radio_refresh_supervision)
        *(.text.classic_rf_code.discovery .text.radio_search_channel)
        *(.text.classic_rf_code.receive)
        *(.text.classic_rf_code)

        /* Inquiry, voice and sleep transitions */
        *(.text.listen_for_inquiry .text.pause_inquiry_scan)
        *(.text.pause_page_scan)
        */bluetooth/inquiry_event.o(.text .text.*)
        *(.text.inquiry_*)
        *(.text.send_page .text.pause_page)
        *(.text.afh_timeout)
        */bluetooth/connection_activity.o(.text .text.*)
        *(.text.classic_rf_code.retry)
        *(.text.classic_rf_code.voice_packet .text.radio_voice_anchor)
        *(.text.search_*)
        */bluetooth/classic_irq.o(.text .text.*)
        *(.text.classic_sleep_*)
        *(.text.slot_timer_disable .text.radio_rx_ready)
        *(.text.classic_bit_clock)
        *(.text.radio_fill_channels)
        */bluetooth/classic_radio.o(.text .text.*)
        *(.text.classic_rf_code.voice_setup)
        *(.text.radio_start_inquiry)
        *(.text.classic_cancel_supervision)
        *(.text.radio_*)
        *(.text.classic_request_sleep)

        /* Sniff transitions and link management */
        *(.text.classic_lmp_code.start)
        *(.text.sniff_close)
        *(.text.schedule_next)
        *(.text.classic_lmp_code.sniff)
        */bluetooth/sniff_wake.o(.text .text.*)
        */bluetooth/lmp_encryption_timer.o(.text .text.*)
        *(.text.lmp_receive_pause .text.lmp_receive_resume)
        *(.text.classic_lmp_code.schedule)
        *(.text.sniff_stopped)
        *(.text.lmp_start_accepted .text.lmp_stop_accepted)
        *(.text.sniff_refused .text.unsniff_refused)
        *(.text.lmp_challenge_rejected)
        *(.text.lmp_random_rejected)
        *(.text.sniff_allowed .text.sniff_open)
        */bluetooth/sniff_offset.o(.text .text.*)
        *(.text.sniff_peer_exit)
        */bluetooth/lmp_challenge.o(.text .text.*)
        *(.text.lmp_receive_response)
        *(.text.lmp_receive_mode .text.lmp_receive_size)
        *(.text.lmp_report_key_sizes)
        */bluetooth/lmp_cipher.o(.text .text.*)
        *(.text.lmp_supports_ssp)
        *(.text.lmp_slave_initial)
        *(.text.lmp_slave_combination)
        */bluetooth/lmp_slave_key.o(.text .text.*)
        *(.text.afh_sniff_delay)
        *(.text.lmp_slave_pair)
        *(.text.lmp_calculate_key)
        *(.text.lmp_slave_encrypt)
        *(.text.lmp_pause_encryption)
        *(.text.lmp_master_key)
        */bluetooth/lmp_encryption.o(.text .text.*)
        *(.text.lmp_master_*)
        *(.text.lmp_stop_encryption)
        *(.text.sniff_detach)

        /* TWS link, data and call handling */
        *(.text.tws_link_*)
        *(.text.tws_slot_*)
        *(.text.tws_lmp_*)
        */bluetooth/tws_lmp.o(.text .text.*)
        *(.text.classic_tws_code.data .text.tws_check_rx)
        *(.text.classic_tws_code.transfer)
        */bluetooth/tws_sbc.o(.text .text.*)
        */bluetooth/tws_power.o(.text .text.*)
        */bluetooth/tws_call.o(.text .text.*)
        */bluetooth/tws_transport.o(.text .text.*)
        *(.text.sniff_request)
        *(.text.classic_tws_code.keys)
        *(.text.key_event)
    }
    .tws_calls : { tws_calls_begin = .; KEEP(*(.tws_sync_call)) tws_calls_end = .; }
    .rodata.tws_channels : { INCLUDE reconstruction/tws_channels.ld }
    .text.update : { *(.text.update_transform) }
    .rodata.devices : { INCLUDE reconstruction/devices.ld }

    .text.services : {
        *(.text.device_control .text.device_read)
        *(.text.device_write .text.device_close)
        *(.text.device_open .text.devices_start)
        *(.text.task_*)
        *(.text.memory_layout_fault)
        *(.text.page_*)
        *(.text.allocation_fault)
        *(.text.interrupt_register .text.stack_fault)
        *(.text.device_name_compare)
        */storage/router.o(.text .text.*)
        */storage/address.o(.text .text.*)
        */storage/config.o(.text .text.*)
        *(.text.append_listener .text.event_post)
        *(.text.event_*)
        *(.text.system.*)
        *(.text.buffer_*)
        *(.text.application_event)
        */system/application.o(.text .text.*)
        *(.text.application_start)
        *(.text.application_message)
        */storage/file_open.o(.text .text.*)
        *(.text.file_attributes)
        *(.text.file_close .text.file_flash_offset)
        */storage/file_io.o(.text .text.*)
        *(.text.sd_mount)
        *(.text.sd.path)
        *.lto.o(.text.sd_*)
        *(.text.sd_default_offset)
        *(.text.file_mount)
        *(.text.sd_start)
        *(.text.boot_accept .text.kernel_start)
        *(.text.app_core .text.update_base)
        */system/diagnostic.o(.text .text.*)
    }
    .rodata.file_systems ALIGN(4) : { INCLUDE reconstruction/file_systems.ld }
    INCLUDE reconstruction/init.ld
    .rodata.event_hooks : { *(.rodata.event_hooks) event_hooks_end = .; }
    .rodata.stores : { INCLUDE reconstruction/stores.ld }
    .rodata.targets : {
        targets = .;
        KEEP(*(.lp_target))
        idle_targets_end = .;
    }

    .text.bigint : { *(.crypto_bigint_code) }
    .sdk.text.hash : { *(.crypto_code) }
    .sdk.data.hash : { *(.crypto_const) }
    .text.curve : { *(.text.vli_curve) }
    .rodata.curve : { *(.rodata.curve_*) }
    .sdk.text.pairing : { *(.hmac_code) }
    . += SIZEOF(.sdk.text.pairing) ? 0 : 0x1692;

    .text.system : {
        *(.text.heap.release)
        *(.text.heap.allocate .text.heap_zero)
        *(.text.malloc)
        */system/stack.o(.text .text.*)
        *(.text.mmu_disable)
        *(.text.stack_prepare)
        *(.text.power_sleep)
        *(.text.tick_stop .text.tick_restart)
        *(.text.stack_activate)
        *(.text.scheduler_switched)
        *(.text.tick_irq)
        *(.text.sleep_timeout)
        */system/tick.o(.text .text.*)
        *(.text.leading_zeros)
        */system/scheduler_boot.o(.text .text.*)
        *(.text.sleep_register)
    }
    .rodata.clocks ALIGN(4) : {
        *(.rodata.tick_ops)
        INCLUDE reconstruction/spi.ld
    }
    .text.pll : {
        *(.text.clock_select_profile)
        */driver/clock_plan.o(.text .text.*)
        */driver/clock_divider.o(.text .text.*)
        *(.text.pll_*)
        *(.text.clock.*)
        *(.text.clock_read_status)
    }
    .rodata.system_voltage : { *(.rodata.system_voltage) }
    ASSERT(. <= __ram_load, "Flash code overlaps RAM load image")
    /* Reject unclaimed loadable inputs, including custom RAM sections.
     * Leave debug information and relocation records to ld. */
    .overflow : { *(COMMON) INPUT_SECTION_FLAGS(SHF_ALLOC) *(*) }
    ASSERT(SIZEOF(.overflow) == 0, "Unplaced application section")
}

/* Imported entry points stay in the two holes when other sections move. */
ASSERT(SIZEOF(.text.auth) ? 1 :
       ADDR(.text.auth) <= function_E3 &&
       function_E21 <= ADDR(.rodata.classic) - 2, "Controller service overlaps application")
ASSERT(SIZEOF(.sdk.text.pairing) ? 1 :
       ADDR(.sdk.text.pairing) <= ssp_shared_secret &&
       f2_function <= ADDR(.text.system) - 2, "Pairing service overlaps application")
