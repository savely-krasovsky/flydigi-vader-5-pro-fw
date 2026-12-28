"""Run the BR23 linker and schedule selected inlined C functions before assembly."""

from collections import Counter
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

from elftools.elf.elffile import ELFFile
from elftools.elf.relocation import RelocationSection

from . import acl_schedule, gamepad_schedule, irq_schedule, radio_schedule
from .lto_assembly import Function, encode


# The LTO plugin always emits a native object. Its saved pre-codegen module
# lets Clang emit the same functions as symbolic assembly with IPRA intact.
SCHEDULES = {
    "classic_rx_irq": (".text.classic_rf_code.receive", irq_schedule),
    "gamepad_service": (".text.gamepad_service", gamepad_schedule),
    "host_acl": (".text.host_acl", acl_schedule),
    "radio_drain_rx": (".text.radio_drain_rx", radio_schedule),
}

# LLVM 4's LTOBackend.cpp saves bitcode without preserving use lists. That
# changes which induction variables LoopStrengthReduce picks after reloading.
# Restore the channel loop's increment, the LE slot index and the index of
# the free motion track. These directives change no IR operation or operand.
USE_ORDER = {
    "le_set_adv_channels": (r"  %(\d+) = add nuw nsw i32 %\d+, 37\b", (1, 0)),
    "le_event_irq": (r"  %(\d+) = phi i32 \[ 0, %0 \], \[ %\d+, %\d+ \]", (6, 1, 2, 3, 4, 5, 0)),
    "gamepad_service": (r"@controller_memory, i32 0, i32 0, i32 349, i32 %(\d+), "
                        r"i32 14, i32 0, i32 1\b", range(13, -1, -1)),
}


def prepare(ir):
    """Restore use-list order only when the corresponding loop still exists."""
    output = []
    last = 0
    for match in re.finditer(r"^define [^\n@]*@(\w+)\(", ir, re.M):
        name = match[1]
        if name not in SCHEDULES and name not in USE_ORDER:
            continue
        end = ir.index("\n}", match.end())
        output.append(ir[last:match.start()])
        body = ir[match.start():end]
        if name in USE_ORDER:
            pattern, order = USE_ORDER[name]
            value = re.search(pattern, body)
            if value:
                uses = re.sub(r"^.*@llvm.dbg\..*$", "", body, flags=re.M)
                count = len(re.findall(r"%" + value[1] + r"\b", uses)) - 1
                if count == len(order):
                    indices = ", ".join(map(str, order))
                    body += f"\n  uselistorder i32 %{value[1]}, {{ {indices} }}"
        if name in SCHEDULES:
            # Removing debug intrinsics entirely perturbs instruction selection.
            # Tell DWARF that variable locations won't survive register allocation
            # but retain the source lines, scopes, function and unwind information.
            body = re.sub(r"(@llvm.dbg.value\(metadata ).*?(, i64 0, metadata )",
                          r"\g<1>i32 undef\g<2>", body)
        output.append(body)
        last = end
    return "".join(output) + ir[last:]


def schedule(raw):
    changes = {}
    for name, (section, transform) in SCHEDULES.items():
        if "\n" + name + ":" not in raw:
            continue
        function = Function(raw, name)
        if function.fingerprint() != transform.CLANG_INPUT:
            continue
        transform.schedule(function)
        text = "\n".join(function.render()) + "\n"
        raw = raw[:function.begin] + text + raw[function.end:]
        changes[section] = name
    return raw, changes


def expected_size(name, size, scheduled, native):
    # The saved slot stays in r12 across the TX callback. The wide branch
    # and the two rearm paths together add two instruction words to the
    # native drain function. No other function may grow.
    if native and name == ".text.radio_drain_rx" and name in scheduled and size == 1450:
        return 1454
    return size


def inventory(path, scheduled, *, native=False):
    """Compare against this build's native object, without using a reference ELF."""
    with path.open("rb") as stream:
        elf = ELFFile(stream)
        sections = list(elf.iter_sections())
        symbols = list(elf.get_section_by_name(".symtab").iter_symbols())
        allocated = {i: s.name for i, s in enumerate(sections) if s["sh_flags"] & 2}
        contents = {}
        for i, name in allocated.items():
            section = sections[i]
            data = None
            if name not in scheduled and section["sh_type"] == "SHT_PROGBITS":
                data = section.data()
            contents[name] = (section["sh_type"], section["sh_flags"], section["sh_addralign"],
                              expected_size(name, section["sh_size"], scheduled, native), data)

        # Clang's assembler keeps additional private branch and debug labels.
        definitions = {}
        for symbol in symbols:
            index = symbol["st_shndx"]
            if index in allocated and symbol.name and not symbol.name.startswith((".L", ".GJT")):
                size = symbol["st_size"]
                if symbol.name == scheduled.get(allocated[index]):
                    size = expected_size(allocated[index], size, scheduled, native)
                definitions[symbol.name] = (allocated[index], symbol["st_value"], size,
                                            symbol["st_info"]["bind"], symbol["st_info"]["type"])

        references = Counter()
        for section in sections:
            if not isinstance(section, RelocationSection) or section["sh_info"] not in allocated:
                continue
            name = allocated[section["sh_info"]]
            for rel in section.iter_relocations():
                symbol = symbols[rel["r_info_sym"]]
                target = symbol.name or allocated.get(symbol["st_shndx"])
                # Calls may move inside a scheduled function. Keep the target,
                # relocation type, addend and multiplicity invariant everywhere.
                offset = None if name in scheduled else rel["r_offset"]
                references[name, offset, rel["r_info_type"], target, rel["r_addend"]] += 1
        return contents, definitions, references


def assemble(clang, bitcode, native, work):
    """Re-run only code generation, without repeating scalar optimization."""
    target = [clang, "-target", "pi32v2", "-mcpu=r3"]
    codegen = target + [
        "-ffunction-sections", "-fdata-sections", "-mllvm", "-enable-ipra",
        "-mllvm", "-pi32v2-enable-rep-memop", "-Xclang", "-disable-llvm-passes",
        "-x", "ir", "-O2", "-S",
    ]
    module = work / "link.ll"
    assembly = work / "link.s"
    candidate = work / "scheduled.lto.o"
    subprocess.run([*codegen, "-emit-llvm", bitcode, "-o", module], check=True)
    # The IR path becomes the ELF source-file symbol. Keep the random
    # temporary directory out of the object and the final string table.
    subprocess.run([*codegen, "-", "-o", assembly], input=prepare(module.read_text()),
                   text=True, check=True)
    raw, changes = schedule(assembly.read_text())
    if not changes:
        return None
    assembly.write_text(encode(raw))
    subprocess.run([*target, "-c", assembly, "-o", candidate], check=True)
    if inventory(native, changes, native=True) != inventory(candidate, changes):
        print("LTO assembly changed other sections, symbols or references. Keeping native link.",
              file=sys.stderr)
        return None
    print("PI32v2 scheduled " + ", ".join(changes.values()))
    return candidate


def native_link(command, obj):
    """Replace the bitcode inputs at their original position in the link."""
    args = [Path(command[0]).with_name("ld")]
    inserted = False
    for arg in command[1:]:
        if arg.startswith("--plugin"):
            continue
        if arg.endswith(".o"):
            with open(arg, "rb") as stream:
                if stream.read(4) == b"BC\xc0\xde":
                    if not inserted:
                        args.append(obj)
                        inserted = True
                    continue
        args.append(arg)
    if not inserted:
        raise ValueError("Expected LTO bitcode inputs")
    return args


def link(command):
    output = command.index("-o") + 1
    elf = Path(command[output])
    obj = Path(str(elf) + ".lto.o")
    with TemporaryDirectory(dir=elf.parent) as directory:
        work = Path(directory)
        first = command.copy()
        first[output] = str(work / "native.elf")
        first.insert(1, "--plugin-opt=save-temps")
        subprocess.run(first, check=True)
        bitcode = work / "native.elf.0.5.precodegen.bc"
        candidate = assemble(Path(command[0]).with_name("clang"), bitcode, obj, work)
        if candidate is None:
            (work / "native.elf").replace(elf)
        else:
            candidate.replace(obj)
            subprocess.run(native_link(command, obj), check=True)


if __name__ == "__main__":
    link(sys.argv[1:])
