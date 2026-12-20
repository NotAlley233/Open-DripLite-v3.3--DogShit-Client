"""Compare module #44 state transitions with both original memory captures."""

import argparse
import sys
from dataclasses import dataclass, replace
from pathlib import Path
import random
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


@dataclass(frozen=True)
class Frame:
    valid: int = 1
    local_hurt: int = 0
    age: int = 115
    last_attack: int = 100
    has_nearest: int = 1
    nearest_id: int = 37
    nearest_hurt: int = 0
    crosshair: int = 1
    override_hurt: int = 0
    threshold: int = 0
    animate: int = 1

    def command(self):
        return ("step", self.valid, self.local_hurt, self.age, self.last_attack,
                self.has_nearest, self.nearest_id, self.nearest_hurt, self.crosshair,
                self.override_hurt, self.threshold, self.animate)


class Module44Sample(Sample):
    module = Sample.heap
    player = module + 0x400
    nearest = module + 0x800
    world = module + 0xc00
    settings = module + 0xd00
    hit_host = module + 0xe00
    entity_bridge = module + 0x1600
    hit_bridge = module + 0x1a00
    jni = module + 0x2000
    registry = module + 0x2400
    holders = Sample.context + 0x200
    selected = Sample.context + 0x240
    jni_table = Sample.vtable + 0x400
    reference_table = Sample.vtable + 0x900
    hit_table = Sample.vtable + 0xa00
    player_handle, nearest_handle, hit_handle, override_handle, client_handle = range(0x201, 0x206)
    hit_result_handle = 0x206

    def __init__(self, data, indirect):
        super().__init__(data)
        self.indirect = indirect
        capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        self.put("Q", 0x465210, 0x49e208)
        assert self.get("i", 0x49e208)[0] in (15, 54)
        self.module_table = self.get("Q", 0x4678c8)[0] - capture_base + 0x10
        assert self.module_table == 0x46acc0
        for table, entries in (
            (self.module_table, {0x20: 0x88b60, 0x30: 0x88b90, 0x38: 0x88520, 0x70: 0x88a70}),
            (0x470e30, {0xa0: 0xf2e60, 0xc0: 0xf2f10, 0x198: 0xf3db0,
                        0x1a0: 0xf3de0, 0x1c8: 0xf3fb0, 0x380: 0xf5740}),
            (0x471d50, {0x128: 0x265350}),
            (0x469a58, {0x10: 0x763f0}),
        ):
            for slot, entry in entries.items():
                assert self.get("Q", table + slot)[0] - capture_base == entry
                self.put("Q", table + slot, entry)

        for index, offset in enumerate((0x18, 0x10, 0x28, 8)):
            self.put("Q", self.context + offset, self.holders + index * 8)
        self.put("Q", self.holders + 0x18, self.window)
        self.put("Q", 0x4a4ed8, self.registry)
        self.put("Q", self.registry + 3 * 8, self.entity_bridge)
        self.put("Q", self.registry + 0x80, self.hit_bridge)
        self.put("Q", self.jni, self.jni_table)
        self.put("Q", self.jni + 0x18, self.jni)
        self.put("2Q", self.entity_bridge, 0x470e30, self.jni)
        for offset in (0x1d0, 0x1d8, 0x1e0, 0x290):
            self.put("Q", self.entity_bridge + offset, offset)
        self.put("Q", self.hit_bridge, self.hit_table)
        self.put("Q", self.hit_host, 0x471d50)
        self.put("Q", self.hit_host + 8, self.jni)
        self.put("Q", self.hit_host + 0x48, 0x48)
        for wrapper, bridge, handle in ((self.window, self.hit_host, self.client_handle),
                                         (self.player, self.entity_bridge, self.player_handle),
                                         (self.nearest, self.entity_bridge, self.nearest_handle)):
            reference = wrapper + 0x280
            self.put("3Q8xB", wrapper, bridge, handle if not indirect else 0, reference, indirect)
            self.put("2Q", reference, self.reference_table, handle)

        for index, (slot, callback) in enumerate((
            (self.jni_table + 0x2f8, self.read_crosshair),
            (self.jni_table + 0x320, self.read_int),
            (self.jni_table + 0xc0, self.same_object),
            (self.jni_table + 0xb8, self.delete_local_ref),
            (self.hit_table + 0x18, self.hit_entity),
            (self.hit_table + 0x28, self.hit_kind),
            (self.reference_table + 0x20, self.reference),
        )):
            address = self.exit + 0x100 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, callback)
        self.stub(0xe8d90, self.select_target)
        self.stub(0xf5740, self.swing)
        self.stub(0x4238d0, self.free_wrapper)
        self.cpu.hook_add(UC_HOOK_CODE, self.mark_helper, begin=0x88310, end=0x88310)
        self.reset()

    def reset(self):
        self.put("Q", self.module, self.module_table)
        # Initial state stores at 0x48ecd..0x48f01.
        self.cpu.mem_write(self.module + 0x94, bytes(0x20))
        self.put("i", self.module + 0xa8, -1)

    def args(self):
        return tuple(self.reg(register) for register in
                     (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))

    def answer(self, value):
        self.set(UC_X86_REG_RAX, value & ((1 << 64) - 1))

    def allocate(self, *_):
        size = self.reg(UC_X86_REG_RCX)
        assert size in (0x60, 0x1b8)
        address = self.allocations[size]
        self.cpu.mem_write(address, bytes(size))
        self.answer(address)

    def free_wrapper(self, *_):
        assert self.args()[0] in self.allocations.values()

    def mark_helper(self, *_):
        self.helpers += 1

    def reference(self, *_):
        reference = self.args()[0]
        assert self.indirect
        assert reference in (self.window + 0x280, self.player + 0x280, self.nearest + 0x280)
        handle, = self.get("Q", reference + 8)
        self.references.append(handle)
        self.answer(handle)

    def select_target(self, *_):
        output, frame, *_ = self.args()
        assert frame == self.context
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == 0x42340000  # 45.0f
        assert self.reg(UC_X86_REG_XMM3) & 0xffffffff == 0x40e00000  # 7.0f
        flags, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        assert self.get("i", flags) == (2,)
        self.put("2Q", output, self.nearest if self.frame.has_nearest else 0, 0)
        self.answer(output)

    def read_crosshair(self, *_):
        assert self.args()[:3] == (self.jni, self.client_handle, 0x48)
        self.actions.append("C")
        # The callback expects a hit-result wrapper even when the result is a miss.
        self.answer(self.hit_result_handle)

    def hit_entity(self, *_):
        assert self.args()[:2] == (self.hit_bridge, self.hit_result_handle)
        self.answer(self.override_handle if self.non_entity else (0, self.hit_handle, self.override_handle)[
            self.frame.crosshair])

    def hit_kind(self, *_):
        assert self.args()[:2] == (self.hit_bridge, self.hit_result_handle)
        self.answer(1 if self.non_entity else 2)

    def same_object(self, *_):
        jni, hit, nearest, _ = self.args()
        assert jni == self.jni and nearest == self.nearest_handle
        assert hit in (self.hit_handle, self.override_handle)
        self.answer(hit == self.hit_handle)

    def delete_local_ref(self, *_):
        jni, handle, *_ = self.args()
        assert jni == self.jni and handle in (self.hit_handle, self.override_handle)

    def read_int(self, *_):
        jni, handle, field, _ = self.args()
        assert jni == self.jni
        self.field_reads.append((handle, field))
        self.answer(self.values[handle, field])

    def swing(self, *_):
        assert self.args()[:2] == (self.entity_bridge, self.player_handle)
        self.actions.append("S")

    def call(self, address, rcx, rdx=0, r8=0, r9=0):
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, rcx),
                                (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8), (UC_X86_REG_R9, r9)):
            self.set(register, value)
        self.cpu.emu_start(address, self.exit, count=2000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, hex(self.reg(UC_X86_REG_RIP))
        return self.reg(UC_X86_REG_RAX) & 0xff

    def dispatch(self, slot, *args):
        entry, = self.get("Q", self.module_table + slot)
        return self.call(entry, self.module, *args)

    def prepare(self, frame, *, cold=True, references=7, non_entity=False):
        self.frame = frame
        self.non_entity = non_entity
        self.actions, self.field_reads, self.references = [], [], []
        self.helpers = 0
        self.allocations = {0x60: self.module + 0x2800, 0x1b8: self.module + 0x2900}
        self.put("2Q", self.window + 0xc0, 0, 0)
        for index, wrapper in enumerate((self.player, self.world, self.settings)):
            self.put("Q", self.holders + index * 8, wrapper if references & (1 << index) else 0)
        self.put("B", self.context + 0x64, frame.valid)
        self.put("B", self.config + 0x5f8, frame.animate)
        self.put("i", self.config + 0x5fc, frame.threshold)
        self.values = {
            (self.player_handle, 0x290): frame.last_attack,
            (self.player_handle, 0x1e0): frame.age,
            (self.player_handle, 0x1d8): frame.local_hurt,
            (self.nearest_handle, 0x1d0): frame.nearest_id,
            (self.nearest_handle, 0x1d8): frame.nearest_hurt,
            (self.override_handle, 0x1d8): frame.override_hurt,
        }
        for wrapper, handle, offset, field in (
            (self.player, self.player_handle, 0xc8, 0x290), (self.player, self.player_handle, 0xd0, 0x1e0),
            (self.player, self.player_handle, 0xdc, 0x1d8), (self.nearest, self.nearest_handle, 0xe0, 0x1d0),
            (self.nearest, self.nearest_handle, 0xdc, 0x1d8),
        ):
            self.put("i", wrapper + offset, -1 if cold else self.values[handle, field])

    def state(self):
        blocked, release_consumed = self.get("2B", self.module + 0x94)
        zero_frames, zero_match, auxiliary, third_flag, unblocked, event_frames, hurt, swing = self.get(
            "I4BIBB", self.module + 0x98)
        assert auxiliary == third_flag == 0
        tracked_id, tracked_hurt, hits = self.get("2iI", self.module + 0xa8)
        return (blocked, release_consumed, zero_frames, zero_match, unblocked, event_frames,
                hurt, swing, tracked_id, tracked_hurt, hits)

    def step(self, frame, *, cold=True, references=7, non_entity=False):
        self.prepare(frame, cold=cold, references=references, non_entity=non_entity)
        self.dispatch(0x38, self.context)
        assert self.helpers == int(bool(frame.valid) and references == 7)
        if not self.indirect:
            assert not self.references
        return (*self.state(), "".join(self.actions) or "-")

    def run(self, operation, index):
        if isinstance(operation, Frame):
            return self.step(operation, cold=bool(index % 2) != self.indirect)
        if operation[0] == "key":
            _, key, pressed = operation
            # Vary the previous-state bit, which this virtual slot ignores.
            result = self.dispatch(0x70, key, index % 2, pressed)
        elif operation[0] == "deactivate":
            self.dispatch(0x30, self.context)
            result = "-"
        else:
            raise ValueError(operation)
        return (*self.state(), result)

    def verify_independent_paths(self):
        self.put("B", self.config + 0x5f0, 1)
        self.put("i", self.config + 0x5f4, -987)
        self.dispatch(0x20)
        assert self.get("iB", self.module + 0x80) == (-987, 1)

        self.prepare(Frame(), cold=True)
        self.put("2Q", self.selected, self.nearest, 0)
        self.put("2iI", self.module + 0xa8, 37, -3, 0xffffffff)
        self.call(0x88310, self.module, self.context, self.selected)
        assert self.get("2iI", self.module + 0xa8) == (37, 0, 0)
        assert self.field_reads == [(self.player_handle, 0x1d8), (self.nearest_handle, 0x1d0),
                                    (self.player_handle, 0x1e0), (self.player_handle, 0x290),
                                    (self.nearest_handle, 0x1d8)]
        if self.indirect:
            assert self.references == [handle for handle, _ in self.field_reads]
        self.field_reads.clear()
        self.call(0x88310, self.module, self.context, self.selected)
        assert not self.field_reads

        self.cpu.mem_write(self.module + 0x94, bytes([0x6a] * 0x20))
        before = self.cpu.mem_read(self.module + 0x94, 0x20)
        before[:2] = b"\0" * 2
        before[0x08:0x0b] = b"\0" * 3
        self.dispatch(0x30, self.context)
        assert self.cpu.mem_read(self.module + 0x94, 0x20) == before
        self.reset()

        self.put("2B", self.module + 0xa4, 1, 1)
        for references in (3, 5, 6, 0):
            self.put("2iI", self.module + 0xa8, 42, 5, 2)
            assert self.step(Frame(), references=references) == (0, 0, 0, 0, 0, 0, 1, 0, -1, 0, 0, "-")
        self.reset()

        for hurt in (0, 1, 2):
            result = self.step(Frame(crosshair=0, nearest_hurt=hurt), non_entity=True)
        assert result == (1, 0, 0, 0, 0, 0, 0, 0, 37, 2, 2, "C")
        self.reset()


def cases():
    key_down = ("key", 1, 1)
    key_up = ("key", 1, 0)
    deactivate = ("deactivate",)
    frame = Frame()

    yield "initialization", ("reset",)
    yield "other button", ("key", 2, 1)
    yield "unblocked press", key_down
    yield "unblocked release coalesces", key_up
    yield "first target", frame
    yield "one rise", replace(frame, nearest_hurt=1)
    yield "second rise enables blocking", replace(frame, nearest_hurt=2)
    yield "blocked press schedules animation", key_down
    yield "repeat blocked press", key_down
    yield "first blocked release consumed", key_up
    yield "duplicate release forwarded", key_up
    yield "crosshair read before animation", replace(frame, nearest_hurt=2)
    yield "blocked press without animation", key_down
    yield "animation setting disabled", replace(frame, nearest_hurt=2, animate=0)
    yield "hurt equals threshold", replace(frame, nearest_hurt=2, threshold=2)
    yield "a blocked release is allowed again after the gate clears", key_up
    for index in range(7):
        yield f"zero target hurt frame {index}", frame
    yield "empty crosshair clears the zero-hurt run", replace(frame, crosshair=0)
    yield "same-object match restarts zero-hurt run", frame
    yield "negative hurt counts as zero for the match path", replace(frame, nearest_hurt=-1)
    yield "different entity can block with a higher hurt value", replace(frame, crosshair=2, override_hurt=1)
    yield "different entity cannot set zero-hurt match", replace(frame, crosshair=2, override_hurt=0)
    yield "different entity at threshold", replace(frame, crosshair=2, override_hurt=4, threshold=4)
    yield "different entity over threshold", replace(frame, crosshair=2, override_hurt=5, threshold=4)
    yield "blocked press before local hurt", key_down
    yield "local hurt latches while blocking otherwise applies", replace(frame, local_hurt=8, nearest_hurt=3)
    yield "local hurt latch outlasts zero local hurt on match branch", frame
    yield "local hurt nine resets rise count and preserves latch", replace(frame, local_hurt=9, nearest_hurt=4)
    yield "local hurt eight allows rise count", replace(frame, local_hurt=8, nearest_hurt=1)
    yield "same target requires two new rises", replace(frame, nearest_hurt=2)
    yield "age difference sixteen clears the count", replace(frame, age=116, nearest_hurt=3)
    yield "age difference fifteen allows a rise", replace(frame, age=115, nearest_hurt=3)
    yield "signed age difference wraps", replace(frame, age=-2147483648, last_attack=2147483647,
                                                 nearest_hurt=4)
    yield "new target keeps stored hurt value", replace(frame, nearest_id=38, nearest_hurt=5)
    yield "falling hurt on new target does not count", replace(frame, nearest_id=38, nearest_hurt=3)
    yield "target identifier sentinel clears counting", replace(frame, nearest_id=-1, nearest_hurt=4)
    yield "sentinel never accumulates", replace(frame, nearest_id=-1, nearest_hurt=5)
    yield "missing candidate resets tracking", replace(frame, has_nearest=0, local_hurt=9)
    yield "invalid frame resets tracking", replace(frame, valid=0)

    yield "initialize event-count sequence", ("reset",)
    for value in (0, 1, 2):
        yield f"acquire and count rising candidate {value}", replace(frame, nearest_hurt=value, threshold=2)
    for index in range(4):
        yield f"unblocked press {index + 1}", key_down
        yield f"unblocked release {index + 1}", key_up
        yield f"count unblocked input frame {index + 1}", replace(frame, nearest_hurt=2, threshold=2)
    yield "release when blocked", key_up
    yield "queue animation before deactivate", key_down
    yield "partially clears module state", deactivate
    yield "unblocked input after deactivate", key_up
    yield "resume preserves queued animation and tracking", replace(frame, nearest_hurt=2)
    yield "rearm after resume", key_down
    yield "invalid frame drops queued animation", replace(frame, valid=0)

    rng = random.Random(44)
    for index in range(384):
        if index % 48 == 0:
            yield f"initialize generated sequence {index}", ("reset",)
        if index % 19 == 0:
            yield f"deactivate generated sequence {index}", deactivate
        yield f"generated key {index}", ("key", rng.choice((1, 1, 1, 2, 65)), rng.randrange(2))
        yield f"generated frame {index}", Frame(
            valid=int(index % 31 != 0), local_hurt=rng.choice((-1, 0, 0, 1, 8, 9)),
            age=rng.choice((99, 100, 115, 116)), has_nearest=int(index % 17 != 0),
            nearest_id=(37 if index % 40 < 30 else 38), nearest_hurt=rng.randrange(-2, 9),
            crosshair=rng.randrange(3), override_hurt=rng.randrange(-2, 9),
            threshold=rng.randrange(-1, 6), animate=rng.randrange(2),
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    operations = tuple(cases())
    expected = None
    if args.native:
        commands = (operation.command() if isinstance(operation, Frame) else operation for _, operation in operations)
        script = "\n".join(" ".join(map(str, command)) for command in commands)
        native = subprocess.run([str(args.native.resolve())], input=script + "\n", check=True, text=True,
                                capture_output=True)
        expected = native.stdout.splitlines()

    baseline = None
    for image in args.images:
        data = image.read_bytes()
        for indirect in (False, True):
            sample = Module44Sample(data, indirect)
            sample.verify_independent_paths()
            actual = []
            for index, (name, operation) in enumerate(operations):
                if operation == ("reset",):
                    sample.reset()
                else:
                    result = " ".join(map(str, sample.run(operation, index)))
                    actual.append((name, result))
            if baseline is None:
                baseline = [result for _, result in actual]
            for (name, result), prior in zip(actual, baseline, strict=True):
                assert result == prior, (image, indirect, name, result, prior)
            if expected is not None:
                for (name, result), native in zip(actual, expected, strict=True):
                    assert result == native, (image, indirect, name, result, native)
        print(f"{image}: {len(actual)} transitions and independent paths with both reference forms")


if __name__ == "__main__":
    main()
