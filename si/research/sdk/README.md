# BR23 SDK identification

Build the reference HID project with the public JieLi SDK to compare its
library revisions. All generated files and original archives stay under
`work/`. This experiment has no dependency on the SI firmware link.

From the repository root, after [SI setup](../../README.md#tools-and-reference),

```sh
git clone --no-checkout https://github.com/Jieli-Tech/fw-AC63_BT_SDK.git work/si/ac63
python3 si/research/sdk/build.py work/si/ac63
```

The builder reads Git objects at [pinned revisions](releases.json). The
first two AC63 tags lack BR23. Each of the remaining fifteen releases is
built in a new temporary tree. For one build use `--version 0.4.0`. Use
`--tools /path/to/pi32v2` to test another compiler, and a separate `--out`
directory to keep results. The script uses the SDK's HID target, compiler
options and archives. It stops after the LTO link. It never calls a device
download script.

The only source configuration change is to disable `CONFIG_DEBUG_ENABLE`
in the example. This lets LTO remove calls to the empty logging functions.
For an unmodified logging configuration use `--debug`. In release 2.0.0,
`syscfg_file_open` then grows from 14 to 36 bytes and `_vm_write` from 588
to 604. Matching a length alone does not establish an implementation.

For each version, `build.json` records the SDK revision and SHA-256 digests
of the compiler, linker plugin and four main archives. The SDK's ELF, LTO
object, resolution list, map and build log are private local outputs.
The archives contain compiler IR. Code generated from a member in isolation
can differ from the same code linked with the application.

## Search the LTO output

```sh
work/si/venv/bin/python si/research/sdk/test_compare.py
work/si/venv/bin/python si/research/sdk/compare.py
```

The search uses named functions in executable sections of `sdk.elf.o`.
Each candidate must have a single halfword-aligned occurrence in the
reference application, with at least ten fixed bytes including a run of
six. Only the operand bits in the ELF relocations for long calls, jumps
and absolute loads may differ. Calls cannot match jumps or vice versa.
No firmware bytes, objects or addresses are written back into the build.

Each local `candidates.json` lists the name, input section, object and
application offsets, length, and relocation count. The table below is
from fresh builds with logging disabled under Linux 20260730.1. Each
column counts a union of byte ranges. The columns overlap. The Bluetooth
subset uses the `.bt_`, `.ble_`, `.classic_` and `.hci_` section prefixes.
The denominator is 217,948 bytes.

| AC63 | Symbols | No relocations | Bluetooth | All candidates | Share |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0.4.0 | 151 | 3414 | 3198 | 8656 | 3.97% |
| 0.5.0 | 147 | 3388 | 3198 | 8434 | 3.87% |
| 0.6.0 | 152 | 3526 | 3198 | 8258 | 3.79% |
| 0.7.0 | 151 | 3502 | 3174 | 8234 | 3.78% |
| 0.7.1 | 151 | 3502 | 3174 | 8234 | 3.78% |
| 0.8.0 | 148 | 3492 | 3164 | 7618 | 3.50% |
| 0.9.0 | 143 | 3492 | 3126 | 7430 | 3.41% |
| 0.9.1 | 141 | 3492 | 3126 | 7306 | 3.35% |
| 0.9.2 | 140 | 3492 | 2956 | 7136 | 3.27% |
| 1.0.0 | 139 | 3502 | 2980 | 7150 | 3.28% |
| 2.0.0 | 139 | 3440 | 3086 | 7066 | 3.24% |
| 2.1.0 | 140 | 3440 | 3086 | 7058 | 3.24% |
| 2.2.1 | 139 | 3410 | 3056 | 7028 | 3.22% |
| 2.3.0 | 131 | 3182 | 3006 | 6344 | 2.91% |
| 2.4.0 | 128 | 3126 | 3006 | 6144 | 2.82% |

A candidate need not be at the address used in the sample ELF. Relocation
targets, neighbouring functions, build configuration and actual library
versions remain to be verified. In particular, the three earliest builds
have the same Bluetooth total. The overall ranking does not establish which
Bluetooth archive was linked by Flydigi. None of these bytes count towards
the SI `match` or `diff` results.

## Checking reference targets

The comparison also decodes each candidate's call or load operand and
subtracts the ELF addend. Calls use a signed 22-bit halfword displacement
from the next instruction and wrap on the 25-bit instruction bus. Each
symbol index in one LTO object must imply a single base address. The
`conflicts` field includes competing references and candidate definitions.
A consistent assignment is necessary but does not validate the entire
function or the surrounding data layout.

All fifteen versions produce the same conflict for `bd_base`.
`radio_set_channel` and `radio_set_exchg_table` point to `0x8d54`.
`__set_default_sco_rx_buf` loads `0xa0e0` with an SDK addend of `0xee0`,
implying `0x9200`. The difference could come from a changed buffer layout.
Versions 2.3.0 and 2.4.0 also give incompatible bases for the constant
pool used by `lmp_tx_version_req` and `lmp_tx_features_req_ext`.
The candidate counts above include these conflicts to keep search and
validation distinct.

## Assertion policy and controller ABI

```sh
python3 si/research/sdk/build.py work/si/ac63 --assertions --out work/si/sdk-assertions
work/si/venv/bin/python si/research/sdk/compare.py --builds work/si/sdk-assertions
python3 si/research/sdk/abi.py work/si/ac63
```

The second profile removes the example's release define and keeps failed
assertions in the interrupt lock with logging off. This resembles the
handler at `0x1e003ac`. Building all fifteen versions gives the most
candidate bytes in 0.4.0 again, 10,112 bytes (4.64%) including 4,390 bytes
in Bluetooth sections. The `bd_base` conflict remains. Two references to
the same LE object now also disagree by four bytes.

The ABI check reads the debug types of the link manager directly from
each pinned controller archive. It reports structure size and the byte
offset of one member. No source checkout or HID build is necessary.

| Object or member | AC63 BR23 0.4.0 through 2.4.0 | SI 3.6.0.5 | SI evidence |
| --- | ---: | ---: | --- |
| TX payload offset | 28 | 24 | Allocation at `0x1e1cb4c`, formatter at `0x1e1cb86` |
| TX length offset | 10 | 8 | Halfword store at `0x1e1cc36` |
| RX header size | 28 | 32 | Allocation and zeroing at `0x1e1de7c` |
| LMP connection stride | 216–280 | 144 | Two entries starting at `0x11394`, lookup at `0x1e1dde6` |
| LMP link pointer offset | 188–220 | 116 | Same lookup |
| Radio frame pointer offset | 160–196 | 228 | Queue selection at `0x1e220de` |

All fifteen public releases disagree with the application on these
boundaries. Changing a compiler flag cannot move a field in an existing
IR structure. The link therefore reuses compatible members of the
archive and implements the board's packet and link layouts in C.

## RF calibration record

```sh
python3 si/research/sdk/trim.py work/si/ac63
python3 si/research/sdk/trim.py work/si/ac63 --history
make -C si diff
```

With the 20260730.1 tools, all fifteen [pinned BR23 releases](releases.json)
from 0.4.0 through 2.4.0 request **29 bytes** for record 93. The probe
reads the `syscfg_read` and `syscfg_write` arguments in `set_bt_trim_mode`
from the controller archive's analog module. The copies in both directions
carry 20 bytes of RF trim and nine bytes of LDO trim.

SI 3.6.0.5 requests **20 bytes** at `0x1e17050` and writes the same length
at `0x1e1793c`. The [warm start](../../tests/diff/test_diff_radio_pll.py) and
[cold start](../../tests/diff/test_diff_radio_measure.py) tests observe these calls
in the factory image and the C build. Substituting the SDK routine would
change the stored format.

The history scan finds a closer match in **BD29**. Of the 104
controller archives, 18 BD29 blobs use record 93, a 22-byte staging
buffer, a 20-byte transfer and two 18-byte CRC16 inputs. Two older BD29
blobs use record 94 with the same sizes. One example for record 93 is
`cpu/bd29/liba/btctrler.a` at the pinned history revision, blob
`8a020fba6a6545473a1a1e883d0be457308e58cb`.

This matches the SI stack layout. After saving 13 words, `radio_start`
reserves 296 bytes. At `0x1e17002` it passes `sp+28` for the oscillator
record, then at `0x1e1704a` it passes `sp+6` for the RF trim. The transfer
length includes the CRC. The two bytes up to the oscillator record stay
untouched through a cold calibration. These observations identify the
storage contract only. They do not establish CPU or RF compatibility.

## AGC table and register settings

```sh
work/si/venv/bin/python si/research/sdk/test_gain.py
work/si/venv/bin/python si/research/sdk/gain.py work/si/ac63
```

The probe compares 64 little-endian rows at `0x1e166c0` with the AGC
table in each controller archive. It separately reports the four setup
writes to the AGC port. A dash means no matching table declaration.
Of the 104 archives, 58 provide both measurements.

Seven BR23 blobs match all 512 table bytes, including releases 0.8.0
through 2.0.0. They use the SI control word `0xf0088` but program
`0x20715d14`, `0x20715d55` and `0x20715d00`. From `0x1e179ac` the SI
startup uses `0x1872e014`, `0x1872e055` and `0x1872e000`.
The five BR23 releases from 0.4.0 to 0.7.1 agree on those three
settings, with control word `0xf0000` and 354 matching table bytes.
No measured archive agrees on the full table and all four settings.

## LE and cross-target checks

```sh
python3 si/research/sdk/abi.py work/si/ac63 --le
python3 si/research/sdk/abi.py work/si/ac63 --history
python3 si/research/sdk/abi.py work/si/ac63 --history --le
```

The history scan walks every distinct `btctrler.a` blob reachable from
`fdc018de81629e21e594d677cf05f87d288be0f0` in the full AC63 repository.
It includes untagged changes, patch folders and other chips. A row is
identified by Git blob ID. Columns show size/member offset in bytes.
A dash means no usable definition. Some targets trigger a Clang warning
about overriding the target triple. Only existing debug records are read.
The scan does not generate target code or assume binary compatibility.

The 104 blobs agree on a 28-byte LE slot. 22 have a 592-byte radio state
with the normal transmit queue at 408 and the packet limit at 490. The SI
allocator at `0x1e1a108` adds a busy flag at 592 and uses a 596-byte stride.
Both queue offsets 400 and 408 can be checked at `0x1e19f9a` and
`0x1e1a80e`. The following differences prevent wholesale substitution.

| Member | All AC63 blobs | SI | Evidence |
| --- | ---: | ---: | --- |
| LE TX callback offset | 8 | 4 | `0x1e1900e` |
| LE connection handle offset | 168, 192, 240, 248 | 112 | `0x1e1afa2` loads 68 bytes past the list entry at 44 |
| LE outstanding ACL list offset | 180, 204, 252, 260 | 124 | `0x1e1c362` and `0x1e1c398` |
| Classic TX header size | 28, 32 | 24 | `0x1e1cb4e` |
| Classic RX header size | 20, 24, 28 | 32 | `0x1e1de7c` |

The three early BD29 and BR25 blobs with a 140-byte LMP connection come
closest to SI's 144-byte stride. Their link pointer is at 112 and their
radio frame pointer at 156. Neither matches the offsets above.

## Other BR23 projects

Five more public controller archives have different Git blob IDs from all
104 in the AC63 history scan. Inspect a single tree without checking out,
building or running the other project's firmware.

```sh
git clone --no-checkout https://github.com/PING020903/AC695N-jieli--demo-GamePad.git work/si/gamepad
python3 si/research/sdk/abi.py work/si/gamepad --tree 1c0acc969cd89b8285404361c92a0d5c74f7aeab
python3 si/research/sdk/abi.py work/si/gamepad --tree 1c0acc969cd89b8285404361c92a0d5c74f7aeab --le
```

The links pin the trees. Sizes, member offsets and strides are in bytes.
The SI row comes from the disassembly and the corresponding C assertions.

| Tree | Controller blob | TX/RX headers | LMP stride | Radio stride | LE entry/handle/ACL offsets |
| --- | --- | ---: | ---: | ---: | ---: |
| SI 3.6.0.5 | | 24/32 | 144 | 596 | 44/112/124 |
| [GamePad](https://github.com/PING020903/AC695N-jieli--demo-GamePad/tree/1c0acc969cd89b8285404361c92a0d5c74f7aeab) | 6506b3faa8 | 28/28 | 228 | 608 | 52/248/260 |
| [AC6951](https://github.com/qqq5127/AC6951/tree/95f0c16ae5d7c8af9f9f5e5c3320510eb152b6e7) | 0b1a27d633 | 28/28 | 216 | 596 | 44/240/252 |
| [RLCD](https://github.com/ggvchen/RLCD_AC695N/tree/ce36e277162c8daa892440b390547fd48806b86d) | 1c0eb308ea | 28/28 | 216 | 612 | 52/248/260 |
| [Soundbox](https://github.com/USMI-Tech/ac695n_soundbox_sdk-sdk_3.1.0/tree/8309c23c065247bf5d6a39710e6dd7f5abf89781) | c0aab9aa35 | 28/28 | 220 | 612 | 52/248/260 |
| [AC6951B8](https://github.com/voidobserve/project-2025-08-11-AC6951B8-LQFP48/tree/3b9f18cd872a0f1c03edc83a1189c2c30a492ee9) | aad0e08afe | 28/28 | 216 | 612 | 52/248/260 |

AC6951 matches the radio stride, TX queue offset (408) and limit offset
(490). The link handle and outstanding ACL fields still differ by 128 bytes
each. The gamepad demo has the same task configuration as SI for
`app_core`, `sys_event`, `systimer` and `usb_msd`. Its Bluetooth controller
uses priority 4 and a 256-byte queue. SI uses priority 5 and 512 bytes.
A shared task name or a single matching structure size cannot establish
binary compatibility.

## Kernel timer pool and allocation guard

[The kernel probe](kernel.py) reads the size of the timer array and its
element type from debug metadata. It also checks two properties of the IR.
A zero-length request must branch directly to the assertion before the
heap lock for the probe to report `assert`. The last column records a
direct reference to `timer1_run` inside `__usr_timer_add`, which need
not survive LTO.

```sh
python3 si/research/sdk/kernel.py work/si/ac63
python3 si/research/sdk/kernel.py work/si/gamepad --tree 1c0acc969cd89b8285404361c92a0d5c74f7aeab
```

The AC63 history above contains 96 distinct `system.a` blobs. Use
`--tree` on each of the five additional revisions in the preceding table
to repeat the second scan. All 101 have a 32-byte timer record.

| Source | Archives | Records per pool | Zero allocation | Direct timer programming call |
| --- | ---: | ---: | --- | --- |
| AC63 BR23 | 18 | 10 | assert | yes |
| AC63 other targets | 75 | 10 | assert | yes |
| AC63 BD29 and BR25 | 3 | 2 | assert | yes |
| Additional BR23 projects | 5 | 15 | assert | yes |
| SI 3.6.0.5 | | 2 | eight-byte block | no |

Only `2f205d842`, `67aafb8b5` (BD29) and `8f3e1ac53` (BR25) have
a two-record pool. Both SI allocation loops at `0x1e2a576` and
`0x1e2a64c` stride by 32 bytes from `0x6e18` and fall back to the
heap after two busy slots. The high timer path at `0x1e2a6d8` inserts
the timer into a list serviced on a fixed tick. The [heap comparison](../../tests/diff/test_diff_memory.py)
checks the address and size returned by the zero-length request.
These differences rule out a direct replacement of the two kernel
modules. They do not identify the revision of any other SDK component.

## Bluetooth host source comparison

```sh
git clone --no-checkout https://github.com/bluekitchen/btstack.git work/si/bluekitchen
work/si/venv/bin/python si/research/sdk/hosts.py work/si/bluekitchen
```

This is a separate, local source comparison. Review BlueKitchen's
[licence](https://github.com/bluekitchen/btstack/blob/v1.8.3/LICENSE)
before use. No source or object from this experiment enters the SI build.
The script exports only selected modules and headers from [13 pinned
commits](hosts.json), compiles each module in isolation for R3, and
resolves the format pointer in each HCI descriptor using the object's
relocations. Early Subversion version headers use revision zero. Compiler
diagnostics and JSON reports stay in `work/si/hosts`. To compare a different
optimisation level use `--opt s` or `--opt 2` with a separate `--out`.

The default run builds 148 translation units across those snapshots. These
include HCI, L2CAP, SDP, HID device, ATT and common utilities where available.
All thirteen use `1A` for LE advertising data and scan response data
(opcodes `2008` and `2009`). SI uses `1LV` and passes an explicit copy
length. Version 1.8.3 shares 39 of SI's 40 opcodes and 37 format strings
by opcode. It lacks the SI command for connection accept timeout (`0c16`).

At `-Oz` the most candidate bytes in one snapshot are 90, in the 2016,
2017 and 2018 builds. These are two little-endian reads, a byte reversal
and a hexadecimal digit conversion. No HCI, L2CAP or HID function passed
the candidate filter. The 16-byte `des_iterator_has_more` candidate from
1.8.3 is a useful false positive. The call at `0x1e1693e` resolves to
`0x1e21ddc`, which walks the radio link list at `0x11328` and ignores
the caller's iterator. This rules out that SDP interpretation. These
results constrain the tested configurations. They cannot exclude a fork,
an older code base or different LTO decisions.
