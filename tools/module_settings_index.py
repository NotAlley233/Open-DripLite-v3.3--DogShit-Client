"""Audit and replay the 44 module refresh slots from the two original captures."""

import argparse
from dataclasses import dataclass
from pathlib import Path
import struct
import sys

from capstone.x86_const import X86_OP_IMM, X86_OP_MEM, X86_REG_RAX, X86_REG_RCX, X86_REG_RIP
from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, Uc
from unicorn.x86_const import UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP

from image_index import Image, make_decoder
from module_index import collect, load_base


@dataclass(frozen=True)
class Refresh:
    ordinal: int
    address: int
    enabled: int | None
    key: int | None
    listed: bool


def memory(operand, base, size):
    return operand.type == X86_OP_MEM and operand.mem.base == base and not operand.mem.index and operand.size == size


def refresh_index(image):
    rows = []
    for module in collect(image):
        address = module.slots[4]
        code = []
        for instruction in make_decoder().disasm(image.read(address, 0x80), address):
            code.append(instruction)
            if instruction.mnemonic == "ret":
                break
        assert code[-1].mnemonic == "ret", (module.ordinal, hex(address))
        enabled = key = None
        if module.ordinal in (28, 30):
            assert len(code) == 1, module.ordinal
        elif module.ordinal == 43:
            assert any(x.mnemonic == "cmp" and memory(x.operands[0], X86_REG_RAX, 1) and
                       x.operands[0].mem.disp == 0x67C for x in code)
            assert any(x.mnemonic == "call" and x.operands[0].type == X86_OP_IMM and
                       x.operands[0].imm == 0x49210 for x in code)
        else:
            assert len(code) in (5, 7), (module.ordinal, len(code))
            alias = code[0].operands[1]
            assert memory(alias, X86_REG_RIP, 8) and code[0].address + code[0].size + alias.mem.disp == 0x465688
            assert code[1].mnemonic == "mov" and memory(code[1].operands[1], X86_REG_RAX, 8)
            assert code[1].operands[1].mem.disp == 0
            load, store = code[2:4]
            assert load.mnemonic == "movzx" and memory(load.operands[1], X86_REG_RAX, 1)
            assert store.mnemonic == "mov" and memory(store.operands[0], X86_REG_RCX, 1)
            assert store.operands[0].mem.disp == 0x84
            enabled = load.operands[1].mem.disp
            if len(code) == 7:
                load, store = code[4:6]
                assert load.mnemonic == "mov" and memory(load.operands[1], X86_REG_RAX, 4)
                assert store.mnemonic == "mov" and memory(store.operands[0], X86_REG_RCX, 4)
                assert store.operands[0].mem.disp == 0x80
                key = load.operands[1].mem.disp
        rows.append(Refresh(module.ordinal, address, enabled, key, module.hud_listed))
    assert sum(row.enabled is not None for row in rows) == 41
    return tuple(rows)


def replay(image, rows):
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(0, (len(image.data) + 0xFFF) & ~0xFFF)
    cpu.mem_write(0, image.data)
    storage, config, module, stack, done = (0x30000000 + offset for offset in (0, 0x1000, 0x2000, 0x3000, 0x4000))
    cpu.mem_map(storage, 0x5000)
    cpu.mem_write(0x465688, struct.pack("<Q", storage))
    cpu.mem_write(storage, struct.pack("<Q", config))
    append_calls = []

    def append(uc, _address, _size, _data):
        assert uc.reg_read(UC_X86_REG_RCX) == module
        phase, = struct.unpack("<I", uc.mem_read(uc.reg_read(UC_X86_REG_RDX), 4))
        append_calls.append(phase)

    cpu.mem_write(0x49210, b"\xc3")
    cpu.hook_add(UC_HOOK_CODE, append, begin=0x49210, end=0x49210)
    count = 0
    for row in rows:
        for enabled, key in ((0, 0), (1, 0x70), (2, 0x80000000), (255, 0xFFFFFFFF)):
            cpu.mem_write(config, bytes(0x1000))
            before = bytes([0xA5]) * 0x100
            cpu.mem_write(module, before)
            expected = bytearray(before)
            if row.enabled is not None:
                cpu.mem_write(config + row.enabled, bytes([enabled]))
                expected[0x84] = enabled
                if row.key is not None:
                    packed = struct.pack("<I", key)
                    cpu.mem_write(config + row.key, packed)
                    expected[0x80:0x84] = packed
            elif row.ordinal == 43:
                cpu.mem_write(config + 0x67C, bytes([enabled]))
                cpu.mem_write(module + 0x60, struct.pack("<Q", 0x12345678))
                expected[0x60:0x70] = struct.pack("<2Q", 0x12345678, 0x12345678)
            append_calls.clear()
            rsp = stack + 0xF98
            cpu.mem_write(rsp, struct.pack("<Q", done))
            cpu.reg_write(UC_X86_REG_RCX, module)
            cpu.reg_write(UC_X86_REG_RSP, rsp)
            cpu.emu_start(row.address, done, count=1000)
            assert cpu.reg_read(UC_X86_REG_RIP) == done
            assert bytes(cpu.mem_read(module, 0x100)) == bytes(expected), (row, enabled, key)
            assert append_calls == ([14] if row.ordinal == 43 and enabled else []), (row, append_calls)
            count += 1
    return count


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    reference = None
    for path in args.images:
        image = Image(path)
        base = load_base(image)
        alias, = image.unpack("Q", 0x465688)
        assert alias == base + 0x4A4E98
        pointer, = image.unpack("Q", alias - base)
        assert pointer and not base <= pointer < base + len(image.data), hex(pointer)
        rows = refresh_index(image)
        if reference is not None:
            assert rows == reference, "refresh metadata differs between captures"
        reference = rows
        count = replay(image, rows)
        print(f"{path}: 41 config enable bytes, {sum(row.key is not None for row in rows)} common keys, "
              f"3 special refresh slots; {count} raw refresh replays passed; config object is outside capture")
    print("| 序号 | 刷新 RVA | 启用字节偏移 | 通用键偏移 | 构造 HUD 列出标志 |")
    print("| ---: | --- | --- | --- | --- |")
    for row in reference:
        def offset(value):
            return "—" if value is None else f"`+{value:#x}`"
        print(f"| {row.ordinal} | `{row.address:#x}` | {offset(row.enabled)} | {offset(row.key)} | {int(row.listed)} |")


if __name__ == "__main__":
    main()
