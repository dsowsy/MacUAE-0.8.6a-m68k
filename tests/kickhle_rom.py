"""Boot the bundled ROM to the HLE resident and call its vectors.

Requires machine68k and the shared tests/kickhle_host.c adapter (see HLE.md).
The CPU and Kickstart code are real; peripherals and the Toolbox are stubs.
"""
import ctypes as C
from pathlib import Path
import struct
import sys

from machine68k import CPUType, Machine


ROOT = Path(__file__).resolve().parents[1]
CHIP = 0x100000
RT = 0xF00000
RETURN = RT + 0xFF00
STACK = 0xEF000


def main(path):
    adapter = C.CDLL(path)
    adapter.test_rt.restype = C.c_void_p
    adapter.test_chip.restype = C.c_void_p
    adapter.test_regs.restype = C.POINTER(C.c_uint32)
    adapter.test_count.restype = C.c_ulong
    adapter.test_portable()
    adapter.test_init()
    host_ram = adapter.test_chip()
    host_regs = adapter.test_regs()
    machine = Machine(CPUType.M68000, 16384)
    mem, cpu = machine.mem, machine.cpu
    complete = []
    seen = []

    def bridge(opcode, address):
        assert RT <= address < RT + 0x10000
        args = [cpu.r_reg(i) for i in range(16)]
        status = cpu.r_sr()
        for i, value in enumerate(args):
            host_regs[i] = value
        C.memmove(host_ram, mem.r_block(0, CHIP), CHIP)
        next_pc = adapter.test_trap(opcode & 0xFFF, address + 2)
        mem.w_block(0, C.string_at(host_ram, CHIP))
        for i, value in enumerate(host_regs[:16]):
            if value != args[i]:
                cpu.w_reg(i, value)
        cpu.w_pc(next_pc)
        seen.append((next_pc, cpu.r_sr(), host_regs[:16], status, args))
        if opcode == 0xA003:
            complete.append(host_regs[0])
            if len(complete) == 2:
                # The test takes over at the second SetFunction confirmation,
                # before later Amiga devices need fully emulated peripherals.
                return machine.create_execute_end("installed")
        return None

    for i in range(5):
        assert machine.traps.alloc(bridge) == i
    halt = machine.traps.alloc(lambda *_: machine.create_execute_end("returned"))
    rom = (ROOT / "newm68k" / "kick.rom").read_bytes()
    mem.w_block(0xFC0000, rom)
    mem.w_block(RT, C.string_at(adapter.test_rt(), 0x10000))
    mem.w16(RETURN, 0xA000 + halt)

    # Inaccessible banks plus enough of the custom beam counter for ROM init.
    for addr, count in ((CHIP, 224), (0xF10000, 11)):
        mem.set_special_range_read_funcs(
            addr, count, lambda _: 0xFF, lambda _: 0xFFFF, lambda _: 0xFFFFFFFF
        )
        mem.set_special_range_write_funcs(
            addr, count, lambda *_: None, lambda *_: None, lambda *_: None
        )
    beam = iter(range(0x10000))

    def custom_read(addr):
        if addr in (0xDFF004, 0xDFF006):
            return (next(beam) % 256) << 8
        return 0

    mem.set_special_range_read_funcs(0xDFF000, 1, lambda _: 0, custom_read, custom_read)
    mem.set_special_range_read_funcs(0xBFE000, 1, lambda _: 0, lambda _: 0, lambda _: 0)
    cpu.w_sr(0x2700)
    cpu.w_pc(0xFC00D2)
    result = machine.execute(30_000_000)
    assert result.result and result.result.desc == "installed", hex(cpu.r_pc())
    bases = [adapter.test_base(i) for i in range(2)]
    originals = [adapter.test_original(i) for i in range(2)]
    vectors = [bases[0] - 624, bases[1] - 30]
    assert complete == originals, (complete, originals)
    assert [mem.r32(v + 2) for v in vectors] == [RT + 0x10, RT + 0x14]

    def invoke(entry, registers):
        cpu.w_sr(0x2015)
        for reg, value in registers.items():
            cpu.w_reg(reg, value)
        cpu.w_sp(STACK)
        mem.w32(STACK, RETURN)
        cpu.w_pc(entry)
        result = machine.execute(1_000_000)
        assert result.result and result.result.desc == "returned", hex(cpu.r_pc())
        assert cpu.r_sp() == STACK + 4
        return cpu.r_reg(0)

    src, dst = 0xD0001, 0xD0203
    data = bytes(range(251))
    mem.w_block(src, data)
    args = {0: len(data), 8: src, 9: dst, 14: bases[0]}
    invoke(originals[0], args)
    expected = mem.r_block(dst, len(data))
    assert expected == data
    mem.clear_block(dst, len(data), 0x55)
    invoke(vectors[0], args)
    assert mem.r_block(dst, len(data)) == expected

    invoke(vectors[0], {**args, 0: 0})
    next_pc, status, registers, incoming, args = seen[-1]
    assert next_pc == originals[0] and status == incoming and registers == args
    assert [adapter.test_count(0, hit) for hit in (1, 0)] == [1, 1]

    # Mask=0 uses the real ROM's no-plane path, with no emulated DMA needed.
    bitmap_a, bitmap_b = 0xD1000, 0xD1050
    plane_a, plane_b = 0xD1200, 0xD1400
    for a, plane in ((bitmap_a, plane_a), (bitmap_b, plane_b)):
        mem.w_block(a, struct.pack(">HHBBHI", 4, 2, 0, 1, 0, plane) + bytes(28))
    mem.w_block(plane_a, b"\x13" + bytes(7))
    mem.w_block(plane_b, b"\xff" * 8)
    args = {0: 3, 1: 0, 2: 5, 3: 1, 4: 5, 5: 1, 6: 0xC0, 7: 0,
            8: bitmap_a, 9: bitmap_b, 10: 0, 14: bases[1]}
    assert invoke(vectors[1], args) == 0
    assert seen[-1][0] == originals[1]
    assert mem.r_block(plane_b, 8) == b"\xff" * 8
    assert invoke(vectors[1], {**args, 7: 1}) == 1
    assert mem.r_block(plane_b, 8) == b"\xff\xff\xff\xff\xfc\xff\xff\xff"
    assert [adapter.test_count(1, hit) for hit in (1, 0)] == [1, 1]

    # Re-running the same resident must not chain a stub to itself.
    init = mem.r32(RT + 0x18 + 22)
    invoke(init, {})
    assert [adapter.test_original(i) for i in range(2)] == originals
    assert [mem.r32(v + 2) for v in vectors] == [RT + 0x10, RT + 0x14]

    # Rebuild guest RAM while keeping the emulator's RT area and trap state.
    # This covers the other reset case: neither guest vector survived.
    mem.clear_block(0, CHIP, 0)
    complete.clear()
    cpu.w_sr(0x2700)
    cpu.w_pc(0xFC00D2)
    result = machine.execute(30_000_000)
    assert result.result and result.result.desc == "installed", hex(cpu.r_pc())
    assert complete == originals
    assert [mem.r32(v + 2) for v in vectors] == [RT + 0x10, RT + 0x14]
    machine.cleanup()
    print("Kickstart 34.5 coldstart, SetFunction, native-path ABI, fallback and reinstall passed.")


if __name__ == "__main__":
    main(sys.argv[1])
