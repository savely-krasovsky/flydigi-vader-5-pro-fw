# Inspect SI 3.6.0.5 in Ghidra

Use the [separate application image](../../README.md#tools-and-reference)
in `work/si/app.bin`. Keep the Ghidra project and any listings under
`work/`. Neither the firmware build nor its byte comparison uses Ghidra.

## Processor module

Tested with [Ghidra 12.2](https://github.com/NationalSecurityAgency/ghidra/releases/tag/Ghidra_12.2_build)
and JDK 25 on Linux. Set `G` to the absolute path of a fresh, writable
Ghidra distribution. The processor module below combines the additional
[PI32v2 constructors](https://github.com/quarkslab/ghidra-jieli/pull/1)
and the [packed immediate corrections](https://github.com/quarkslab/ghidra-jieli/pull/3).
Build the language from the pinned sources. Use the generic PI32v2 variant
for BR23.

Run from the repository root.

```sh
src=work/si/ghidra-jieli
git clone https://github.com/quarkslab/ghidra-jieli.git "$src"
git -C "$src" fetch origin refs/pull/1/head refs/pull/3/head
cpu="$G/Ghidra/Processors/JieLi"
mkdir "$cpu"
git -C "$src" archive 4ceefa9069520bae683b99739d8e988b36362acf \
    Module.manifest LICENSE data/languages | tar -x -C "$cpu"
git -C "$src" diff e1bd0707874b77b759401555d24839ad43af1267 \
    6e3913c44c773c5c536053ba8795723ceb965315 | patch -d "$cpu" -p1
"$G/support/sleigh" "$cpu/data/languages/pi32v2.slaspec"
```

## Import

```sh
project=$(mktemp -d "$PWD/work/si/ghidra.XXXXXX")
"$G/support/analyzeHeadless" "$project" SI -import "$PWD/work/si/app.bin" \
    -loader BinaryLoader -loader-baseAddr 0x1e000c0 -processor pi32v2:LE:32:default \
    -scriptPath "$PWD/si/research/ghidra" -noanalysis \
    -postScript LoadSi.java "$PWD/si/reconstruction"
```

Open `$project/SI.gpr`. The script verifies the image digest, moves the
initial RAM contents to address zero and marks the hardware registers
volatile. It reads mask ROM addresses from [rom.ld](../../reconstruction/rom.ld)
and register names from the BR23 header.

For RAM labels the script looks for `si/out/sdk/layout.elf` first, then
`si/out/layout.elf`. It reads global and local object symbols directly
from the ELF, including private buffers grouped in the same SDK section.
The imported bytes all come from `app.bin`. For a custom `OUT`, append
the directory or full path to the layout ELF after `"$PWD/si/reconstruction"`.
The script rejects the component and independent links.
Without a build the same import command uses just the fixed RAM addresses
in [ram.ld](../../reconstruction/ram.ld).

Disassembly always uses the reviewed entry points and bounds in
[tests/factory/layout.map](../../tests/factory/layout.map). Unmapped routines
can be explored manually. Automatic analysis is disabled on import to
avoid treating tables as function bodies.

The contiguous decode count describes the language module. Embedded
switch tables can interrupt a range. Even complete disassembly can give
misleading pseudocode. For example, compare the store to `BT_LE_END` in
`le_radio_start` with the parallel issue pair at `0x1e1a70c`. The store
uses the old base register. The tested decompiler used the new value and
showed a write into exchange RAM. Check inferred fields and side effects
against the vendor disassembler and [differential tests](../../tests/).
