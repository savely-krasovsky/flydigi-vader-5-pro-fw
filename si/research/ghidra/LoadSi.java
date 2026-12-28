// Map the 3.6.0.5 application and name the reviewed entries.
// @category Flydigi

import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.HexFormat;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.script.GhidraScript;
import ghidra.app.util.bin.ByteArrayProvider;
import ghidra.app.util.bin.format.elf.ElfHeader;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSet;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.SourceType;

public class LoadSi extends GhidraScript {
    private static final long FLASH = 0x1e000c0;
    private static final long LOAD = 0x1e2f288;
    private static final long DATA = 0x28de;
    private static final long RAM_END = 0x30000;
    private static final int SIZE = 217948;
    private static final String SHA256 =
        "a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c";

    private void mapImage() throws Exception {
        Memory memory = currentProgram.getMemory();
        MemoryBlock flash = memory.getBlock(toAddr(FLASH));
        if (!currentProgram.getLanguageID().toString().equals("pi32v2:LE:32:default") ||
                flash == null || flash.getStart().getOffset() != FLASH || flash.getSize() != SIZE) {
            throw new IllegalArgumentException("Import the full SI app as raw PI32v2 at 0x1e000c0");
        }
        byte[] bytes = getBytes(flash.getStart(), SIZE);
        String sha = HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(bytes));
        if (!sha.equals(SHA256)) {
            throw new IllegalArgumentException("Wrong SI application SHA-256");
        }

        memory.split(flash, toAddr(LOAD));
        MemoryBlock ram = memory.getBlock(toAddr(LOAD));
        memory.moveBlock(ram, toAddr(0), monitor);
        memory.split(ram, toAddr(DATA));
        MemoryBlock data = memory.getBlock(toAddr(DATA));
        flash.setName("flash");
        flash.setExecute(true);
        flash.setWrite(false);
        ram.setName("ram_code");
        ram.setExecute(true);
        data.setName("data");
        data.setExecute(false);
        long next = data.getEnd().getOffset() + 1;
        MemoryBlock bss = memory.createUninitializedBlock("ram", toAddr(next), RAM_END - next, false);
        bss.setWrite(true);
        for (long base : new long[] {0x100000, 0x1c0000, 0x1e0000, 0x1f0000}) {
            MemoryBlock io = memory.createUninitializedBlock("io_" + Long.toHexString(base),
                toAddr(base), 0x10000, false);
            io.setWrite(true);
            io.setVolatile(true);
        }
    }

    private void symbols(Path path, String regex) throws Exception {
        Pattern pattern = Pattern.compile(regex);
        for (String line : Files.readAllLines(path)) {
            Matcher match = pattern.matcher(line);
            if (match.find()) {
                long address = Long.decode(match.group(2));
                if (line.startsWith("#define") && line.contains("*(volatile") &&
                        getDataAt(toAddr(address)) == null)
                    createDWord(toAddr(address));
                createLabel(toAddr(address), match.group(1), true, SourceType.IMPORTED);
                if (address >= 0x110000 && address < 0x120000)
                    createLabel(toAddr(address + 0x2000000), "rom_" + match.group(1), true,
                        SourceType.IMPORTED);
            }
        }
    }

    private static Path layoutElf(Path dir, String[] args) {
        if (args.length > 1) {
            Path path = Path.of(args[1]);
            return Files.isDirectory(path) ? path.resolve("layout.elf") : path;
        }
        Path out = dir.resolve("../out").normalize();
        for (String name : new String[] {"sdk/layout.elf", "layout.elf"}) {
            Path path = out.resolve(name);
            if (Files.isRegularFile(path))
                return path;
        }
        return null;
    }

    private static Map<String, Long> ramSymbols(Path path) throws Exception {
        // The linker's text map omits local objects in shared SDK sections.
        // Read the ELF symbol table without loading any code from the build.
        Map<String, Long> names = new LinkedHashMap<>();
        try (var provider = new ByteArrayProvider(Files.readAllBytes(path))) {
            var elf = new ElfHeader(provider, null);
            elf.parse();
            var startup = elf.getSection(".text.startup");
            if (startup == null || startup.getAddress() != FLASH)
                throw new IllegalArgumentException("Expected the SI factory layout ELF at " + path);

            var sections = elf.getSections();
            for (var table : elf.getSymbolTables()) {
                for (var symbol : table.getSymbols()) {
                    if (!symbol.isObject() || symbol.getSize() == 0)
                        continue;
                    int index = Short.toUnsignedInt(symbol.getSectionHeaderIndex());
                    long address = symbol.getValue();
                    if (index >= sections.length || !sections[index].isAlloc() ||
                            address < DATA || address + symbol.getSize() > RAM_END)
                        continue;
                    String name = symbol.getNameAsString();
                    if (name != null && name.matches("[A-Za-z_]\\w*"))
                        names.put(name, address);
                }
            }
        }
        if (names.isEmpty())
            throw new IllegalArgumentException("No RAM object symbols in " + path);
        return names;
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        Path dir = Path.of(args[0]);
        Path elf = layoutElf(dir, args);
        Map<String, Long> ramNames = elf == null ? Map.of() : ramSymbols(elf);
        mapImage();
        if (elf == null) {
            println("No layout ELF found. Only fixed RAM addresses are available.");
            symbols(dir.resolve("ram.ld"), "^ASSERT\\((next_mode|controller_memory) == (0x[0-9a-f]+),");
            symbols(dir.resolve("ram.ld"), "^\\.bss\\.(\\w+)\\s+(0x[0-9a-f]+|0)\\s");
        } else {
            for (var entry : ramNames.entrySet())
                createLabel(toAddr(entry.getValue()), entry.getKey(), true, SourceType.IMPORTED);
            println("Imported " + ramNames.size() + " RAM names from " + elf);
        }
        symbols(dir.resolve("rom.ld"), "^(\\w+)\\s*=\\s*(0x[0-9a-f]+);");
        symbols(dir.resolve("../driver/br23.h"), "^#define\\s+(\\w+)\\s+.*\\)(0x[0-9a-f]+)\\)");
        int entries = 0, functions = 0, decoded = 0;
        for (String line : Files.readAllLines(dir.resolve("../tests/factory/layout.map"))) {
            monitor.checkCancelled();
            if (line.isBlank() || line.startsWith("#"))
                continue;
            String[] fields = line.split("\\s+");
            String[] section = fields[2].split("\\.", 3);
            if (section.length != 3 || section[1].equals("runtime"))
                continue;
            Address start = toAddr(Long.decode(fields[0]));
            Address last = toAddr(Long.decode(fields[1]) - 1);
            String name = section[2];
            createLabel(start, name, true, SourceType.IMPORTED);
            if (!section[1].equals("text"))
                continue;

            ++entries;
            // Keep the disassembler inside this entry. The following bytes
            // may be a table, padding, or an as yet unidentified function.
            new DisassembleCommand(start, new AddressSet(start, last), true)
                .applyTo(currentProgram, monitor);
            if (getInstructionAt(start) == null || createFunction(start, name) == null) {
                println("Unresolved entry " + start + " " + name);
                continue;
            }
            ++functions;
            Address nextInstruction = start;
            while (nextInstruction.compareTo(last) <= 0) {
                Instruction ins = getInstructionAt(nextInstruction);
                if (ins == null)
                    break;
                nextInstruction = ins.getMaxAddress().next();
            }
            if (nextInstruction.equals(last.next()))
                ++decoded;
        }
        println("Created " + functions + " functions from " + entries + " reviewed entries");
        println("Contiguous instruction decoding in " + decoded + " ranges");
    }
}
