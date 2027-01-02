"""Find the Soundbox drivers' RAM variables in their own ELF and debug info."""

ADC = {
    "slot": "cur_ch",
    "weak_level": "wvdd_lev",
    "result": "_adc_res",
    "scan": "adc_queue",
    "samples": "adc_samples",
}
BOOT = {
    "vm.alignment": "vm.align",
    "vm.start": "vm.vm_saddr",
    "map": "sfc",
    "trim": "trim_value",
    "address": "mac",
}
CHARGER = {
    "config": "data",
    "online": "charge_online_flag",
    "ready": "init_ok",
    "input_timer": "ldo5v_timer",
    "full_timer": "charge_timer_pre",
}
COUNTERS = {
    "control1": "chg_con1",
    "control2": "chg_con2",
    "wakeup": "chg_wkup",
    "input_state": "charge_flag",
    "off_samples": "ldo5v_detect.ldo5v_off_cnt",
    "keep_samples": "ldo5v_detect.ldo5v_in_err_cnt",
    "input_samples": "ldo5v_detect.ldo5v_in_normal_cnt",
    "full_samples": "charge_full_detect_pre.charge_full_cnt",
    "full_retry": "charge_full_detect_pre.charge_no_full_cnt",
}
POWER = {
    "clients": "group0.request_head",
    "clients.previous": "group0.request_head.prev",
    "client_duration": "group0.timeout",
    "system": "group1.request_head",
    "duration": "group1.timeout",
    "mode": "mode",
    "overhead": "Tcke",
    "preparation": "Tprp",
    "minimum": "reserve_time",
    "overhead_us": "recover_time_us",
    "suspended": "pending",
    "reset_on_wake": "fatal_error",
    "defer_sleep": "lock",
    "flags": "config",
    "off_mode": "keep_dacvdd",
    "delay_scale": "hw.delay_usec",
    "source": "hw.osc_type",
    "active_source": "hw.last_osc_type",
    "sleep_clock": "hw.default_osc_type",
    "shunt": "hw.btosc_disable",
    "weak_level": "hw.pd_wdvdd_lev",
    "saved": "hw.regs",
    "frequency": "hw.osc_hz",
    "oscillator_hz": "hw.btosc_hz",
    "startup_us": "hw.osc_delay_us",
    "stabilization": "hw.kstb0",
    "stabilization[4]": "hw.kstb4",
    "enter": "hw.powerdown_enter",
    "exit": "hw.powerdown_exit",
    "before_power_off": "hw.poweroff_enter",
    "power_off": "hw.soft_poweroff_enter",
}
# FreeRTOS stores the mutex holder in the tail slot and reuses the read cursor
# for the recursion depth. Look up offsets in queue.o's private type.
QUEUE = {
    "capacity": "uxLength",
    "count": "uxMessagesWaiting",
    "holder": "pcTail",
    "is_static": "ucStaticallyAllocated",
    "last_read": "u.pcReadFrom",
    "read_lock": "cRxLock",
    "receivers": "xTasksWaitingToReceive",
    "receivers.count": "xTasksWaitingToReceive.uxNumberOfItems",
    "recursion": "u.uxRecursiveCallCount",
    "senders": "xTasksWaitingToSend",
    "type": "ucQueueType",
    "write_lock": "cTxLock",
}
RF = {
    "ldo": "ldos",
    "bias": "hcs12v",
    "divider_21": "fdv21",
    "divider_40": "fdv40",
    "divider_50": "fdv50",
    "pll_parameter": "pll_para",
    "cycles_per_us": "delay_sys",
    "oscillator_offset": "osc_offset",
    "calibrated": "osc_offset_flag",
    "tx_rx_status": "rxtx_status",
    "bank_limit": "bta_pll_bank_limit",
    "first_bank": "bta_pll_bank_limit[31]",
    "pll": "pll_config_tab",
}


def driver_storage(symbol, path, objects):
    """Translate SI state names only for drivers replaced in this image."""
    if symbol == "app_state" and path == "sequence":
        return "start_app.app_msg_type", ""
    if symbol == "adc_state" and "adc_queue" in objects:
        member = path.split(".", 1)[0].split("[", 1)[0]
        rest = path[len(member):]
        if member == "scan":
            # The ninth slot is reserved for exclusive conversions.
            rest = rest.removeprefix(".slots").replace(".exclusive", "[8]")
            rest = rest.replace(".channel", ".ch").replace(".sum", ".value")
        return ADC[member], rest
    if symbol == "charger_state" and "charge_var" in objects:
        if path in CHARGER:
            return "charge_var", CHARGER[path]
        return COUNTERS[path], ""
    return symbol, path
