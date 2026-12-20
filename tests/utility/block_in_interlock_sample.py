"""Compare the module #39 interlock with the two memory images."""

import argparse
import sys
import math
from pathlib import Path
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


class InterlockSample(Sample):
    module = Sample.heap
    player = module + 0x1000
    settings = player + 0x400
    world = settings + 0x400
    phase = world + 0x400

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x49EDE0, self.module)
        self.put("Q", 0x465210, 0x49E208)
        for index, offset in enumerate((0x18, 0x10, 0x28)):
            self.put("Q", self.context + offset, self.context + 0x200 + index * 8)
        self.stub(0x6D5E0, lambda *_: self.set(UC_X86_REG_RAX, self.eligible))
        for address in (0x6DF40, 0x6E770, 0x73BE0, 0x75E40):
            self.stub(address, lambda *_: None)
        self.stub(0x6F660, lambda *_: self.set_action(1))
        self.stub(0x6F3C0, lambda *_: self.set_action(2))
        self.stub(0x52A70, lambda *_: self.float_result(0.0))
        self.stub(0x5C2B0, self.position)
        self.stub(0x702D0, self.update_view)
        self.stub(0x6FCC0, self.restore_view)
        # Skip the host side effects following the relevant stores and decisions.
        self.redirect(0x70E43, 0x7150B)
        self.redirect(0x6EAE7, 0x6EF81)
        self.cpu.hook_add(UC_HOOK_CODE, self.center_dispatch, begin=0x6CF3F, end=0x6CF3F)
        for address in (0x58DEB, 0x58EE6):
            self.cpu.hook_add(UC_HOOK_CODE, self.stop_at_consumer_branch, begin=address, end=address)
        self.put("3i", self.module + 0x98, -1, -1, -1)
        self.put("3i", self.module + 0xA4, -1, -1, -1)
        self.call(0x748A0, self.module, self.context)

    def call(self, address, rcx=0, rdx=0, r8=0, r9=0, fifth=0):
        self.put("Q", self.stack, self.exit)
        self.put("Q", self.stack + 0x28, fifth)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, rcx),
                                (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8), (UC_X86_REG_R9, r9)):
            self.set(register, value)
        self.cpu.emu_start(address, self.exit, count=10000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        return self.reg(UC_X86_REG_RAX)

    def redirect(self, address, destination):
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.set(UC_X86_REG_RIP, destination),
                          begin=address, end=address)

    def position(self, *_):
        position = 0.5 if self.at_center else 0.0
        self.put("3d", self.reg(UC_X86_REG_RCX), position, 0.0, position)

    def set_action(self, action):
        self.action = action

    def center_dispatch(self, *_):
        self.set_action(3)

    def update_view(self, *_):
        self.set_action(1)
        self.set(UC_X86_REG_RAX, 1)

    def restore_view(self, *_):
        self.set_action(2)
        self.set(UC_X86_REG_RAX, not self.restore_completed)

    def stop_at_consumer_branch(self, cpu, address, *_):
        self.axe_switch_blocked = int(address == 0x58DEB)
        cpu.emu_stop()

    def blocking_axe_interlock(self):
        results = []
        for entry in (0x58DD9, 0x58ED4):
            self.axe_switch_blocked = None
            self.set(UC_X86_REG_RSP, self.stack)
            self.cpu.emu_start(entry, self.exit, count=10)
            assert self.axe_switch_blocked is not None
            results.append(self.axe_switch_blocked)
        assert results[0] == results[1]
        return results[0]

    def step(self, operation, *values):
        self.action = 0
        if operation == "key":
            key, activation_key, was_down, pressed = values
            self.put("i", self.config + 0x50C, activation_key)
            self.action = self.call(0x73CD0, self.module, key & 0xFFFFFFFF, was_down, pressed) & 0xFF
        elif operation == "stage":
            (phase, frame_flags, on_ground, self.eligible, target_changed,
             self.restore_completed, self.at_center) = values
            for index, address in enumerate((self.player, self.world, self.settings)):
                self.put("Q", self.context + 0x200 + index * 8, address if frame_flags & (1 << index) else 0)
            self.put("B", self.context + 0x64, bool(frame_flags & 8))
            self.put("B", self.player + 0x18D, bool(frame_flags & 16))
            self.put("B", self.player + 0x195, on_ground)
            self.put("i", self.phase, phase)
            if phase == 4:
                self.put("3i", self.module + 0xA4, int(target_changed) - 1, -1, -1)
            self.call(0x6CBC0, self.module, self.context, self.phase)
        elif operation == "center":
            x, z, block_x, block_z = values
            self.put("3d", self.world, x, 0.0, z)
            self.put("3i", self.world + 0x20, block_x, 0, block_z)
            self.call(0x6EA00, self.module, self.context, 0, self.world, self.world + 0x20)
        elif operation == "advance":
            self.put("B", self.config + 0x511, values[0])
            self.call(0x6F240, self.module)
        elif operation == "reset":
            self.call(0x748A0, self.module, self.context)
        else:
            raise ValueError(operation)
        state, = self.get("I", self.module + 0x94)
        centered, = self.get("B", self.module + 0x163)
        return state, self.blocking_axe_interlock(), centered, self.action


def key(actual=81, activation=81, was_down=0, pressed=1):
    return "key", actual, activation, was_down, pressed


def stage(phase=1, flags=0x0F, grounded=1, eligible=1, changed=0, restore_completed=0, at_center=0):
    return "stage", phase, flags, grounded, eligible, changed, restore_completed, at_center


def events():
    # First-down latching, take-off, return to ground, and the active mouse rule.
    yield from (key(pressed=0), key(was_down=1), stage(grounded=0), key(), stage(phase=4),
                stage(grounded=0), key(actual=1), key(actual=1, pressed=0),
                stage(grounded=0), stage(), stage(), key(actual=1, activation=1),
                stage(phase=4, changed=1), stage())
    # The working-to-centering path and the complete optional view restoration.
    yield from (key(), stage(), ("center", 0.0, 0.5, 0, 0), ("advance", 1), stage(),
                stage(at_center=1), stage(), ("advance", 1),
                stage(phase=4), stage(), stage(phase=4, eligible=0, restore_completed=1), stage())
    # Both sides of the inclusive centered interval, sticky latch, and reset.
    for position in (0.3, 0.7, math.nextafter(0.3, -math.inf), math.nextafter(0.7, math.inf),
                     math.inf, math.nan):
        yield from (("reset",), key(), stage(), ("center", position, 0.5, 0, 0),
                    ("center", position, math.nan, 0, 0), ("advance", 0), stage(),
                    ("advance", 0), ("advance", 0))
    yield from (("reset",), key(), stage(), ("advance", 0),
                ("center", -0.5, 1.5, -1, 1), stage())
    # Frame gates independent of the prior state. Stage 4 bypasses stage 1 eligibility.
    for phase in (1, 4):
        for flags in (14, 13, 11, 7, 31):
            yield from (("reset",), key(), stage(), stage(phase, flags), stage())
    yield from (key(), stage(grounded=0), key(), stage(), key(), stage(),
                stage(phase=4, eligible=0, changed=0), stage(phase=4, eligible=0, changed=1),
                stage(eligible=0), stage(), ("reset",))
    # A click matching the configured key toggles, while repeated clicks use the active mouse rule.
    yield from (key(1, 1), stage(), key(1, 1, was_down=1), key(1, 1, pressed=0),
                key(1, 1), stage(), key(1, 1, was_down=1), stage())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    steps = tuple(events())
    trace = "".join(" ".join(map(str, step)) + "\n" for step in steps)
    result = subprocess.run([str(args.native.resolve())], input=trace, text=True, capture_output=True, check=True)
    native = [tuple(map(int, line.split())) for line in result.stdout.splitlines()]
    assert len(native) == len(steps)
    for image in args.images:
        sample = InterlockSample(image.read_bytes())
        for index, (step, expected) in enumerate(zip(steps, native)):
            observed = sample.step(*step)
            assert observed == expected, (image.parent, index, step, observed, expected)
        print(f"{image.parent.name}: {len(steps)} interlock checkpoints")


if __name__ == "__main__":
    main()
