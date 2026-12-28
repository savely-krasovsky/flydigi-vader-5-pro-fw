"""Compare independent SI implementations and count each visited instruction byte once."""

import argparse
import hashlib
import json
import os
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from execution_limits import classify, reviewed_ranges
from factory_code import coverage_by_area, survey

import diff_access_code
import diff_activity
import diff_afh
import diff_aes128
import diff_smp
import diff_adc
import diff_battery
import diff_application
import diff_att
import diff_dongle
import diff_mapping
import diff_track
import diff_axis
import diff_follow
import diff_contacts
import diff_controls
import diff_gamepad
import diff_flashplay
import diff_baseband
import diff_baseband_commands
import diff_bluetooth
import diff_board_io
import diff_board_start
import diff_boot
import diff_reset
import diff_runtime
import diff_startup
import diff_buffer
import diff_bus
import diff_input_loop
import diff_ccm
import diff_clock
import diff_classic_acl
import diff_classic_clock
import diff_classic_faults
import diff_classic_irq
import diff_classic_sleep
import diff_classic_start
import diff_voice
import diff_tws
import diff_tws_data
import diff_discovery
import diff_discovery_rx
import diff_inquiry
import diff_link_control
import diff_lmp_association
import diff_lmp_cipher
import diff_lmp_event
import diff_lmp_legacy
import diff_lmp_master
import diff_lmp_pair
import diff_printf
import diff_lmp_receive
import diff_lmp_release
import diff_lmp_role
import diff_lmp_slave
import diff_lmp_voice
import diff_acl_receive
import diff_event
import diff_exchange
import diff_charge
import diff_context
import diff_controller_task
import diff_device
import diff_flash
import diff_gatt
import diff_hci
import diff_hci_host
import diff_bt_main
import diff_host
import diff_host_init
import diff_channels
import diff_idle
import diff_input
import diff_kernel
import diff_le
import diff_le_acl
import diff_le_adv
import diff_le_link
import diff_le_packet
import diff_le_procedure
import diff_le_rx
import diff_le_schedule
import diff_le_sleep
import diff_le_worker
import diff_lighting
import diff_link
import diff_mass
import diff_memory
import diff_nor
import diff_p33
import diff_power_cycle
import diff_radio
import diff_radio_measure
import diff_radio_pll
import diff_radio_test
import diff_radio_link
import diff_radio_switch
import diff_radio_rx
import diff_radio_tx
import diff_random_page
import diff_records
import diff_profiles
import diff_stick
import diff_rumble
import diff_sleep
import diff_sleep_clock
import diff_sleep_timer
import diff_sniff
import diff_sniff_schedule
import diff_sniff_window
import diff_storage
import diff_tasks
import diff_timers
import diff_user_config
import diff_user_task
import diff_scsi
import diff_sdp
import diff_serial
import diff_signaling
import diff_setup
import diff_usb
import diff_usb_events
import diff_usb_irq
import diff_endpoint
import diff_hid
import diff_switch_report
import diff_subcommand
import diff_vfs
import diff_vm
import diff_update
import diff_wakeup
import diff_workers
from machine import Machine, reference
from trace_slots import byte_ranges, parallel_slots


# These calls enter parts of the original gamepad loop between instructions.
# Only the component link exposes the corresponding C routines individually.
GAMEPAD_STAGES = {
    diff_gamepad.compare_reports, diff_switch_report.compare_requests,
    diff_controls.compare, diff_controls.compare_easing, diff_controls.compare_directions,
    diff_controls.compare_motion, diff_controls.compare_tick, diff_controls.compare_output,
    diff_controls.compare_frame, diff_rumble.compare_ticks, diff_rumble.compare_tick_order,
}


# These tests supply a queue at the missing TWS peer's fixed address.
# Keep their observations separate until after expanding parallel slots.
TWS_QUEUE_TESTS = diff_tws_data.ISOLATED_TRANSFERS


def compare_all(probes, app, jobs):
    if jobs == 1:
        for compare, elf in probes:
            yield compare(elf, app)
        return

    # The emulator maintains native state. Give each worker a separate
    # process and consume results in the same order as a serial run.
    with ProcessPoolExecutor(max_workers=jobs) as workers:
        pending = [workers.submit(compare, elf, app) for compare, elf in probes]
        for result in pending:
            yield result.result()


def comparisons_for(*, sdk, standalone):
    # Both profiles can issue the request. Processing the reply calls
    # function_E1, which is available only in the BR23 SDK link.
    challenge = (diff_lmp_slave.compare_local_challenge if sdk
                 else diff_lmp_slave.compare_pending_challenge)
    comparisons = (diff_link.compare, diff_input.compare, diff_bus.compare, diff_bus.compare_drivers,
                    diff_input_loop.compare, diff_input_loop.compare_switch,
                    diff_input_loop.compare_update_pause, diff_input_loop.compare_pending_usb,
                    diff_lighting.compare, diff_lighting.compare_output,
                    diff_lighting.compare_transfers, diff_kernel.compare,
                    diff_kernel.compare_scheduler, diff_kernel.compare_send_stack,
                    diff_kernel.compare_queues, diff_printf.compare,
                    diff_kernel.compare_mutex, diff_memory.compare, diff_memory.compare_stacks,
                    diff_context.compare, diff_context.compare_blocking, diff_memory.compare_heap,
                    diff_memory.compare_faults,
                    diff_tasks.compare, diff_tasks.compare_messages, diff_tasks.compare_connect,
                    diff_event.compare, diff_event.compare_keys, diff_event.compare_service,
                    diff_p33.compare, diff_p33.compare_regulator, diff_idle.compare, diff_idle.compare_startup,
                    diff_sleep.compare, diff_sleep.compare_clients, diff_sleep_timer.compare,
                    diff_sleep_clock.compare, diff_sleep_clock.compare_sources,
                    diff_sleep_clock.compare_requests,
                    diff_sleep_timer.compare_interrupts, diff_sleep.compare_peripherals,
                    diff_flash.compare, diff_flash.compare_standby, diff_timers.compare,
                    diff_timers.compare_tasks, diff_timers.compare_clock, diff_charge.compare,
                    diff_wakeup.compare, diff_wakeup.compare_charger, diff_wakeup.compare_routing,
                    diff_usb.compare, diff_usb.compare_control,
                    diff_setup.compare, diff_setup.compare_standard, diff_setup.compare_config,
                    diff_mass.compare, diff_mass.compare_media, diff_scsi.compare,
                    diff_usb_events.compare_media, diff_usb_events.compare,
                    diff_usb_irq.compare, diff_usb_irq.compare_setup,
                    diff_usb_irq.compare_enumeration, diff_usb_irq.compare_port, diff_endpoint.compare,
                    diff_endpoint.compare_xinput, diff_endpoint.compare_xinput_ack, diff_hid.compare,
                    diff_hid.compare_reports, diff_hid.compare_features, diff_power_cycle.compare,
                    diff_power_cycle.compare_sleep_entry, diff_power_cycle.compare_wake_time,
                    diff_power_cycle.compare_scheduled,
                    diff_power_cycle.compare_off, diff_power_cycle.compare_shutdown,
                    diff_power_cycle.compare_power_down, diff_board_io.compare,
                    diff_input.compare_gamepad, diff_records.compare, diff_records.compare_short_reads,
                    diff_profiles.compare,
                    diff_profiles.compare_history, diff_profiles.compare_settings,
                    diff_profiles.compare_peer_fallback, diff_stick.compare,
                    diff_battery.compare,
                    diff_rumble.compare, diff_rumble.compare_requests,
                    diff_rumble.compare_ticks, diff_rumble.compare_tick_order,
                    diff_rumble.compare_bands, diff_rumble.compare_packets,
                    diff_power_cycle.compare_settings, diff_charge.compare_start,
                    diff_clock.compare, diff_clock.compare_switch,
                    diff_adc.compare, diff_adc.compare_trim, diff_adc.compare_scan,
                    diff_user_config.compare, diff_user_config.compare_boot, diff_user_task.compare,
                    diff_application.compare,
                    diff_application.compare_controller_events, diff_application.compare_boot,
                    diff_dongle.compare, diff_dongle.compare_boot, diff_hci_host.compare,
                    diff_mapping.compare,
                    diff_flashplay.compare, diff_flashplay.compare_heap, diff_track.compare, diff_track.compare_actions,
                    diff_axis.compare, diff_follow.compare, diff_contacts.compare,
                    diff_controls.compare, diff_controls.compare_easing,
                    diff_controls.compare_directions,
                    diff_controls.compare_motion, diff_controls.compare_tick,
                    diff_controls.compare_output, diff_controls.compare_frame,
                    diff_gamepad.compare_reports, diff_gamepad.compare,
                    diff_runtime.compare, diff_reset.compare, diff_reset.compare_rom,
                    diff_startup.compare, diff_boot.compare_flash,
                    diff_boot.compare, diff_boot.compare_directory, diff_boot.compare_services,
                    diff_board_start.compare,
                    diff_device.compare, diff_storage.compare, diff_storage.compare_addresses,
                    diff_vfs.compare, diff_vfs.compare_names, diff_vfs.compare_records,
                    diff_vfs.compare_write, diff_vfs.compare_release,
                    diff_storage.compare_config, diff_nor.compare, diff_nor.compare_cache,
                    diff_nor.compare_port, diff_nor.compare_program, diff_vm.compare,
                    diff_vm.compare_writes, diff_vm.compare_bus, diff_update.compare,
                    diff_update.compare_worker, diff_bluetooth.compare,
                    diff_buffer.compare, diff_buffer.compare_bulk, diff_buffer.compare_packets,
                    diff_bluetooth.compare_format,
                    diff_baseband.compare, diff_baseband.compare_lmp, diff_hci.compare,
                    diff_channels.compare, diff_sdp.compare, diff_signaling.compare,
                    diff_switch_report.compare, diff_switch_report.compare_mcu,
                    diff_switch_report.compare_handoff, diff_switch_report.compare_requests,
                    diff_switch_report.compare_service_requests,
                    diff_subcommand.compare, diff_subcommand.compare_acknowledge,
                    diff_bt_main.compare,
                    diff_att.compare, diff_gatt.compare, diff_gatt.compare_reads, diff_gatt.compare_writes,
                    diff_serial.compare, diff_serial.compare_download,
                    diff_host.compare, diff_host.compare_inbox, diff_host.compare_acl,
                    diff_host.compare_headers,
                    diff_host_init.compare, diff_host_init.compare_restart,
                    diff_workers.compare, diff_hci.compare_transport, diff_bluetooth.compare_bytes,
                    diff_bluetooth.compare_words,
                    diff_access_code.compare, diff_activity.compare, diff_activity.compare_schedule, diff_activity.compare_idle,
                    diff_baseband_commands.compare, diff_baseband_commands.compare_settings,
                    diff_baseband_commands.compare_bounds,
                    diff_sniff_window.compare,
                    diff_sniff_schedule.compare, diff_sniff_schedule.compare_cycle,
                    diff_sniff_schedule.compare_pair, diff_sniff_schedule.compare_wrap,
                    diff_sniff_schedule.compare_peer, diff_sniff_schedule.compare_counterproposal,
                    diff_sniff.compare, diff_sniff.compare_requests, diff_sniff.compare_policy,
                    diff_classic_acl.compare, diff_classic_acl.compare_sdp,
                    diff_baseband.compare_acl, diff_classic_clock.compare,
                    diff_classic_clock.compare_irq, diff_classic_clock.compare_supervision,
                    diff_classic_faults.compare,
                    diff_voice.compare, diff_voice.compare_links,
                    diff_voice.compare_packets, diff_voice.compare_schedule,
                    diff_tws.compare_keys, diff_tws.compare_sbc, diff_tws.compare_link,
                    diff_tws.compare_power, diff_tws.compare_media, diff_tws.compare_lmp,
                    diff_tws_data.compare_requests, diff_tws_data.compare_recovery,
                    diff_tws_data.compare_receive, diff_tws_data.compare_completion,
                    *TWS_QUEUE_TESTS,
                    diff_classic_sleep.compare, diff_classic_start.compare, diff_controller_task.compare,
                    diff_link_control.compare, diff_link_control.compare_requests,
                    diff_link_control.compare_commands,
                    diff_lmp_release.compare, diff_lmp_release.compare_pending,
                    diff_lmp_release.compare_timeout,
                    diff_lmp_role.compare, diff_lmp_role.compare_timeout,
                    diff_lmp_event.compare, diff_lmp_event.compare_completion,
                    diff_lmp_event.compare_page,
                    diff_lmp_event.compare_voice, diff_lmp_event.compare_switch,
                    diff_lmp_cipher.compare, diff_lmp_pair.compare,
                    diff_lmp_master.compare, diff_lmp_master.compare_switch,
                    diff_lmp_master.compare_switch_status, diff_lmp_master.compare_stop_reply,
                    diff_lmp_receive.compare, diff_lmp_receive.compare_extended,
                    diff_lmp_receive.compare_feature_handoff, diff_lmp_receive.compare_test_control,
                    diff_lmp_receive.compare_vendor, diff_lmp_receive.compare_power_step,
                    diff_lmp_receive.compare_name, diff_lmp_receive.compare_name_completion,
                    diff_lmp_receive.compare_roles, diff_lmp_receive.compare_replies,
                    diff_lmp_receive.compare_outgoing, diff_lmp_receive.compare_limits,
                    diff_lmp_receive.compare_host_request, diff_lmp_receive.compare_switch_conflict,
                    diff_lmp_voice.compare, diff_lmp_voice.compare_parameters,
                    diff_lmp_voice.compare_local, diff_lmp_voice.compare_incoming,
                    diff_lmp_voice.compare_counteroffer, diff_lmp_voice.compare_remove,
                    diff_lmp_slave.compare, challenge,
                    diff_lmp_slave.compare_roles, diff_lmp_slave.compare_switch,
                    diff_lmp_slave.compare_establishment, diff_lmp_slave.compare_connected,
                    diff_acl_receive.compare, diff_acl_receive.compare_queue,
                    diff_acl_receive.compare_audio,
                    diff_inquiry.compare, diff_discovery.compare, diff_discovery.compare_reset,
                    diff_discovery.compare_scan, diff_discovery.compare_scan_pause, diff_discovery.compare_page,
                    diff_discovery_rx.compare, diff_discovery_rx.compare_scan,
                    diff_classic_irq.compare, diff_classic_irq.compare_inquiry,
                    diff_classic_irq.compare_extended, diff_classic_irq.compare_scan,
                    diff_classic_irq.compare_page, diff_classic_irq.compare_search,
                    diff_classic_irq.compare_timeouts, diff_classic_irq.compare_roles,
                    diff_classic_irq.compare_acl, diff_classic_irq.compare_test,
                    diff_classic_irq.compare_test_control,
                    diff_exchange.compare, diff_exchange.compare_link_control,
                    diff_exchange.compare_receive, diff_exchange.compare_coexistence,
                    diff_afh.compare, diff_afh.compare_sync,
                    diff_le.compare_radio, diff_le.compare_queue,
                    diff_le.compare_tx, diff_le.compare_tx_dma, diff_le.compare_link,
                    diff_le.compare_receive, diff_ccm.compare, diff_ccm.compare_block,
                    diff_aes128.compare, diff_smp.compare, diff_le_acl.compare, diff_hci.compare_controller,
                    diff_hci.compare_controller_mail, diff_hci.compare_mail_retry,
                    diff_hci.compare_dispatch, diff_le.compare_events,
                    diff_le.compare_config, diff_le.compare_commands, diff_radio.compare,
                    diff_radio_test.compare, diff_radio_test.compare_fcc, diff_radio_link.compare, diff_radio_link.compare_open,
                    diff_radio_tx.compare, diff_radio_tx.compare_control, diff_radio_tx.compare_rejected,
                    diff_radio_rx.compare, diff_radio_rx.compare_status,
                    diff_radio_rx.compare_power, diff_radio_rx.compare_pending,
                    diff_radio_switch.compare, diff_radio_switch.compare_timing,
                    diff_random_page.compare,
                    diff_radio_pll.compare, diff_radio_pll.compare_analog,
                    diff_radio_pll.compare_scan, diff_radio_pll.compare_start, diff_radio_measure.compare,
                    diff_le.compare_timing,
                    diff_le.compare_slots, diff_le.compare_control,
                    diff_le.compare_routing, diff_le.compare_sleep_clock, diff_le_sleep.compare,
                    diff_le_adv.compare, diff_le_adv.compare_commands, diff_le_adv.compare_timeout,
                    diff_le_link.compare, diff_le_link.compare_requests,
                    diff_le_procedure.compare, diff_le_procedure.compare_commands, diff_le_procedure.compare_queue,
                    diff_le_procedure.compare_faults,
                    diff_le_packet.compare, diff_le_packet.compare_calibration,
                    diff_le_packet.compare_updates, diff_le_packet.compare_invalid,
                    diff_le_schedule.compare_sniff, diff_le_schedule.compare,
                    diff_le_schedule.compare_events, diff_le_schedule.compare_deadline,
                    diff_le_rx.compare, diff_le_rx.compare_irq, diff_le_rx.compare_delivery,
                    diff_le_worker.compare, diff_le_worker.compare_tx, diff_le_worker.compare_reset,
                    diff_le_worker.compare_messages)
    if sdk:
        comparisons += (diff_bluetooth.compare_pairing, diff_bluetooth.compare_curve,
                        diff_bluetooth.compare_classic, diff_bluetooth.compare_bigint,
                        diff_lmp_cipher.compare_sdk, diff_lmp_pair.compare_key,
                        diff_lmp_pair.compare_checks, diff_lmp_pair.compare_numbers,
                        diff_lmp_pair.compare_responder, diff_lmp_pair.compare_passkey_reply,
                        diff_lmp_pair.compare_confirmation,
                        diff_lmp_pair.compare_fragment_owner, diff_lmp_association.compare,
                        diff_lmp_legacy.compare_key,
                        diff_lmp_legacy.compare_pin, diff_lmp_legacy.compare_failure,
                        diff_lmp_master.compare_mode, diff_lmp_slave.compare_key,
                        diff_lmp_slave.compare_pin, diff_lmp_slave.compare_host_request)
    if not GAMEPAD_STAGES.issubset(comparisons):
        raise ValueError("Missing gamepad stage comparison")
    if standalone:
        comparisons = tuple(test for test in comparisons if test not in GAMEPAD_STAGES)
    return comparisons


def group_name(test):
    return f"{test.__module__}.{test.__name__}"


def run(elf, application, *, component=None, sdk=False, jobs=1):
    standalone = component is None
    if standalone != (elf.name == "application.elf") or (standalone and not sdk):
        raise ValueError("Standalone comparisons require application.elf and --sdk")
    report = elf.with_name("application-execution.json" if standalone else "execution.json")
    report.unlink(missing_ok=True)
    inputs = [elf] if standalone else [elf, component]
    digests = {path: hashlib.sha256(path.read_bytes()).hexdigest() for path in inputs}
    app = reference(application)
    visited = set()
    tws_queue = set()
    tws_groups = {}
    cases = 0
    comparisons = comparisons_for(sdk=sdk, standalone=standalone)
    probes = [(check, component if check in GAMEPAD_STAGES else elf) for check in comparisons]
    groups = {}
    results = compare_all(probes, app, jobs)
    stage_cases = 0
    for compare, (counts, offsets) in zip(comparisons, results, strict=True):
        print(compare.__module__, dict(counts), flush=True)
        group = group_name(compare)
        if group in groups:
            raise ValueError(f"Duplicate comparison {group}")
        groups[group] = sum(counts.values())
        if compare in GAMEPAD_STAGES:
            stage_cases += groups[group]
        cases += groups[group]
        if compare in TWS_QUEUE_TESTS:
            tws_groups[group] = groups[group]
            tws_queue.update(offsets)
        else:
            visited.update(offsets)
    size = len(app)
    cpu = Machine(app=app).cpu
    without_queue = visited | parallel_slots(cpu, visited)
    visited.update(tws_queue)
    extra = parallel_slots(cpu, visited)
    reached = visited | extra
    for path, digest in digests.items():
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise RuntimeError(f"{path} changed during the comparison")
    summary = dict(elf=elf.name, elf_sha256=digests[elf],
                   ordered_ram=os.getenv("SI_RAM_ORDER") == "1",
                   reference_sha256=hashlib.sha256(app).hexdigest(), groups=groups,
                   application_bytes=size, cases=cases, gamepad_stage_cases=stage_cases,
                   instruction_bytes=len(reached),
                   pc_bytes=len(visited), parallel_bytes=len(extra),
                   parallel_ranges=byte_ranges(extra), ranges=byte_ranges(reached))
    if len(tws_groups) != len(TWS_QUEUE_TESTS) or not without_queue <= reached:
        raise ValueError("Inconsistent TWS queue coverage")
    summary["isolated_tws_queue"] = dict(
        groups=tws_groups, cases=sum(tws_groups.values()),
        additional_bytes=len(reached - without_queue), ranges=byte_ranges(reached - without_queue),
        instruction_bytes_without_queue=len(without_queue),
    )
    if component is not None:
        summary.update(component=component.name, component_sha256=digests[component])
    if standalone:
        areas, _, _ = survey(app)
        summary["areas"] = coverage_by_area(areas, reached, extra)
        code = set().union(*areas.values())
        limits = classify(code, reached, reviewed_ranges(cpu))
        summary["execution_limits"] = limits
        mapped = len(code)
        summary["mapped_bytes"] = mapped
        print(f"Without the isolated TWS queue: {len(without_queue)}/{mapped} "
              f"({len(without_queue)/mapped:.2%})")
        print(f"Unvisited bytes: {limits['reviewed_bytes']} in documented paths, "
              f"{limits['other_bytes']} elsewhere")
        print(f"Standalone instruction coverage: {len(reached)}/{mapped} ({len(reached)/mapped:.2%}), "
              f"{mapped-len(reached)} unvisited bytes")
    report.write_text(json.dumps(summary, indent=2) + "\n")
    print(f"Trace PCs cover {len(visited)} bytes ({len(visited)/size:.2%}), "
          f"paired slots add {len(extra)} bytes")
    if standalone:
        print(f"Standalone: {len(groups)} groups on {elf}, no component probes")
    else:
        print(f"Gamepad stage probes: {stage_cases} cases on {component}, "
              f"{cases - stage_cases} other cases on {elf}")
    print(f"{cases} cases agree, {len(reached)}/{size} distinct factory instruction bytes visited "
          f"({len(reached) / size:.2%} of application)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("application", type=Path)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--component", type=Path,
                        help="component ELF with callable input and Flashplay stages")
    source.add_argument("--standalone", dest="component", action="store_const", const=None,
                        help="only run comparisons callable on the linked application")
    parser.add_argument("--sdk", action="store_true")
    parser.add_argument("-j", "--jobs", type=int, default=1, help="number of emulator processes")
    run(**vars(parser.parse_args()))
