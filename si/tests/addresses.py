"""Addresses and field offsets by name, from the ELF of each image.

A test names what it means, at("controller_memory", "state.mode"), and every
Machine looks that up in the ELF of the image it runs. So the test holds for
an image that places its data elsewhere or gives a struct another field. The
number an Address has by itself is that of the factory image in a comparison
and that of the image under test otherwise.

Makefile.inc writes the types and variables of each ELF beside it as
<name>.layout.json, because reading the debug information takes seconds:

    python tests/addresses.py out/app.elf out/app.layout.json [toolbox.a]

Make also records the linked BR23 toolbox for calls whose ABI depends on LTO.

The variables of factory_state.py exist only in the factory image. An Address
within one of them means the same in both: a Machine finds each field of it
where the module that owns the state now has it.
"""

import json
import os
import re
import sys
from bisect import bisect_right
from functools import cache, cached_property
from hashlib import sha256
from operator import itemgetter
from pathlib import Path
from types import SimpleNamespace
from zlib import crc32

from elftools.dwarf.dwarf_expr import DWARFExprParser
from elftools.elf.elffile import ELFFile

from factory_state import VARIABLES
from sdk.soundbox import BOOT, POWER, QUEUE, RF, driver_storage

SCALARS = {"DW_TAG_base_type", "DW_TAG_enumeration_type"}
QUALIFIERS = {"DW_TAG_const_type", "DW_TAG_volatile_type", "DW_TAG_restrict_type"}
RECORDS = {"DW_TAG_structure_type", "DW_TAG_union_type"}
STEP = re.compile(r"\.?(\w+)|\[(\d+)\]")
# Bytes of a factory variable that this image has no use for are kept outside
# its memory, where a test sees that the factory code did not change them.
UNUSED = 0x4000000
UNUSED_SIZE = 0x4000


# si-reconstruction-v1 predates the identification of these JieLi symbols.
FACTORY_NAMES = {
    "ASCII_StrCmp": "device_name_compare",
    "CRC16": "crc16",
    "CurrentTCB": "running_tasks",
    "P33_CON_SET": "p33_update",
    "RF_mdm_init": "radio_modem_start",
    "__hw_nv_timer_get_pass_time": "sleep_timer_elapsed",
    "__hw_nv_timer_get_period": "sleep_timer_period",
    "__hw_nv_timer_is_runnig": "sleep_timer_active",
    "__start_app": "application_switch",
    "__tcnt_us": "sleep_timer_cycles",
    "__low_power_resume": "power_resume_clients",
    "__low_power_sys_resume": "power_resume",
    "low_power_hdl": "power",
    "low_power_on": "power_cancel_sleep",
    "__tus_cnt": "sleep_timer_usec",
    "adc_add_sample_ch": "adc_add",
    "adc_get_next_ch": "adc_next",
    "adc_get_value": "adc_sum",
    "adc_idle": "user_tick",
    "adc_isr": "adc_irq",
    "app_begin": "applications",
    "app_chip_set_osc_cap": "radio_defaults",
    "app_core_event_handler": "application_event",
    "app_core_msg_handler": "application_message",
    "app_task_init": "application_start",
    "bin_cfg": "config_regions",
    "boot_info_init": "boot_accept",
    "bt_osc_offset_set": "radio_adjust_offset",
    "btif_area_read": "address_read",
    "btif_area_write": "address_write",
    "btif_cfg": "addresses",
    "btif_eara_check_id": "address_accept",
    "cbuf_init": "event_queue_init",
    "cbuf_read": "event_dequeue",
    "cbuf_write": "event_enqueue",
    "charge_full_detect_pre": "charger_sample_full",
    "charge_init": "charger_start",
    "charge_wakeup_isr": "charger_full_wake",
    "chg_con0": "charger_control",
    "chg_reg_set": "charger_update",
    "clk_early_init": "clock_start",
    "clk_voltage_init": "clock_enable_scaling",
    "clock_dump": "clock_read_status",
    "dev_bulk_read": "device_read",
    "dev_bulk_write": "device_write",
    "dev_close": "device_close",
    "dev_ioctl": "device_control",
    "dev_open": "device_open",
    "device_node_begin": "devices",
    "device_node_end": "devices_end",
    "devices_init": "devices_start",
    "eTaskConfirmSleepModeStatus": "idle_state",
    "exception_irq_handler": "fault_entry",
    "fclose": "file_close",
    "fget_attrs": "file_attributes",
    "fopen": "file_open",
    "fseek": "file_seek",
    "fwrite": "file_write",
    "get_bt_osc_offset_flag": "radio_calibrated",
    "get_bta_pll_bank": "radio_pll_bank",
    "gpio_set_die": "gpio_digital",
    "gpio_set_pull_down": "gpio_pulldown",
    "gpio_set_pull_up": "gpio_pullup",
    "head": "active_apps",
    "highCurrentTCB": "selected_tasks",
    "lbuf_alloc": "buffer_alloc",
    "lbuf_dump": "buffer_inspect",
    "lbuf_free": "buffer_release",
    "lbuf_free_check": "buffer_check",
    "lbuf_free_space": "buffer_largest",
    "lbuf_init": "buffer_init",
    "lbuf_pop": "buffer_pop",
    "lbuf_push": "buffer_push",
    "lbuf_real_size": "buffer_size",
    "lbuf_realloc": "buffer_shrink",
    "ldo5v_detect": "charger_sample_input",
    "list_link_tail": "list_add_tail",
    "local_irq_disable": "interrupt_lock",
    "local_irq_enable": "interrupt_unlock",
    "lp_target_begin": "targets",
    "lp_target_end": "idle_targets_end",
    "memory_init.init": "memory_ready",
    "mmu_tlb": "mmu_table",
    "mount": "file_mount",
    "musb_read_usb": "usb_read",
    "musb_write_index": "usb_select",
    "musb_write_usb": "usb_write",
    "norflash_ioctl": "flash_control",
    "norflash_open": "flash_open",
    "norflash_read": "flash_read_at",
    "norflash_write": "flash_write_at",
    "os_current_task": "task_current_name",
    "os_mutex_create": "mutex_create",
    "os_mutex_pend": "mutex_lock",
    "os_mutex_post": "mutex_unlock",
    "os_sem_create": "semaphore_create",
    "os_sem_pend": "semaphore_wait",
    "os_sem_post": "semaphore_post",
    "os_task_create": "task_spawn",
    "os_task_del": "task_delete",
    "os_taskq_del_type": "task_cancel",
    "os_taskq_post_msg": "task_post_user",
    "os_taskq_post_type": "task_post",
    "os_time_dly": "task_delay",
    "p33_and_1byte": "p33_and",
    "p33_buf": "p33_transfer",
    "p33_or_1byte": "p33_or",
    "p33_rx_1byte": "p33_read",
    "p33_soft_reset": "p33_reset",
    "p33_tx_1byte": "p33_write",
    "physics_mem": "page_pool",
    "port_wkup_irq_fun": "bus_port_irq",
    "br23_set_regulator_mode": "regulator_select",
    "power_wakeup_exit": "wake_sources",
    "power_wakeup_index_enable": "wake_enable",
    "prvAddCurrentTaskToDelayedList": "delay_current",
    "prvDeleteTCB": "task_release",
    "prvGetExpectedIdleTime": "idle_ticks",
    "prvIsQueueEmpty": "queue_empty",
    "prvResetNextTaskUnblockTime": "update_deadline",
    "prvUnlockQueue": "queue_unlock",
    "pvPortMalloc": "heap_allocate",
    "pvPortVMallocStack": "stack_allocate",
    "pxPortInitialiseStack": "stack_prepare",
    "pxDelayedTaskList": "delayed_tasks",
    "pxOverflowDelayedTaskList": "overflow_tasks",
    "pxReadyTasksLists": "ready_lists",
    "read_bt_osc_internal": "radio_read_trim",
    "register_sys_event_handler": "event_register",
    "request_irq": "interrupt_register",
    "rf": "radio_config",
    "rtc_port_pr_die": "rtc_digital",
    "rtc_port_pr_in": "rtc_input",
    "rtc_port_pr_pd": "rtc_pulldown_disable",
    "rtc_port_pr_pu": "rtc_pullup",
    "rtc_port_pr_read": "buttons_trigger",
    "sdfile_cpu_addr2flash_addr": "file_flash_offset",
    "sfc_erase": "flash_erase",
    "sfc_read": "flash_read",
    "sfc_write": "flash_write",
    "spi_clear_pending": "spi_ack",
    "spi_dma_set_addr_for_isr": "spi_dma",
    "spi_get_info_id": "spi_index",
    "spi_get_info_port": "spi_group",
    "spi_get_info_role": "spi_role",
    "spi_get_pending": "spi_pending",
    "spi_io_port_init": "spi_pin",
    "spi_set_baud": "spi_set_rate",
    "spi_set_ie": "spi_interrupt",
    "stack_magic": "__irq_stack_guard",
    "stack_magic0": "__irq_stack_upper_guard",
    "sub_wakeup_isr": "charger_input_wake",
    "sys_timer_init": "timer_clock_start",
    "syscfg_bin_check_id": "config_accept",
    "syscfg_bin_group_read": "config_read_index",
    "syscfg_bin_read": "config_read",
    "syscfg_btif_init": "address_start",
    "syscfg_file_init": "config_start",
    "syscfg_read": "records_read",
    "syscfg_tools_init": "records_start",
    "syscfg_write": "records_write",
    "task_create": "task_launch",
    "task_kill": "task_terminate",
    "tws_sync_channel_begin": "tws_channels",
    "ucPortCountLeadingZeros": "leading_zeros",
    "usb0_g_isr": "usb_irq",
    "usb_clr_intr_rxe": "usb_disable_rx",
    "usb_clr_intr_txe": "usb_disable_tx",
    "usb_ep0_ClrRxPktRdy": "usb_ack_data",
    "usb_ep0_RxPktEnd": "usb_ack_status",
    "usb_ep0_Set_Stall": "usb_stall",
    "usb_ep0_TxPktEnd": "usb_send_status",
    "usb_g_ep_read": "usb_read_packet",
    "usb_g_ep_write": "usb_send",
    "usb_get_dma_raddr": "usb_take_rx",
    "usb_read_csr0": "usb_control_status",
    "usb_read_ep0": "usb_control_read",
    "usb_set_dma_raddr": "usb_assign_rx",
    "usb_set_intr_rxe": "usb_enable_rx",
    "usb_set_intr_txe": "usb_enable_tx",
    "usb_write_csr0": "usb_control_write",
    "usb_write_intr_usbe": "usb_enable_events",
    "usr_timer_del": "timer_high_cancel",
    "uxCurrentNumberOfTasks": "task_count",
    "uxDeletedTasksWaitingCleanUp": "deleted_count",
    "uxListRemove": "list_remove",
    "uxPendedTicks": "deferred_ticks",
    "uxQueueMessagesWaiting": "queue_count",
    "uxSchedulerSuspended": "suspend_depth",
    "uxTaskNumber": "task_sequence",
    "uxTaskStack": "stack_base",
    "uxTopReadyPriority": "ready_mask",
    "vListInitialise": "list_init",
    "vListInsert": "list_insert",
    "vListInsertEnd": "list_append",
    "vPortFree": "heap_release",
    "vPortVFreeStack": "stack_release",
    "vQueueDelete": "queue_destroy",
    "vTaskPlaceOnEventList": "scheduler_wait",
    "vTaskSetTimeOutState": "timeout_start",
    "vTaskStartScheduler": "scheduler_start",
    "vTaskStepTick": "idle_advance",
    "vTaskSuspendAll": "scheduler_suspend",
    "vfree_": "mmu_unmap",
    "vmalloc_": "mmu_map",
    "wdt_clear": "watchdog_feed",
    "xDelayedTaskList1": "delay_bank_a",
    "xDelayedTaskList2": "delay_bank_b",
    "xGetExpectedIdleTime": "idle_sleep_ticks",
    "xIdleTaskHandle": "idle_task",
    "xNextTaskUnblockTime": "next_deadline",
    "xNumOfOverflows": "tick_wraps",
    "xPendingReadyList": "pending_ready",
    "xPortStartScheduler": "context_start",
    "xQueueGenericCreateStatic": "queue_init",
    "xQueueGenericReceive": "queue_receive",
    "xQueueGenericSend": "queue_send",
    "xQueueGenericSendFromISR": "queue_send_irq",
    "xQueueReceiveFromISR": "queue_receive_irq",
    "xSchedulerRunning": "scheduler_running",
    "xSuspendedTaskList": "suspended_tasks",
    "xTaskCheckForTimeOut": "timeout_expired",
    "xTaskCreate": "task_create",
    "xTaskGetCurrentTaskHandle": "task_current",
    "xTaskGetHandle": "task_find",
    "xTaskIncrementTick": "scheduler_tick",
    "xTaskRemoveFromEventList": "scheduler_wake",
    "xTaskResumeAll": "scheduler_resume",
    "xTaskSwitchContext": "scheduler_select",
    "xTasksWaitingTermination": "terminated_tasks",
    "xTickCount": "scheduler_ticks",
    "xYieldPending": "yield_pending",
    "zalloc": "heap_zero",
}


class Types:
    """The named types and the variables of an ELF, without its debug format."""

    def __init__(self, elf):
        self.records = {}
        self.variables = {}
        self.locks = {}
        self.seen = {}
        # The linker has already applied the relocations it keeps.
        for unit in elf.get_dwarf_info(relocate_dwarf_sections=False).iter_CUs():
            for entry in unit.get_top_DIE().iter_children():
                name = self.name(entry)
                if name is None:
                    continue
                if entry.tag == "DW_TAG_variable" and "DW_AT_type" in entry.attributes:
                    # Both SDK files call their private lock mutex. Its ELF
                    # suffix depends on link order, its source file does not.
                    if name == "mutex" and "DW_AT_location" in entry.attributes:
                        source = Path(self.name(unit.get_top_DIE())).name
                        owner = {"app_core.c": "app_lock", "crc16.c": "crc_lock"}.get(source)
                        if owner:
                            expr = entry.attributes["DW_AT_location"].value
                            op, = DWARFExprParser(unit.structs).parse_expr(expr)
                            if op.op_name != "DW_OP_addr":
                                raise ValueError(f"Expected a static lock in {source}")
                            self.locks[owner] = op.args[0]
                            name = owner
                    self.variables.setdefault(name, self.type_of(entry))
                elif entry.tag == "DW_TAG_typedef" or entry.tag in RECORDS:
                    self.describe(entry)

    @staticmethod
    def name(entry):
        name = entry.attributes.get("DW_AT_name")
        return name and name.value.decode()

    def type_of(self, entry):
        if "DW_AT_type" not in entry.attributes:
            return [0]
        return self.describe(entry.get_DIE_from_attribute("DW_AT_type"))

    def describe(self, entry, alias=None):
        """A type as [size], [size, count, element] for an array or
        [size, record name]."""
        key = entry.offset, alias
        if key not in self.seen:
            self.seen[key] = self.read(entry, alias)
        return self.seen[key]

    def read(self, entry, alias):
        size = entry.attributes.get("DW_AT_byte_size")
        size = size.value if size else 0
        if entry.tag in SCALARS:
            return [size]
        if entry.tag == "DW_TAG_pointer_type":
            return [4]
        if entry.tag in QUALIFIERS:
            return self.type_of(entry)
        if entry.tag == "DW_TAG_typedef":
            if "DW_AT_type" not in entry.attributes:
                return [0]
            target = entry.get_DIE_from_attribute("DW_AT_type")
            described = self.describe(target, self.name(entry))
            if target.tag in RECORDS and len(described) == 2:
                self.records.setdefault(self.name(entry), self.records[described[1]])
            return described
        if entry.tag == "DW_TAG_array_type":
            element = self.type_of(entry)
            for bound in reversed(list(entry.iter_children())):
                count = bound.attributes.get("DW_AT_count")
                upper = bound.attributes.get("DW_AT_upper_bound")
                count = count.value if count else upper.value + 1 if upper else 0
                element = [element[0] * count, count, element]
            return element
        if entry.tag in RECORDS and "DW_AT_declaration" not in entry.attributes:
            return self.record(entry, size, self.name(entry) or alias or "")
        return [size]

    def record(self, entry, size, name):
        members = {}
        for member in entry.iter_children():
            if member.tag != "DW_TAG_member":
                continue
            offset = member.attributes.get("DW_AT_data_member_location")
            offset = offset.value if offset else 0
            kind = self.type_of(member)
            if self.name(member):
                members[self.name(member)] = [offset, kind]
            else:  # The members of an anonymous union are those of its parent.
                for inner, (start, described) in self.records[kind[1]]["members"].items():
                    members[inner] = [offset + start, described]
        content = dict(size=size, members=members)
        # Files may give their own private records the same name. A record
        # without a name, or with a taken one, is known by its content too.
        if not name or self.records.get(name, content) != content:
            name += f"<{crc32(json.dumps(content).encode()):08x}>"
        self.records[name] = content
        return [size, name]


class Image:
    """The symbols, types and variables of one ELF."""

    def __init__(self, path):
        self.path = Path(path)
        self.resolved = {}
        self.located = {}

    @cached_property
    def entries(self):
        """Symbols and unambiguous RAM objects, including file-local state."""
        symbols, objects = {}, {}
        with self.path.open("rb") as stream:
            for symbol in ELFFile(stream).get_section_by_name(".symtab").iter_symbols():
                if not symbol.name or symbol["st_shndx"] == "SHN_UNDEF":
                    continue
                start = symbols[symbol.name] = symbol["st_value"]
                if start < 0x30000 and symbol["st_info"]["type"] == "STT_OBJECT":
                    objects[symbol.name] = ((start, symbol["st_size"])
                                            if symbol.name not in objects else None)
        if self.is_reference:
            # Translate simultaneously. The tag calls xTaskCreate task_create.
            symbols.update({name: symbols[old] for name, old in FACTORY_NAMES.items()})
            for current, original in FACTORY_NAMES.items():
                # RAM comparisons walk objects by name. Give each range one
                # name so the loader checks its size and initial bytes once.
                if original in objects:
                    objects[current] = objects.pop(original)
        elif "mutex" in objects:
            for label, address in self.layout["locks"].items():
                original, = (k for k, obj in objects.items() if obj and obj[0] == address)
                objects[label] = objects.pop(original)
                symbols[label] = symbols.pop(original)
        return symbols, {k: v for k, v in objects.items() if v}

    @property
    def symbols(self):
        return self.entries[0]

    @property
    def objects(self):
        return self.entries[1]

    @cached_property
    def object_ranges(self):
        return sorted((start, start + length, name)
                      for name, (start, length) in self.objects.items())

    def object_at(self, address):
        """The object and byte offset of a pointer into RAM."""
        index = bisect_right(self.object_ranges, address, key=itemgetter(0)) - 1
        if index >= 0:
            start, end, name = self.object_ranges[index]
            if address < end:
                return name, address - start
        return None

    @cached_property
    def layout(self):
        path = self.path.with_suffix(".layout.json")
        layout = json.loads(path.read_text())
        if layout.get("elf_sha256") != sha256(self.path.read_bytes()).hexdigest():
            raise ValueError(f"{path} does not match {self.path}. Run make check or make diff to rebuild it.")
        if self.is_reference:
            # A discarded AC63 object also describes rf. The factory table
            # is the variable named radio_config in the tagged ELF.
            records = layout["records"]
            records["device_operations"] = records["DeviceOps"]
            records["lp_target"] = records["IdleTarget"]
            variables = layout["variables"]
            for current, original in FACTORY_NAMES.items():
                if original in variables:
                    variables[current] = variables[original]
        return layout

    @cached_property
    def is_reference(self):
        return str(self.path) == os.environ.get("SI_REFERENCE_ELF")

    @cached_property
    def places(self):
        """Where the pieces of each factory variable are in this image, as
        (offset, size, address) in the order of the factory layout."""
        places, spare = {}, UNUSED
        for name, variable in VARIABLES.items():
            pieces, end = [], 0
            for offset, length, place in sorted(variable.fields.values(), key=itemgetter(0)):
                if place is None or offset < end:  # Two fields can share memory.
                    continue
                if offset > end:
                    pieces.append((end, offset - end, spare + end))
                pieces.append((offset, length, self.address(*place)))
                end = offset + length
            if end < variable.size:
                pieces.append((end, variable.size - end, spare + end))
            places[name] = pieces
            spare += variable.size
        return places

    def locate(self, name, path):
        """The field of a factory variable that a path starts with, or None
        for the whole variable, and the offset that the rest of it adds."""
        key = name, path
        if key not in self.located:
            variable = VARIABLES[name]
            path = path.removeprefix(variable.member)
            step = STEP.match(path)
            if step:
                field = variable.fields[step[1]]
                symbol, place = field.place
                nested = self.address(symbol, place + path[step.end():])
                self.located[key] = field, nested - self.address(symbol, place)
            else:
                self.located[key] = None, 0
        return self.located[key]

    def spans(self, address, size):
        """The memory of this image that an Address and a size stand for, as
        (address, size) pairs."""
        if self.is_reference or address.symbol not in VARIABLES:
            yield address.within(self), size
            return
        field, start = self.locate(address.symbol, address.path)
        start += address.offset
        if field:
            # Of two fields that shared memory, the test means this one.
            if 0 <= start and start + size <= field.size:
                yield self.address(*field.place) + start, size
                return
            start += field.offset
        # Neighbouring objects can move independently of the split state.
        if start < 0 or start + size > VARIABLES[address.symbol].size:
            raise ValueError(f"Range outside {address.symbol}: {start} + {size}")
        for offset, length, place in self.places[address.symbol]:
            skipped = start - offset
            if 0 <= skipped < length and size:
                taken = min(size, length - skipped)
                yield place + skipped, taken
                start += taken
                size -= taken

    def blank(self, address, data):
        """The data that was read at an Address, with zeros for the fields that
        only the factory image has. They are not compared."""
        if type(address) is not Address or address.symbol not in VARIABLES:
            return data
        variable = VARIABLES[address.symbol]
        if self.is_reference:
            start = address.within(self) - variable.address
        else:
            # The fields of this image are elsewhere, so ask for the factory's place.
            field, start = self.locate(address.symbol, address.path)
            start += address.offset + (field.offset if field else 0)
        for field in variable.fields.values():
            if field.place is None:
                first = max(field.offset - start, 0)
                last = min(field.offset + field.size - start, len(data))
                if first < last:
                    data = data[:first] + bytes(last - first) + data[last:]
        return data

    @cached_property
    def moves(self):
        """Corresponding objects in the two ELFs, indexed in both directions.
        A pointer may name a field or an element inside an object."""
        ranges = []
        if not self.is_reference:
            for name, variable in VARIABLES.items():
                for offset, length, place in self.places[name]:
                    ranges.append((variable.address + offset, length, place))
            if "SI_REFERENCE_ELF" in os.environ:
                original = reference_image().objects
                for name, (start, size) in self.objects.items():
                    if name in original and original[name][1] == size:
                        ranges.append((original[name][0], size, start))
        return (sorted(ranges), sorted((b, n, a) for a, n, b in ranges))

    @staticmethod
    def translate(address, ranges):
        address = int(address)
        alias = address & 0x2000000
        value = address - alias
        index = bisect_right(ranges, value, key=itemgetter(0)) - 1
        if index >= 0:
            start, length, target = ranges[index]
            if value < start + length:
                return target + value - start + alias
        return address

    def origin(self, address):
        """Where the factory image has the state that is at address here."""
        return self.translate(address, self.moves[1])

    def moved(self, address):
        """Where a factory pointer to state points in this image."""
        return self.translate(address, self.moves[0])

    def follow(self, kind, path):
        """The offset and the type of what path names within a type."""
        offset = position = 0
        for step in STEP.finditer(path):
            if step.start() != position:
                break
            position = step.end()
            member, index = step.groups()
            if member:
                start, kind = self.layout["records"][kind[1]]["members"][member]
                offset += start
            else:
                if len(kind) != 3 or int(index) >= max(kind[1], 1):
                    raise IndexError(f"{path} is outside its array in {self.path.name}")
                kind = kind[2]
                offset += int(index) * kind[0]
        if position != len(path):
            raise ValueError(f"Not a path of fields: {path}")
        return offset, kind

    def storage(self, symbol, path):
        """The actual variable and field in this build of the SDK."""
        if symbol == "power":
            return "low_power_hdl", path if self.is_reference else POWER.get(path, path)
        if symbol == "physics_mem" and path and not self.is_reference:
            return symbol, {"begin": "start", "used": "used_pages"}.get(path, path)
        if path and symbol == "boot_info" and self.layout["variables"][symbol][1] == "_boot_info":
            return symbol, BOOT.get(path, path)
        if path and symbol == "rf" and self.layout["variables"][symbol][1].startswith("common_rf_param"):
            return symbol, RF.get(path, path)
        if path and symbol not in self.symbols and not self.is_reference:
            return driver_storage(symbol, path, self.objects)
        return symbol, path

    def address(self, symbol, path=""):
        """The address of a symbol, or of a field within that variable."""
        key = symbol, path
        if key not in self.resolved:
            symbol, path = self.storage(symbol, path)
            if symbol not in self.symbols:
                raise KeyError(f"No symbol {symbol} in {self.path}")
            offset = self.follow(self.layout["variables"][symbol], path)[0] if path else 0
            self.resolved[key] = self.symbols[symbol] + offset
        return self.resolved[key]

    def record_path(self, name):
        record, _, path = name.partition(".")
        if record == "PowerState" and not self.is_reference:
            return "power_hdl", POWER.get(path, path)
        if record == "PagePool" and not self.is_reference:
            return "_PHY_MEM", path
        if record == "Queue" and not self.is_reference:
            return "QueueDefinition", QUEUE[path] if path else ""
        return record, path

    @cache
    def field(self, name):
        """The offset of "Record.field"."""
        record, path = self.record_path(name)
        if any(other.startswith(record + "<") for other in self.layout["records"]):
            raise KeyError(f"Several files have a {record} of their own")
        return self.follow([0, record], path)[0]

    @cache
    def size(self, name):
        """The size of "Record", of "Record.field" or of a variable."""
        record, path = self.record_path(name)
        records, variables = self.layout["records"], self.layout["variables"]
        kind = [records[record]["size"], record] if record in records else variables[record]
        return self.follow(kind, path)[1][0]


@cache
def image(path):
    return Image(path)


def reference_image():
    """The factory image, with the names that the tag si-reconstruction-v1
    gives to its code and data."""
    return image(os.environ["SI_REFERENCE_ELF"])


def default_image():
    return image(os.environ.get("SI_REFERENCE_ELF") or os.environ["SI_ELF"])


class Address(int):
    """An address that remembers its name. Adding a number keeps the name, and
    a Machine resolves it in its own image."""

    def __new__(cls, symbol, path="", offset=0):
        named = SimpleNamespace(symbol=symbol, path=path, offset=offset)
        address = super().__new__(cls, cls.within(named, default_image()))
        address.symbol, address.path, address.offset = symbol, path, offset
        return address

    def within(self, image):
        if self.symbol in VARIABLES and not image.is_reference:
            return next(image.spans(self, 1))[0]
        return image.address(self.symbol, self.path) + self.offset

    def __add__(self, other):
        if isinstance(other, Address):
            return NotImplemented
        return Address(self.symbol, self.path, self.offset + other)

    __radd__ = __add__

    def __sub__(self, other):
        if isinstance(other, Address):
            return int(self) - int(other)
        return Address(self.symbol, self.path, self.offset - other)

    def __reduce__(self):
        return Address, (self.symbol, self.path, self.offset)

    def __repr__(self):
        name = f"{self.symbol}.{self.path}" if self.path else self.symbol
        return f"<{name}+{self.offset:#x} at {int(self):#x}>"


at = Address


def resolve(address, image):
    """The number that an Address has in this image. Others stay as they are."""
    return address.within(image) if type(address) is Address else address


def field(name):
    """The offset of "Record.field" in a record that the test itself fills."""
    return default_image().field(name)


def size(name):
    """The size of "Record", of "Record.field" or of a variable."""
    return default_image().size(name)


if __name__ == "__main__":
    with open(sys.argv[1], "rb") as source:
        checksum = sha256(source.read()).hexdigest()
        source.seek(0)
        types = Types(ELFFile(source))
    layout = dict(elf_sha256=checksum, records=types.records, variables=types.variables,
                  locks=types.locks)
    if len(sys.argv) > 3:
        layout["toolbox"] = sys.argv[3]
    Path(sys.argv[2]).write_text(json.dumps(layout, separators=(",", ":")))
