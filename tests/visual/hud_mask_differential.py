"""Run both HUD rectangle passes straight from each image."""

import argparse
import ctypes as c
from pathlib import Path
import random
import struct

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, Uc
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
)


RECORD_BYTES = 124
MATRIX = (2.0, 0.0, 0.0, 0.0, 0.0, -1.5, 0.0, 0.0,
          0.0, 0.0, 1.0, 0.0, 7.5, 2.75, -0.0, 1.0)


def record_bits(payload):
    # SSE and C++ can propagate different NaN payloads. Other float bits,
    # including the sign of zero, remain in the comparison.
    return tuple(0x7FC00000 if word & 0x7FFFFFFF > 0x7F800000 else word
                 for (word,) in struct.iter_unpack("<I", payload))


class ImageMask:
    base = 0x600000
    config = base + 0x1000
    module = base + 0x2000
    context = base + 0x3000
    matrix = base + 0x4000
    layout = base + 0x5000
    program = base + 0x6000
    row_list = base + 0x7000
    rows = base + 0x8000
    instances = base + 0xE000
    stack = base + 0x19008
    exit = base + 0x1B000

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        for page in (0x89000, 0x8A000, 0xDB000, 0xDC000, 0x465000, 0x46A000, 0x46F000, 0x4A4000):
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, image[page:page + 0x1000])
        self.cpu.mem_map(self.base, 0x1C000)
        self.put("Q", 0x465688, self.base)
        self.put("Q", self.base, self.config)
        self.put("Q", 0x4A4E80, self.layout)
        self.put("II", self.layout + 0x90, 26, 51)
        self.put("Q", self.context + 8, self.matrix + 0x100)
        self.put("Q", self.context + 0x20, 1)
        self.put("Q", self.matrix + 0x100, self.matrix)
        self.put("16d", self.matrix, *MATRIX)
        self.put("Q", self.program + 0xA8, self.program + 0x100)

        # Replace only graphics-side leaf calls. All row filtering, packing,
        # VAO selection, upload/draw argument formation and draining are native.
        callbacks = {
            0xE1400: self.enable, 0xE1560: self.blend,
            0x30E910: self.get_program, 0x30DB30: self.bind_program, 0x30DA70: self.upload_model,
            0xD7E00: self.bind_vao, 0xD7D00: self.bind_buffer,
            0xD7D40: self.upload, 0xD7E30: self.draw,
        }
        for page in {address & ~0xFFF for address in callbacks}:
            self.cpu.mem_map(page, 0x1000)
        for address, callback in callbacks.items():
            self.cpu.mem_write(address, b"\xC3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def regs(self, *ids):
        return tuple(self.cpu.reg_read(reg) for reg in ids)

    def enable(self, *_):
        context, capability, enabled = self.regs(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        assert (context, capability, enabled & 0xFF) == (self.context + 0x130, 0xBE2, 1)
        self.trace.append(("enable",))

    def blend(self, *_):
        context, source, destination = self.regs(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        assert context == self.context + 0x130
        self.trace.append(("blend", source, destination))

    def get_program(self, *_):
        self.cpu.reg_write(UC_X86_REG_RAX, self.program)

    def bind_program(self, *_):
        assert self.regs(UC_X86_REG_RCX, UC_X86_REG_RDX) == (self.program + 0x100, self.context)

    def upload_model(self, *_):
        program, key, matrix = self.regs(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        assert program == self.program + 0x100 and self.get("I", key) == (1,)
        self.model = bytes(self.cpu.mem_read(matrix, 128))

    def bind_vao(self, *_):
        assert self.cpu.reg_read(UC_X86_REG_RDX) == 26

    def bind_buffer(self, *_):
        assert self.regs(UC_X86_REG_RDX, UC_X86_REG_R8) == (0x8892, 51)

    def upload(self, *_):
        target, offset, size, sp = self.regs(UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP)
        source, = self.get("Q", sp + 0x28)
        self.data = (target, offset, size, record_bits(self.cpu.mem_read(source, size)))

    def draw(self, *_):
        mode, count, type_, sp = self.regs(UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP)
        indices, instances = self.get("QI", sp + 0x28)
        self.trace.append(("submit", self.model, self.data, mode, count, type_, indices, instances))

    def run(self, variant, width, height, rows, colors=None):
        self.put("B", self.config + 0x63B, variant)
        self.put("ff", self.context + 0x250, width, height)
        self.put("QQQ", self.context + 0x100, self.instances, self.instances, self.instances + RECORD_BYTES * 96)
        self.put("QQ", self.module + 0xE0, self.row_list, self.row_list + 16 * len(rows))
        for index, row in enumerate(rows):
            address = self.rows + index * 0x80
            self.put("Q", self.row_list + 16 * index, address)
            self.put("5fBB", address + 0x18, *row[:-1])
            self.put("B", address + 0x39, row[-1])
            if colors is not None:
                self.put("4f", address + 0x3C, *colors[index])
        if colors is None:
            entry, end = 0x892F0, self.exit
            self.put("Q", self.stack, end)
            self.cpu.reg_write(UC_X86_REG_RSP, self.stack)
            self.cpu.reg_write(UC_X86_REG_RCX, self.module)
            self.cpu.reg_write(UC_X86_REG_R8, self.context)
        else:
            # Enter the post-text loop with the same frame alignment and
            # locals as the enclosing renderer. Stop after the native flush.
            entry, end = 0x89F4E, 0x8A05E
            frame = self.stack - 8
            self.put("Q", frame + 0x80, self.module)
            self.cpu.reg_write(UC_X86_REG_RSP, frame)
            self.cpu.reg_write(UC_X86_REG_RSI, self.context)
        self.trace = []
        self.cpu.emu_start(entry, end, count=12000)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == end
        assert self.get("Q", self.context + 0x108) == (self.instances,)
        return self.trace

    def verify_raster(self, image):
        for call, target in ((0x89808, 0x892F0), (0x89918, 0xDB7E0), (0x8A059, 0xDC210)):
            opcode, displacement = struct.unpack_from("<Bi", image, call)
            assert opcode == 0xE8 and call + 5 + displacement == target

        for page in (0xD8000, 0x48D000):
            self.cpu.mem_map(page, 0x1000)
        for begin, end in ((0xE1400, 0xE153C), (0xE1560, 0xE157E), (0xD82D0, 0xD82E9)):
            self.cpu.mem_write(begin, image[begin:end])
        commands = []

        def record(operation):
            args = self.regs(UC_X86_REG_RCX, UC_X86_REG_RDX) if operation == "factors" else self.regs(UC_X86_REG_RCX)
            commands.append((operation, *args))

        for index, (slot, operation) in enumerate(((0x48D620, "enable"), (0x48D5A0, "factors"))):
            callback = self.exit + 0x20 + index * 0x10
            self.put("Q", slot, callback)
            self.cpu.mem_write(callback, b"\xC3")
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, op=operation: record(op), begin=callback, end=callback)
        state = self.context + 0x130
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: commands.append(("draw", *self.get("2I", state + 0x58))),
                          begin=0xD7E30, end=0xD7E30)
        self.cpu.ctl_flush_tb()

        rows = [(0, 1, 12, 8, 2, 1, 1, 0), (3, 5, 5, 2, 1, 1, 0, 1)]
        self.run(1, 26, 51, rows)
        self.run(1, 26, 51, rows, [(0, 0, 0, 0), (0.25, 0.5, 0.75, 0.5)])
        assert commands == [("enable", 0xBE2), ("factors", 1, 1), ("draw", 1, 1),
                            ("factors", 1, 0x303), ("draw", 1, 0x303)], commands


class Row(c.Structure):
    _fields_ = [(name, c.c_float) for name in ("x", "y", "width", "height", "radius")] + [
        (name, c.c_uint8) for name in ("all_corners", "ordinary_mask", "post_color")]


Color = c.c_float * 4


class Mask(c.Structure):
    _fields_ = [("size", c.c_uint32), ("variant", c.c_uint8), ("width", c.c_float), ("height", c.c_float),
                ("rows", c.POINTER(Row)), ("row_count", c.c_size_t), ("matrix", c.c_double * 16)]


class Rectangles(c.Structure):
    _fields_ = [("instances", c.c_void_p), ("byte_count", c.c_size_t), ("count", c.c_size_t),
                ("matrix", c.c_void_p), ("target", c.c_uint32), ("mode", c.c_uint32),
                ("index_count", c.c_uint32), ("index_type", c.c_uint32)]


Enable = c.CFUNCTYPE(c.c_int, c.c_void_p)
Blend = c.CFUNCTYPE(c.c_int, c.c_void_p, c.c_uint32, c.c_uint32)
Submit = c.CFUNCTYPE(c.c_int, c.c_void_p, c.POINTER(Rectangles))


class Target(c.Structure):
    _fields_ = [("size", c.c_uint32), ("context", c.c_void_p), ("enable", Enable),
                ("blend", Blend), ("submit", Submit)]


class ClientMask:
    def __init__(self, dll):
        self.dll = c.CDLL(str(dll.resolve()))
        self.draw = self.dll.opendrip_draw_hud_mask
        self.draw.argtypes = [c.POINTER(Mask), c.POINTER(Target)]
        self.draw_colors = self.dll.opendrip_draw_hud_post_colors
        self.draw_colors.argtypes = [c.POINTER(Mask), c.POINTER(Color), c.POINTER(Target)]
        self.target = Target(c.sizeof(Target), None, Enable(self.enable), Blend(self.blend), Submit(self.submit))
        self.color_target = Target(c.sizeof(Target), None, Enable(), Blend(), Submit(self.submit))

    def enable(self, _):
        self.trace.append(("enable",))
        return self.failure != "enable"

    def blend(self, _, source, destination):
        self.trace.append(("blend", source, destination))
        return self.failure != ("setup" if destination == 1 else "restore")

    def submit(self, _, batch):
        rectangle = batch.contents
        data = (rectangle.target, 0, rectangle.byte_count,
                record_bits(c.string_at(rectangle.instances, rectangle.byte_count)))
        self.trace.append(("submit", c.string_at(rectangle.matrix, 128), data,
                           rectangle.mode, rectangle.index_count, rectangle.index_type, 0, rectangle.count))
        return self.failure != "submit"

    def run(self, variant, width, height, rows, colors=None, failure=None):
        self.trace = []
        self.failure = failure
        data = (Row * len(rows))(*(Row(*row) for row in rows))
        mask = Mask(c.sizeof(Mask), variant, width, height, data, len(data), (c.c_double * 16)(*MATRIX))
        if colors is None:
            status = self.draw(c.byref(mask), c.byref(self.target))
        else:
            rgba = (Color * len(colors))(*(Color(*color) for color in colors)) if rows else None
            status = self.draw_colors(c.byref(mask), rgba, c.byref(self.color_target))
        assert status == (0 if failure is None else 4)
        return self.trace


def cases():
    yield 0, 200, 100, []
    yield 1, 200, 100, []
    rows = [(x, y, w, h, radius, corner, ordinary, post)
            for x, y, w, h, radius in [(0, 0, 12, 8, 4), (-12, 0, 12, 8, 2), (200, 100, 1, 1, 1),
                                       (-15, -1, 12, 8, -0.0), (2, -10, 12, 8, 3), (201, 2, 6, 6, 2),
                                       (0, 101, 8, 8, 3), (4, 4, -0.0, -0.0, -0.0)]
            for corner in (0, 255) for ordinary in (0, 7) for post in (0, 127)]
    yield 0, 200, 100, rows
    yield 2, 200, 100, rows
    for field in range(5):
        for value in (float("nan"), -float("inf"), float("inf")):
            row = [-0.0, -0.0, 12.0, 8.0, -0.0, 1, 1, 0]
            row[field] = value
            yield 0, 200, 100, [row]
    rng = random.Random(0)
    for _ in range(180):
        rows = [tuple(rng.uniform(-100, 200) for _ in range(5)) + tuple(rng.choice([0, 0, 19]) for _ in range(3))
                for _ in range(rng.randrange(30))]
        yield rng.choice([0, 1, 255]), rng.uniform(0, 300), rng.uniform(0, 300), rows


def color_cases():
    palette = [(0.125, 0.25, 0.5, 0.75), (1.0, -0.0, -0.125, 0.0),
               (float("nan"), float("inf"), -float("inf"), 1.25)]
    for index, (variant, width, height, rows) in enumerate(cases()):
        if len(rows) == 1:
            rows = [(*row[:-1], 255) for row in rows]
        colors = [palette[(index + row) % len(palette)] for row in range(len(rows))]
        yield variant, width, height, rows, colors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("image", type=Path, nargs="+")
    args = parser.parse_args()
    client = ClientMask(args.dll)
    assert client.draw(None, c.byref(client.target)) == 1
    assert client.draw_colors(None, None, c.byref(client.color_target)) == 1
    for case in ("enable", "setup", "restore", "submit"):
        trace = client.run(1, 200, 100, [(0, 0, 12, 8, 2, 1, 1, 0)], failure=case)
        assert trace[0] == ("enable",)
        if case == "enable":
            assert len(trace) == 1
        else:
            assert trace[-1] == ("blend", 1, 0x303)
    trace = client.run(0, 200, 100, [(0, 0, 12, 8, 2, 1, 0, 1)],
                       [(0.25, 0.5, 0.75, 1.0)], failure="submit")
    assert [event[0] for event in trace] == ["submit"]
    for path in args.image:
        image = path.read_bytes()
        model = ImageMask(image)
        for name, inputs in (("mask", cases()), ("post-color", color_cases())):
            count = 0
            for count, case in enumerate(inputs, 1):
                expected, actual = model.run(*case), client.run(*case)
                assert expected == actual, (name, count, case, expected, actual)
            print(f"{path}: {count} matching HUD {name} traces")
        ImageMask(image).verify_raster(image)
        print(f"{path}: mask and post-color GL blend bridge matched")


if __name__ == "__main__":
    main()
