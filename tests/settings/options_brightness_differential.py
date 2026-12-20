"""Compare the DLL's gamma-only path with both memory images under Unicorn."""

import argparse
import ctypes as c
import math
from pathlib import Path
import random
import struct

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, Uc
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RSP,
    UC_X86_REG_XMM0, UC_X86_REG_XMM2,
)


def bits(value):
    return struct.pack("<f", value)


def observed(value):
    return "NaN" if math.isnan(value) else bits(value)


def check_equal(actual, expected, *context):
    if actual != expected:
        raise AssertionError((*context, expected, actual))


class Sample:
    config = 0x200000
    state = config + 0x1000
    frame = config + 0x2000
    phase = frame + 0x100
    holder = frame + 0x200
    wrapper = frame + 0x300
    service = frame + 0x600
    vtable = frame + 0x700
    read_entry = frame + 0x800
    write_entry = frame + 0x810
    finish = frame + 0x820
    stack = config + 0x8000

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        for page in (0x9F000, 0x465000, 0x46B000):
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, image[page:page + 0x1000])
        self.cpu.mem_map(self.config, 0xA000)
        self.put("Q", 0x465688, self.config + 0xFF0)
        self.put("Q", self.config + 0xFF0, self.config)
        self.put("Q", self.frame + 0x10, self.holder)
        self.put("Q", self.frame + 0x18, self.holder + 8)
        self.put("Q", self.frame + 0x28, self.holder + 16)
        self.put("Q", self.holder + 16, self.wrapper)
        self.put("Q", self.wrapper, self.service)
        self.put("Q", self.wrapper + 8, self.wrapper)
        self.put("Q", self.service, self.vtable)
        self.put("Q", self.vtable + 0x20, self.read_entry)
        self.put("Q", self.vtable + 0x28, self.write_entry)
        self.cpu.mem_write(self.read_entry, b"\xc3")
        self.cpu.mem_write(self.write_entry, b"\xc3")
        self.cpu.hook_add(UC_HOOK_CODE, self.settings_call,
                          begin=self.read_entry, end=self.write_entry)

    def put(self, fmt, addr, value):
        self.cpu.mem_write(addr, struct.pack("<" + fmt, value))

    def settings_call(self, cpu, address, size, userdata):
        if address == self.read_entry:
            self.trace.append(("read", observed(self.value)))
            cpu.reg_write(UC_X86_REG_XMM0, int.from_bytes(bits(self.value), "little"))
        else:
            check_equal(address, self.write_entry)
            packed = (cpu.reg_read(UC_X86_REG_XMM2) & 0xFFFFFFFF).to_bytes(4, "little")
            (self.value,) = struct.unpack("<f", packed)
            self.trace.append(("write", observed(self.value)))

    def start(self, value):
        self.put("f", self.state + 0xA88, -1.0)
        self.put("f", self.state + 0xA8C, -1.0)
        self.put("f", self.wrapper + 0x2A8, value)
        self.value = value

    def invoke(self, rva):
        self.trace = []
        rsp = self.stack + 8
        self.put("Q", rsp, self.finish)
        self.cpu.reg_write(UC_X86_REG_RSP, rsp)
        self.cpu.reg_write(UC_X86_REG_RCX, self.state)
        self.cpu.reg_write(UC_X86_REG_RDX, self.frame)
        self.cpu.reg_write(UC_X86_REG_R8, self.phase)
        self.cpu.emu_start(rva, self.finish, count=400)
        check_equal(self.cpu.reg_read(UC_X86_REG_RSP), rsp + 8, hex(rva))

    def call(self, rva):
        self.invoke(rva)
        if any(event == "write" for event, _ in self.trace):
            (cache,) = struct.unpack("<f", self.cpu.mem_read(self.wrapper + 0x2A8, 4))
            check_equal(observed(cache), observed(self.value))
        return self.trace

    def update(self, enabled, elapsed, phase, player, world, settings):
        self.put("B", self.config + 0x6BF, enabled)
        self.put("d", self.frame + 0x70, elapsed)
        self.put("i", self.phase, phase)
        self.put("Q", self.holder, world)
        self.put("Q", self.holder + 8, player)
        self.put("Q", self.holder + 16, self.wrapper if settings else 0)
        return self.call(0x9F230)

    def stop(self):
        self.put("Q", self.holder + 16, self.wrapper)
        return self.call(0x9FB40)


class ReplacementSample(Sample):
    replacement = Sample.frame + 0x1000

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", self.replacement, self.service)
        self.put("Q", self.replacement + 8, self.replacement)
        self.values = {self.wrapper: 0.5, self.replacement: 0.75}

    def cache(self, wrapper):
        return self.cpu.mem_read(wrapper + 0x2A8, 4)

    def gradient(self):
        return struct.unpack("<ff", self.cpu.mem_read(self.state + 0xA88, 8))

    def settings_call(self, cpu, address, size, userdata):
        receiver = cpu.reg_read(UC_X86_REG_RDX)
        if address == self.read_entry:
            value = self.values[receiver]
            self.trace.append(("read", receiver, value))
            cpu.reg_write(UC_X86_REG_XMM0, int.from_bytes(bits(value), "little"))
        else:
            check_equal(address, self.write_entry)
            packed = (cpu.reg_read(UC_X86_REG_XMM2) & 0xFFFFFFFF).to_bytes(4, "little")
            (value,) = struct.unpack("<f", packed)
            self.trace.append(("write", receiver, value, self.gradient(), self.cache(receiver)))
            # The synthetic writer leaves the live receiver untouched and returns zero.
            cpu.reg_write(UC_X86_REG_RAX, 0)

    def call(self, rva):
        self.invoke(rva)
        return self.trace


def check_replacement(image):
    sample = ReplacementSample(image)
    first, second = sample.wrapper, sample.replacement
    sample.start(0.5)
    for wrapper in (first, second):
        sample.put("I", wrapper + 0x2A8, 0x7F7FFFFF)
    unread = sample.cache(first)

    check_equal(sample.update(1, 0.125, 3, 1, 1, 1), [
        ("read", first, 0.5), ("write", first, 1.75, (0.5, 1.75), unread),
    ])
    check_equal(sample.cache(first), bits(1.75))

    sample.wrapper = second
    check_equal(sample.update(1, 2.0, 3, 1, 1, 1), [
        ("write", second, 21.75, (0.5, 21.75), unread),
    ])
    check_equal(sample.cache(second), bits(21.75))
    check_equal(sample.update(1, 0.125, 3, 1, 1, 1), [
        ("read", second, 0.75), ("write", second, 15.0, (0.5, 21.75), bits(21.75)),
    ])
    check_equal(sample.cache(second), bits(15.0))

    check_equal(sample.stop(), [("write", second, 0.5, (0.5, 21.75), bits(15.0))])
    check_equal(sample.cache(first), bits(1.75))
    check_equal(sample.cache(second), bits(0.5))
    check_equal(sample.gradient(), (-1.0, -1.0))
    check_equal(sample.stop(), [])


Read = c.CFUNCTYPE(c.c_int, c.c_void_p, c.POINTER(c.c_float))
Write = c.CFUNCTYPE(c.c_int, c.c_void_p, c.c_float)


class Host(c.Structure):
    _fields_ = [("size", c.c_uint32), ("state", c.c_void_p), ("read", Read), ("write", Write)]


class Frame(c.Structure):
    _fields_ = [("size", c.c_uint32), ("phase", c.c_int32), ("elapsed", c.c_double),
                ("player", c.c_int32), ("world", c.c_int32), ("settings", c.c_int32),
                ("enabled", c.c_int32)]


class Client:
    def __init__(self, path):
        self.dll = c.CDLL(str(path.resolve()))
        self.dll.opendrip_start.argtypes = [c.POINTER(Host)]
        self.dll.opendrip_frame.argtypes = [c.POINTER(Frame)]
        self.dll.opendrip_stop.argtypes = []
        self.host = Host(c.sizeof(Host), None, Read(self.read), Write(self.write))

    def read(self, _state, out):
        self.trace.append(("read", observed(self.value)))
        out[0] = self.value
        return 1

    def write(self, _state, value):
        self.trace.append(("write", observed(value)))
        self.value = value
        return 1

    def start(self, value):
        self.value = value
        check_equal(self.dll.opendrip_start(c.byref(self.host)), 0, "opendrip_start")

    def update(self, enabled, elapsed, phase, player, world, settings):
        frame = Frame(c.sizeof(Frame), phase, elapsed, player, world, settings, enabled)
        self.trace = []
        check_equal(self.dll.opendrip_frame(c.byref(frame)), 0, "opendrip_frame")
        return self.trace

    def stop(self):
        self.trace = []
        check_equal(self.dll.opendrip_stop(), 0, "opendrip_stop")
        return self.trace


def compare(sample, client):
    initial = [-1.0, -0.0, 0.5, 1.0, 15.0, 19.0, float("nan"), float("inf"), -float("inf")]
    elapsed = [-2.0, -0.0, 0.0, 0.125, 2.0, float("nan"), float("inf"), -float("inf")]
    rng = random.Random(0)
    comparisons = 0
    for start in initial:
        for step in elapsed:
            for model in (sample, client):
                model.start(start)
            events = [(1, step, 3, 1, 1, 1)] * 2 + [(0, step, 3, 1, 1, 1)] * 2
            for _ in range(8):
                events.append((rng.randrange(2), rng.uniform(-3.0, 3.0),
                               rng.choice([1, 3, 3, 3]), 1, rng.choice([0, 1, 1]), 1))
            for args in events:
                expected, actual = sample.update(*args), client.update(*args)
                check_equal(actual, expected, start, step, args)
                comparisons += 1
            expected, actual = sample.stop(), client.stop()
            check_equal(actual, expected, start, step)
            comparisons += 1
    return comparisons


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("image", type=Path, nargs="+")
    args = parser.parse_args()
    client = Client(args.dll)
    for path in args.image:
        image = path.read_bytes()
        sample = Sample(image)
        print(f"{path}: {compare(sample, client)} matching callback traces")
        check_replacement(image)
        print(f"{path}: wrapper replacement, live reads and zero-return writes verified")


if __name__ == "__main__":
    main()
