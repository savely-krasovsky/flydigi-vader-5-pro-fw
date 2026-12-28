# Public entry points retained by the BR23 archives or used by the
# emulator. Keep the registration tables available through LTO.
# BR23 cpu.a retains its RAM SPI API even when a client inlines a call.
NOR_API := flash_address flash_cache_drop flash_offset nor_busy nor_cache_prime nor_delay \
           nor_dma nor_enter nor_erase nor_exit_continuous nor_invalidate nor_leave \
           nor_program nor_read nor_read_data nor_read_id nor_read_lane nor_receive_byte \
           nor_receive_lanes nor_resume nor_resume_continuous nor_select nor_select_delay \
           nor_send_address nor_send_byte nor_send_lane nor_send_lanes nor_sleep \
           nor_suspend nor_wait nor_wait_ready nor_wake nor_write_enable

USB_CONTROL_API := usb_control_status usb_control_write usb_ack_status usb_ack_data \
                   usb_stall usb_send_status usb_control_tx

PUBLIC_API := ccm_transfer aes_encrypt_block radio_voice_disable radio_voice_slots \
          radio_voice_yield classic_baseband_command classic_link_policy classic_link_control \
          packet_alloc le_dma_alloc le_rx_alloc le_tx_alloc le_set_filter le_adv_timeout \
          le_set_adv_channels le_register_power le_adv_packet le_adv_start le_local_address \
          le_adv_local le_adv_schedule le_send_acl le_adv_enable le_adv_disable \
          le_adv_parameters le_suggested_tx_octets le_suggested_tx_time le_read_channels \
          le_accept_add le_accept_remove le_write_default_length le_adv_data le_scan_response \
          le_message le_hold_connection max_length_fields le_timer_start le_timer_bind \
          random_bytes random_fill_words lmp_format_packet transmit_alloc transmit_release \
          controller_voice_request radio_tx_empty lmp_report_key_sizes radio_clock_offset \
          radio_acl_enable radio_frame_edr radio_frame_calibrate lmp_calibrating \
          lmp_update_flags autotest_fields calibration_fields sco_lengths remote_page_fields \
          name_complete_fields name_fragment_fields controller_process hci_controller \
          classic_reset hci_read_buffers hci_read_status controller_launch \
          controller_wait_ready controller_route_acl lmp_send_acl worker_name_id workers_run \
          workers_dispatch radio_voice_space radio_bit_offset classic_request_sleep \
          classic_cancel_supervision radio_rx_pointer radio_sniff_init receive_limit \
          receive_capacity radio_allocate_address radio_stop_random_page radio_prepare_rx \
          discovery_cancel_alarm radio_test_configure test_pattern early_init gpio_ports \
          timer_user_start spi_enable spi_disable exchange_report gamepad_service \
          feedback_ticks feedback_left feedback_right switch_end_write switch_send_extended \
          switch_mcu_response hid_send_address hid_process track_load_step buttons_trigger \
          frame_checksum frame_stage frame_send frame_init board_update_pairing sdp_services \
          device_name_compare devices_start device_write sdfile_ops sd_path_component \
          timer_clock_start timer_user_cancel timer_set_argument buffer_size buffer_shrink \
          le_anchor_stop le_enable_interrupts le_suspend le_rx_frame le_rx_refill le_tx_service \
          le_tx_wake power_cancel_sleep le_arbitrate le_hold le_latency_disable le_start \
          le_set_public_address le_queue_procedure le_start_response_timer le_send_control \
          le_update_compensation sleep_accuracy_ppm le_features_complete le_encryption_change \
          le_refresh_complete le_finish_procedure le_find le_control_pdu le_push_acl \
          le_accepted le_filter_request le_initial_tx_octets le_initial_tx_time le_cancel_power \
          le_radio_free key_request_fields synchronous_fields lmp_query_name lmp_event \
          timer_add le_slot_alloc le_radio_alloc le_attach le_standby radio_tx_power \
          radio_tx_settings tws_esco_countdown tws_media_channel tws_keys_channel kernel_start \
          mailbox_init scheduler_start timeout_start list_remove list_append queue_send \
          application_wait mass_send mass_task usb_read_packet usb_take_rx append_listener \
          events task_spawn clock_set mass_start mass_stop gpio_input gpio_digital \
          usb_rx_status
PUBLIC_API += $(USB_CONTROL_API) $(NOR_API)

# Component tests need the dynamic clock query and individual input stages.
STAGES := clock_rate rumble_tick flashplay_frame mapping_controls mapping_motion mapping_tick \
          flashplay_output switch_requests switch_update xbox_update
