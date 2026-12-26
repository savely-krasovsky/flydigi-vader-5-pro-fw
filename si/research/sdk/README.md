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
