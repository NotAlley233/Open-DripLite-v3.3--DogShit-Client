"""Replay module 14 GL callbacks and host forwarding against both images."""

import argparse
from itertools import product
from pathlib import Path
import struct
import subprocess
import sys

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP,
    UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from image_index import Image
from module_index import load_base


FOG, CULL, BLEND, TEXTURE = 0xB60, 0xB44, 0xBE2, 0xDE1
START = (0.9375,) * 3
MARK = (1.0 / 3.0,) * 3
END = (-0.0266666691750288, -0.0266666691750288, 0.0266666691750288)
POSITION = (3.25, -7.5, 2.0)
PALETTE = tuple((i / 16, (i + 1) / 16, (i + 2) / 16) for i in (1, 4, 7, 10, 13))
CONTEXT_MARK = 0x2C981288

TARGETS = {"e": 0x49EB18, "d": 0x49EB20, "t": 0x49EB28, "s": 0x49EB30,
           "c": 0x49EB38, "a": 0x49EB40, "q": 0x49EB48}
LEGACY = {"e": (0x32A70, 0x49EB70), "d": (0x32A70, 0x49EB70),
          "s": (0x32B40, 0x49EB80), "t": (0x32B40, 0x49EB80), "c": (0x32B40, 0x49EB80),
          "a": (0x32BB0, 0x49EB88), "q": (0x32BB0, 0x49EB88)}
MODERN = {"d": (0x35690, 0x49EB98), "e": (0x356C0, 0x49EBA0), "t": (0x356F0, 0x49EBA8),
          "q": (0x35760, 0x49EBB0), "s": (0x357F0, 0x49EBB8)}
STAGE = {"s": 8, "t": 9, "q": 10, "c": 11, "a": 11, "e": 12, "d": 13}
STAGE_ENTRY = {8: 0x7A040, 9: 0x7A140, 11: 0x7A410, 12: 0x7A550, 13: 0x7A490}


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def translation_key(vector):
    result = 0
    for value in vector:
        component = 0
        for byte in struct.pack("<f", value):
            component = component * 31 + byte
        result = result * 31 + component
    return result


def format_event(name, *values):
    return ":".join(map(str, (name, *values)))


class RenderSample(Sample):
    module = Sample.base + 0x10000
    table = Sample.base + 0x11000
    member = Sample.base + 0x12000
    buckets = Sample.base + 0x13000
    nodes = Sample.base + 0x14000
    records = Sample.base + 0x15000
    original_objects = Sample.base + 0x16000
    render_context = Sample.base + 0x17000
    allocations = Sample.base + 0x18000
    bucket_count = 7

    def __init__(self, image):
        super().__init__(image.data)
        self.version, = image.unpack("i", 0x49E208)
        self.targets = {operation: image.unpack("Q", address)[0] for operation, address in TARGETS.items()}
        slots = sorted({slot for _, slot in (*LEGACY.values(), *MODERN.values())})
        self.original_slots = {slot: image.unpack("Q", slot)[0] for slot in slots}
        base = load_base(image)
        for address, size in ((0x4655A8, 7), (0x4655F0, 7), (0x465638, 7), (0x469C98, 29)):
            self.put(f"{size}Q", address, *(pointer - base for pointer in image.unpack(f"{size}Q", address)))
        self.put("Q", 0x49EA48, self.table)
        self.put("Q", self.member, self.module)
        self.put("Q", self.member + 8, 0)
        for index, slot in enumerate(slots):
            object_address = self.original_objects + index * 0x20
            callback = self.exit + 0x100 + index * 0x10
            self.put("Q", slot, object_address)
            self.put("Q", object_address + 0x18, callback)
            self.stub(callback, self.forward)
        self.stub(0x4226E0, lambda *_: None)
        self.cpu.hook_add(UC_HOOK_CODE, self.collect, begin=0x7A6BD, end=0x7A6BD)
        for entry in (0x2DE20, 0x2E2F0, 0x2E390):
            self.observe(entry, "dispatch")
        for stage, entry in STAGE_ENTRY.items():
            self.observe(entry, format_event("stage", stage))
        for slot, name, registers, expected in (
            (0x48D600, "cap", (UC_X86_REG_RCX,), (0,)),
            (0x48D620, "cap", (UC_X86_REG_RCX,), (1,)),
            (0x48D688, "offset", (UC_X86_REG_XMM0, UC_X86_REG_XMM1), ()),
            (0x48D5C0, "color", (UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2), ()),
            (0x48D5C8, "white", (UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3), ()),
        ):
            callback = self.exit + (slot & 0xFFF) + 0x400
            self.put("Q", slot, callback)
            self.stub(callback, self.gl_logger(name, registers, expected))

    def observe(self, entry, event):
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.events.append(event), begin=entry, end=entry)

    def allocate(self, *_):
        size = self.reg(UC_X86_REG_RCX)
        assert size in (0x30, 0x38)
        self.cpu.mem_write(self.allocations, bytes(size))
        self.set(UC_X86_REG_RAX, self.allocations)

    def read32(self, register):
        return self.reg(register) & 0xFFFFFFFF

    def gl_logger(self, name, registers, tail):
        def log(*_):
            args = tuple(map(self.read32, registers))
            if name == "white":
                assert args == (bits(1.0),) * 4
                args = ()
            self.events.append(format_event(name, *args, *tail))
        return log

    def forward(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        assert (self.reg(UC_X86_REG_RCX), self.reg(UC_X86_REG_RDX)) == (self.window, self.context)
        operation, legacy = self.forward_operation
        if operation in ("e", "d"):
            arguments = (self.read32(UC_X86_REG_R8),)
            target = self.reg(UC_X86_REG_R9)
        else:
            classes = (self.read32(UC_X86_REG_XMM2), self.read32(UC_X86_REG_XMM3))
            wide = operation in ("a", "q")
            arguments = (*classes, self.get("I", stack + 0x28)[0])
            if wide:
                arguments += self.get("I", stack + 0x30)
            target, = self.get("Q", stack + (0x38 if wide else 0x30))
        if legacy:
            arguments += (target,)
        self.events.append(format_event("forward", *arguments))

    def collect(self, *_):
        self.events.append("collect")
        self.set(UC_X86_REG_RIP, 0x7A651)

    def subscribe(self, stage, present):
        self.put("B", self.table + 0x1C8 + stage, present)
        self.put("2Q", self.table + 0x18 * stage, self.member, self.member + 8 if present else self.member)

    def reset(self):
        self.cpu.mem_write(self.module, bytes(0xE0))
        self.put("Q", self.module, 0x469C98)
        self.put("Q", 0x465210, 0x49E208)
        self.put("i", 0x49E208, self.version)
        self.put("B", 0x49EB60, 1)
        self.put("Q", 0x49EAD8, self.render_context)
        self.put("I", self.render_context + 0x20, CONTEXT_MARK)
        for stage in sorted(set(STAGE.values())):
            self.subscribe(stage, stage != 10)
        self.saved = {}
        self.events = []

    def add(self, vector, flags):
        key = translation_key(vector)
        self.saved[key] = flags
        self.cpu.mem_write(self.buckets, bytes(self.bucket_count * 8))
        self.put("4Q", self.module + 0x98, self.buckets, self.bucket_count, self.nodes, len(self.saved))
        keys = sorted(self.saved, key=lambda value: value % self.bucket_count)
        previous = self.module + 0xA8
        last_bucket = -1
        for index, key in enumerate(keys):
            node = self.nodes + 0x28 * index
            record = self.records + 8 * index
            bucket = key % self.bucket_count
            if bucket != last_bucket:
                self.put("Q", self.buckets + bucket * 8, previous)
            self.put("5Q", node, node + 0x28 if index + 1 < len(keys) else 0, key, key, record, 0)
            self.put("I4B", record, index, *self.saved[key])
            previous, last_bucket = node, bucket

    def options(self, flags):
        self.put("2B", self.config + 0x184, *flags[:2])
        self.put("B", self.config + 0x695, flags[2])
        self.put("B", self.config + 0x6AA, flags[3])
        for address, color in zip((0x188, 0x194, 0x698, 0x6AC, 0x688), PALETTE):
            self.put("3f", self.config + address, *color)

    def invoke(self, entry):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.cpu.emu_start(entry, self.exit, count=50_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, f"replay failed at {entry:#x}"

    def lifecycle(self, operation):
        self.events = []
        self.set(UC_X86_REG_RCX, self.module)
        self.invoke({"r": 0x79EE0, "x": 0x7B200}[operation])
        self.saved.clear()
        assert self.get("Q", self.module + 0xB0) == (0,)
        assert self.get("2Q", self.module + 0xC0) == (0, 0)
        assert self.get("4B", self.module + 0xD0) == (0, 0, 0, 0)
        return self.events

    def wrapper(self, operation, arguments, legacy, target):
        self.events = []
        self.forward_operation = operation, legacy
        entry, _ = (LEGACY if legacy else MODERN)[operation]
        self.set(UC_X86_REG_RCX, self.window)
        self.set(UC_X86_REG_RDX, self.context)
        if operation in ("e", "d"):
            self.set(UC_X86_REG_R8, arguments[0])
            self.set(UC_X86_REG_R9, target)
            forwarded = arguments
        else:
            forwarded = tuple(map(bits, arguments))
            for register, value in zip((UC_X86_REG_XMM2, UC_X86_REG_XMM3), forwarded[:2]):
                self.set(register, value)
            for index, value in enumerate(forwarded[2:]):
                self.put("I", self.stack + 0x28 + 8 * index, value)
            self.put("Q", self.stack + 0x18 + 8 * len(arguments), target)
        if legacy:
            forwarded += (target,)
        self.invoke(entry)
        forward_event = format_event("forward", *forwarded)
        forwards_last = legacy and operation in ("e", "d") and arguments != (0x100,)
        order = [event for event in self.events if event in (forward_event, "dispatch")]
        assert order == (["dispatch", forward_event] if forwards_last else [forward_event, "dispatch"])
        assert self.events[-1 if forwards_last else 0] == forward_event, (operation, self.events)
        assert self.events.count(forward_event) == 1
        stages = [int(event[6:]) for event in self.events if event.startswith("stage:")]
        return [event for event in self.events if event not in order and not event.startswith("stage:")], stages


class Trace:
    def __init__(self, sample):
        self.sample = sample
        self.inputs = []
        self.outputs = []
        self.actions = 0
        self.no_dispatch = 0

    def add(self, command, events=()):
        self.inputs.append(" ".join(map(str, command)))
        self.outputs.append(list(events))

    def reset(self, flags=(1, 1, 1, 1), version=15):
        self.sample.reset()
        self.sample.put("i", 0x49E208, version)
        self.version = version
        self.add(("z",))
        self.options(flags)

    def options(self, flags):
        self.sample.options(flags)
        self.add(("o", *flags, *(bits(component) for color in PALETTE for component in color)))

    def remember(self, vector=POSITION, flags=(1, 0, 0, 0)):
        self.sample.add(vector, flags)
        self.add(("m", *map(bits, vector), *flags))

    def event(self, operation, *arguments, legacy=True, gate=True, target=None):
        if target is None:
            target = self.sample.targets[operation]
        actual, stages = self.sample.wrapper(operation, arguments, legacy, target)
        assert stages == ([STAGE[operation]] if gate else []), (operation, arguments, stages, gate)
        self.actions += 1
        if gate:
            if operation in ("t", "s"):
                command = (operation, *map(bits, arguments))
            elif operation in ("c", "a"):
                command = ("c",)
            elif operation == "e":
                command = (operation, *arguments)
            else:
                assert operation == "d"
                command = (operation, *arguments, self.version)
        else:
            assert actual == [], (operation, arguments, actual)
            self.no_dispatch += 1
            command = ("n",)
        self.add(command, actual)
        return actual

    def lifecycle(self, operation):
        self.add((operation,), self.sample.lifecycle(operation))

    def compare(self, executable):
        result = subprocess.run([str(executable.resolve())], input="\n".join(self.inputs) + "\n",
                                check=True, text=True, capture_output=True)
        observed = [line.split() for line in result.stdout.splitlines()]
        assert len(observed) == len(self.outputs), (len(observed), len(self.outputs))
        for index, (actual, expected) in enumerate(zip(observed, self.outputs)):
            assert actual == expected, (index, self.inputs[index], actual, expected, self.inputs[max(0, index - 8):index])


def render_paths(trace):
    for options in product((0, 1), repeat=4):
        for record in product((0, 1), repeat=4):
            trace.reset(options)
            trace.remember(flags=record)
            trace.event("t", *POSITION)
            trace.event("s", *START)
            trace.event("c", 0.75, 0.5, 0.25)
            trace.event("a", 0.25, 0.5, 0.75, 0.125)
            trace.event("s", *MARK)
            trace.event("d", BLEND)
            trace.event("s", *END)
            trace.event("c", 0.25, 0.5, 0.75)

    for version, cleanup, argument in product((13, 15), ("d", "e"), (CULL, TEXTURE, BLEND, 0x100)):
        for marker in (False, True):
            trace.reset(version=version)
            trace.remember()
            trace.event("t", *POSITION)
            trace.event("s", *START)
            if marker:
                trace.event("s", *MARK)
            trace.event(cleanup, argument)
            trace.event("a", 1.0, 1.0, 1.0, 1.0)
            trace.lifecycle("x")

    for finish in ("r", "x"):
        trace.reset()
        assert trace.event("e", FOG) == ["collect"]
        trace.remember()
        trace.remember((5.0, -7.5, 2.0), (0, 1, 1, 1))
        assert trace.event("e", FOG) == []
        trace.event("t", *POSITION)
        trace.event("t", -0.0, 0.0, 0.0)
        trace.event("t", 2.5, 1.5, 3.5)
        trace.event("s", float("nan"), START[1], START[2])
        trace.event("s", START[0] + 2 ** -24, *START[1:])
        trace.event("s", *START)
        trace.event("t", 5.0, -7.5, 2.0)
        trace.event("a", 0.25, 0.5, 0.75, 0.125)
        trace.options((0, 0, 0, 0))
        trace.event("s", *MARK)
        trace.event("d", BLEND)
        trace.lifecycle(finish)
        trace.event("t", *POSITION)
        trace.event("s", *START)
        assert trace.event("e", FOG) == ["collect"]


def wrapper_gates(trace):
    sample = trace.sample
    for gate in ("valid", "version", "context", "marker", "enabled", "target", "subscription"):
        trace.reset(version=37 if gate == "version" else 36)
        trace.remember()
        trace.event("t", *POSITION, gate=gate != "version")
        if gate == "context":
            sample.put("Q", 0x49EAD8, 0)
        if gate == "marker":
            sample.put("I", sample.render_context + 0x20, CONTEXT_MARK + 1)
        if gate == "enabled":
            sample.put("B", 0x49EB60, 0)
        if gate == "subscription":
            for operation in ("s", "c", "e", "d"):
                sample.subscribe(STAGE[operation], False)
        for operation, arguments in (("s", START), ("c", (1, 1, 1)), ("a", (1, 1, 1, 0.25)),
                                     ("e", (CULL,)), ("d", (BLEND,))):
            trace.event(operation, *arguments, gate=gate == "valid",
                        target=0x123456 if gate == "target" else None)

    if sample.version >= 37:
        assert all(sample.original_slots[slot] == 0 for _, slot in MODERN.values())
        trace.reset(version=sample.version)
        trace.remember()
        for operation, arguments in (("t", POSITION), ("s", START), ("q", (11, 1, 0, 0)),
                                     ("e", (FOG,)), ("d", (BLEND,))):
            trace.event(operation, *arguments, legacy=False, gate=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("images", type=Path, nargs=2)
    args = parser.parse_args()
    for path in args.images:
        trace = Trace(RenderSample(Image(path)))
        render_paths(trace)
        wrapper_gates(trace)
        trace.compare(args.trace)
        print(f"{path.parent.name}: {trace.actions} GL wrapper calls, {trace.no_dispatch} dispatch-gate cases, "
              f"{len(trace.inputs)} C++ comparisons")


if __name__ == "__main__":
    main()
