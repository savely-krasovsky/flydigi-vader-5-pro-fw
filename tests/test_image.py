"""Check the ELF load image, OTA header, CRC and B80 memory constraints."""

from hashlib import sha256
from struct import unpack_from

from match import ELF, SDK, TARGET, package, payload, read_object, sections


def check_startup(raw, symbols, bss_start, bss_end):
    # Without MCU_CORE_B80 the SDK assembler omits both stack limits and
    # shifts the rest of the startup table. The image CRC still passes.
    irq_top = symbols["irq_stk"] + symbols["IRQ_STK_SIZE"]
    assert bss_start <= symbols["irq_stk"] < irq_top <= bss_end
    assert unpack_from("<6I", raw, symbols["DAT0"]) == (
        0x12, 0x13, irq_top, 0x844000, bss_start, bss_end
    ), "invalid B80 stack or BSS table"
    assert unpack_from("<3I", raw, symbols["FLL_D"]) == (
        0xffffffff, symbols["_start_data_"], 0x844000
    ), "invalid B80 RAM fill range"


def check():
    if not __debug__:
        raise RuntimeError("assertions required")
    script = SDK / "project/tlsr_tc32/B80/boot.link"
    assert sha256(script.read_bytes()).hexdigest() == (
        "cb2ef4bf7f5694ea71788b5d07fb99a55b0e8d621f04d450340bcab105f00f5c"
    ), "expected B80 SDK 3.6.0 linker script"
    elf = ELF.read_bytes()
    raw = ELF.with_suffix(".raw").read_bytes()
    image = ELF.with_suffix(".bin").read_bytes()
    assert raw == payload(elf), "objcopy output differs from load segments"
    assert image == package(raw), "invalid header, length, padding or CRC"

    # The upper slot starts at 0x10000. Leave the pairing record and
    # settings sectors intact whichever slot is active.
    first_record = 0x1A000 if TARGET == "controller" else 0x1F000
    assert 0x10000 + len(image) <= first_record, "image overlaps persistent data"
    rows = sections(elf)
    version, = [data for name, _, data, _ in rows if name == ".sdk_version"]
    assert version.startswith(b"$$$tc_platform_sdk_V3.6.0$$$"), "expected Telink SDK 3.6.0"
    (bss_start, bss_end), = [(addr, addr + hdr[5]) for name, addr, _, hdr in rows if name == ".bss"]
    symbols = read_object(elf)[1]
    check_startup(raw, {name: addr for name, addr, _, _ in symbols}, bss_start, bss_end)
    free = 0x844000 - bss_end
    assert free > 600, "B80 stack space below the SDK limit"

    dma = (dict(receive_buffer=64, tx=2 * 40, pair_packet=14, uart_rx_frame=132, uart_tx_frame=132)
           if TARGET == "controller" else dict(slots=2 * 80, response=64))
    objects = {name: (addr, size) for name, addr, size, _ in symbols if size}
    for name, length in dma.items():
        base, size = objects[name]
        assert base % 4 == 0 and 0x840000 <= base < base + size <= bss_end, (name, hex(base))
        assert size == length, (name, size, length)
    print(f"{TARGET}: {len(image)} bytes, {free} bytes above BSS, {len(dma)} aligned DMA buffers")


if __name__ == "__main__":
    check()
