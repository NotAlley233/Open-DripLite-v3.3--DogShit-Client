"""Replay module #39 target selection in the two captured images."""

import argparse
import sys
import math
from pathlib import Path
import random
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2,
    UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


class TargetSample(Sample):
    module = Sample.heap
    player = module + 0x1000
    world = player + 0x400
    block = world + 0x400
    heap_start = 0x2200000

    def __init__(self, image, modern):
        super().__init__(image)
        self.modern = modern
        self.cpu.mem_map(self.heap_start, 0x400000)
        self.put("Q", 0x465210, 0x49E208)
        self.put("Q", self.context + 0x10, self.context + 0x200)
        self.put("Q", self.context + 0x200, self.world)
        self.put("Q", self.context + 0x18, self.context + 0x208)
        self.put("Q", self.context + 0x208, self.player)
        self.put("Q", self.world, self.world + 0x100)
        self.put("Q", self.world + 0x100, self.vtable + 0x200)
        self.put("Q", self.vtable + 0x280, self.exit + 0x100)
        self.stub(self.exit + 0x100, self.world_block)
        self.put("f", self.config + 0x514, 75.0)
        for address in (0x4226E0, 0x6EA00, 0x73BE0):
            self.stub(address, lambda *_: None)
        self.stub(0x4643E0, self.fill)
        self.stub(0x42CE00, self.floor_double)
        self.stub(0x42C990, self.floor_float)
        self.stub(0x42CC20, self.atan2)
        self.stub(0x42DBF0, self.modulo)
        self.bind_phase_one()
        self.now = 0

    def bind_phase_one(self):
        self.crosshair = self.block + 0x400
        self.ray_hit = self.crosshair + 0x100
        self.hit_point = self.ray_hit + 0x100
        self.eye = self.hit_point + 0x100
        self.crosshair_point_wrapper = self.eye + 0x100
        for wrapper, vtable in ((self.crosshair, self.vtable + 0x400), (self.ray_hit, self.vtable + 0x400),
                                (self.hit_point, self.vtable + 0x500),
                                (self.player, self.vtable + 0x600)):
            self.put("Q", wrapper, wrapper + 0x60)
            self.put("Q", wrapper + 0x60, vtable)
        self.put("Q", self.vtable + 0x520, self.exit + 0x120)
        self.put("Q", self.vtable + 0x678, self.exit + 0x140)
        self.put("Q", self.vtable + 0x6C0, self.exit + 0x1C0)
        self.put("Q", self.vtable + 0x418, self.exit + 0x160)
        self.put("Q", self.vtable + 0x430, self.exit + 0x1E0)
        self.put("Q", self.vtable + 0x710, self.exit + 0x180)
        self.put("Q", self.context + 0x28, self.context + 0x210)
        self.put("Q", self.context + 0x210, self.world)
        self.put("Q", self.hit_point + 8, self.hit_point)
        self.put("Q", self.eye + 8, self.eye)
        self.put("Q", self.crosshair + 8, self.crosshair)
        self.put("Q", self.ray_hit + 8, self.ray_hit)
        self.put("Q", self.player + 8, self.player)
        self.put("Q", self.window, self.window + 0x200)
        self.put("Q", self.window + 0x200, self.vtable + 0x800)
        self.put("Q", self.vtable + 0x928, self.exit + 0x1a0)
        self.stub(self.exit + 0x120, self.hit_distance)
        self.stub(self.exit + 0x140, self.block_ray)
        self.stub(self.exit + 0x160, lambda *_: self.set(UC_X86_REG_RAX, self.crosshair_point_wrapper))
        self.stub(self.exit + 0x180, lambda *_: self.xmm_result("d", 0.0))
        self.stub(self.exit + 0x1a0, lambda *_: self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0))
        self.stub(self.exit + 0x1c0, lambda *_: self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RDX) ==
                                                       self.reg(UC_X86_REG_R8)))
        self.stub(self.exit + 0x1E0, self.read_hit_cell)
        self.stub(0x6D5E0, lambda *_: self.set(UC_X86_REG_RAX, 1))
        self.obstruction = None
        self.cpu.hook_add(UC_HOOK_CODE, self.obstruction_stub, begin=0x71DD0, end=0x71DD0)
        for address in (0x6E4C4, 0x6E5F5):
            self.cpu.hook_add(UC_HOOK_CODE, self.report_obstruction_skip, begin=address, end=address)
        self.stub(0x74060, lambda *_: setattr(self, "used", True))
        self.stub(0x740C0, lambda *_: self.reference_result(self.hit_point))
        self.stub(0x74190, self.read_eye)
        self.stub(0x742B0, lambda *_: self.reference_result(self.crosshair_point_wrapper))
        self.stub(0x5C2B0, self.read_position)
        for address in (0xE6EC0, 0x74310, 0x74350):
            self.stub(address, lambda *_: None)

    def reference_result(self, wrapper):
        self.put("2Q", self.reg(UC_X86_REG_RCX), wrapper, 0)

    def obstruction_stub(self, *_):
        if self.obstruction is not None:
            rsp = self.reg(UC_X86_REG_RSP)
            return_address, = self.get("Q", rsp)
            self.set(UC_X86_REG_RAX, self.obstruction)
            self.set(UC_X86_REG_RSP, rsp + 8)
            self.set(UC_X86_REG_RIP, return_address)

    def report_obstruction_skip(self, *_):
        self.obstruction_skipped = True

    def hit_distance(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.hit_point
        assert self.reg(UC_X86_REG_R8) == self.eye
        self.xmm_result("d", math.dist(self.hit_position, self.eye_position))

    def block_ray(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        assert self.get("f", stack + 0x28) == (0.25,)
        assert self.xmm("d", UC_X86_REG_XMM3) == 4.5
        self.reference_result(self.ray_hit if self.ray_present else 0)

    def read_eye(self, *_):
        assert self.xmm("f", UC_X86_REG_XMM2) == 0.25
        self.reference_result(self.eye)

    def read_hit_cell(self, *_):
        wrapper = self.reg(UC_X86_REG_R8)
        assert wrapper in (self.crosshair, self.ray_hit)
        self.put("3i", self.reg(UC_X86_REG_RCX), *self.get("3i", wrapper + 0x38))

    def read_position(self, *_):
        subject = self.reg(UC_X86_REG_RDX)
        assert subject in (self.player, self.crosshair_point_wrapper)
        position = self.player_position if subject == self.player else self.crosshair_point
        self.put("3d", self.reg(UC_X86_REG_RCX), *position)

    def allocate(self, *_):
        size = self.reg(UC_X86_REG_RCX)
        address = self.next_alloc
        self.next_alloc += (size + 15) & ~15
        assert self.next_alloc < self.heap_start + 0x400000
        self.cpu.mem_write(address, bytes(size))
        self.set(UC_X86_REG_RAX, address)

    def fill(self, *_):
        address = self.reg(UC_X86_REG_RCX)
        value = self.reg(UC_X86_REG_RDX) & 0xFF
        self.cpu.mem_write(address, bytes([value]) * self.reg(UC_X86_REG_R8))
        self.set(UC_X86_REG_RAX, address)

    def xmm(self, kind, register):
        size = struct.calcsize(kind)
        return struct.unpack("<" + kind, self.reg(register).to_bytes(16, "little")[:size])[0]

    def xmm_result(self, kind, value):
        self.set(UC_X86_REG_XMM0, int.from_bytes(struct.pack("<" + kind, value), "little"))

    def floor_double(self, *_):
        self.xmm_result("d", math.floor(self.xmm("d", UC_X86_REG_XMM0)))

    def floor_float(self, *_):
        self.xmm_result("f", math.floor(self.xmm("f", UC_X86_REG_XMM0)))

    def atan2(self, *_):
        self.xmm_result("d", math.atan2(self.xmm("d", UC_X86_REG_XMM0), self.xmm("d", UC_X86_REG_XMM1)))

    def modulo(self, *_):
        self.xmm_result("f", math.fmod(self.xmm("f", UC_X86_REG_XMM0), self.xmm("f", UC_X86_REG_XMM1)))

    def world_block(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        x, = struct.unpack("<i", struct.pack("<I", self.reg(UC_X86_REG_R9) & 0xFFFFFFFF))
        y, = self.get("i", stack + 0x28)
        z, = self.get("i", stack + 0x30)
        cell = (x, y, z)
        if cell in self.beds:
            legacy, modern = 26, 0x4E0E061FAABCE3D8
        elif cell in self.blocks:
            legacy, modern = 1, 0x8A7D37FF69780A0
        else:
            legacy, modern = 0, 0x5F0E1EBB33324A17
        self.put("i", self.block + 0x28, legacy)
        self.put("Q", self.block + 0x30, modern)
        self.put("B", self.block + 0x3C, 0xFF)
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.block, 0)

    def call(self, entry, rcx=0, rdx=0, r8=0, r9=0):
        # Make the original bed helper's unwritten failure-coordinate word defined.
        self.cpu.mem_write(self.stack - 0x2000, bytes([0xFF]) * 0x2100)
        self.put("Q", self.stack, self.exit)
        for reg, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, rcx),
                           (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8), (UC_X86_REG_R9, r9)):
            self.set(reg, value)
        self.cpu.emu_start(entry, self.exit, count=2000000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, hex(self.reg(UC_X86_REG_RIP))

    def start(self, position, yaw, pitch, orient, blocks, beds, aim=0, post=0, restart=False):
        self.blocks = set(blocks)
        self.beds = set(beds)
        if restart:
            self.call(0x6CF80, self.module, self.context)
        else:
            self.next_alloc = self.heap_start
            self.cpu.mem_write(self.module, bytes(0x1000))
            self.put("6i", self.module + 0x98, *([-1] * 6))
            self.put("Q", self.module + 0x168, self.vtable + 0x700)
        self.put("B", self.player + 0x195, 1)
        self.put("f", self.player + 0x11C, yaw)
        self.put("f", self.player + 0x124, pitch)
        self.put("3d", self.player + 0x140, *position)
        self.put("B", self.config + 0x510, orient)
        self.put("2i", self.config + 0x518, aim, post)
        self.call(0x70D30, self.module, self.context)
        assert self.get("i", self.module + 0x94) == (2,)
        return (*self.get("3i", self.module + 0xB0), *self.get("2f", self.module + 0xC8))

    def current(self):
        cell = self.get("3i", self.module + 0xA4)
        if cell == self.get("3i", self.module + 0x98):
            return None
        return (*cell, *self.get("i", self.module + 0x108), *self.get("3d", self.module + 0xF0))

    def select(self, finishing=False):
        self.put("i", self.module + 0x94, 4 if finishing else 2)
        self.call(0x6F3C0, self.module, self.context)
        return self.current()

    def discard(self):
        self.call(0x71CD0, self.module)
        return self.current()

    def phase_one(self, kind, cell, face, obstruction, player, eye, ray, ray_cell, hit, crosshair_point, aim, post):
        self.put("Q", self.window + 0xC0, self.crosshair if kind >= 0 else 0)
        self.put("5i", self.crosshair + 0x38, *cell, kind, face)
        self.put("3i", self.ray_hit + 0x38, *ray_cell)
        self.put("f", self.context + 0x58, 0.25)
        self.put("2i", self.config + 0x518, aim, post)
        self.player_position = player
        self.eye_position = eye
        self.hit_position = hit
        self.crosshair_point = crosshair_point
        self.ray_present = ray
        self.obstruction = obstruction
        self.obstruction_skipped = False
        self.used = False
        old_state, = self.get("i", self.module + 0x94)
        self.call(0x6DF40, self.module, self.context)
        new_state, = self.get("i", self.module + 0x94)
        advanced = old_state != new_state
        action = 1 if self.used else 2 if advanced else 0
        pending, = self.get("B", self.module + 0x110)
        return action, pending, self.obstruction_skipped, advanced, self.current()

    def actor_obstruction(self, cell, face, actors):
        self.obstruction = None
        actor_set = self.world + 0x300
        references = self.block + 0x900
        self.put("Q", self.context + 0x40, actor_set)
        self.put("2Q", actor_set, references, references + 0x10 * len(actors))
        for index, (minimum, maximum, is_player) in enumerate(actors):
            actor = references + 0x100 + index * 0x200
            self.put("2Q", references + index * 0x10, actor, 0)
            self.put("2Q", actor, actor + 0x60, self.player if is_player else actor)
            self.put("2Q", actor + 0x48, actor + 0x100, 0)
            self.put("Q", actor + 0x60, self.vtable + 0x600)
            self.put("6d", actor + 0x128, *minimum, *maximum)
        self.put("3i", self.module + 0xA4, *cell)
        self.put("i", self.module + 0x108, face)
        self.call(0x71DD0, self.module, self.context)
        return self.reg(UC_X86_REG_RAX)


def read_target(line):
    if line == "none":
        return None
    *cell_face, u, v, w = line.split()
    return (*map(int, cell_face), float(u), float(v), float(w))


def compare_planning(sample, native):
    generator = random.Random(0x39)
    start_position = (24.62, 32.11, -12.3)
    base = (24, 32, -13)

    def offset(x, y, z):
        return base[0] + x, base[1] + y, base[2] + z

    fixtures = [
        (0, 0, False, [], []),
        (-180, 15, False, [offset(1, 2, 0), offset(-1, 2, 0)], []),
        (-90, 20, False, [offset(0, 2, -1), offset(0, 2, 1)], []),
        (180, 25, False, [offset(0, 2, 0)], []),
        (360, 30, False, [offset(0, 2, -3)], []),
        (91, 35, True, [offset(2, 2, 2)], [offset(2, 0, 2)]),
        (30, -15, True, [offset(-2, 2, 1)], [offset(-3, 1, 0), offset(2, -1, 0)]),
        (30, -15, True, [offset(0, 2, 3)], [offset(0, 0, 6)]),
        (30, -15, True, [offset(0, 2, -3)], [offset(0, 0, -6)]),
        (30, -15, True, [offset(2, 2, 0)], [offset(4, 0, 0)]),
        (30, -15, True, [offset(-2, 2, 0)], [offset(-5, 0, 0)]),
    ]
    for _ in range(60):
        direction = generator.choice((-180, -135, -90, -45, 0, 45, 90, 135))
        blocks = [offset(generator.randint(-5, 5), generator.randint(-3, 2), generator.randint(-5, 5))
                  for _ in range(generator.randrange(25))]
        fixtures.append((direction, 2.5, False, blocks, []))
    commands = []
    expected = []
    for yaw, pitch, orient, blocks, beds in fixtures:
        commands.append(("world", len(blocks), len(beds), *(axis for cell in blocks + beds for axis in cell)))
        commands.append(("start", *start_position, yaw, pitch, int(orient), 0, 0))
        expected.append(sample.start(start_position, yaw, pitch, orient, blocks, beds))
        for finishing in (False, True):
            commands.append(("select", int(finishing)))
            target = sample.select(finishing)
            expected.append(target)
            while target is not None:
                commands.append(("discard",))
                target = sample.discard()
                expected.append(target)

    trace = "".join(" ".join(map(str, command)) + "\n" for command in commands)
    output = subprocess.run([str(native.resolve())], input=trace, text=True, capture_output=True, check=True)
    lines = output.stdout.splitlines()
    commands = [command for command in commands if command[0] != "world"]
    assert len(lines) == len(expected) == len(commands)
    fixture = -1
    for index, (line, original, command) in enumerate(zip(lines, expected, commands)):
        if command[0] == "start":
            fixture += 1
            observed = tuple(map(float, line.split()))
        else:
            observed = read_target(line)
        assert observed == original, (fixture, fixtures[fixture], index, command, observed, original)
    return len(expected)


def compare_phase_one(sample, native):
    position = (24.62, 32.11, -12.3)
    support = (27, 34, -13)
    commands = []
    expected = []

    def start(initial_aim=0, initial_post=0, restart=False):
        commands.append(("world", 1, 0, *support))
        commands.append(("start", *position, 0, 0, 0, initial_aim, initial_post))
        expected.append(sample.start(position, 0, 0, False, [support], [], initial_aim, initial_post, restart))
        commands.append(("select", 0))
        expected.append(sample.select())

    def aim(ticks):
        commands.append(("aim", ticks))
        sample.put("i", sample.module + 0xB80, ticks)

    def step(kind=1, blocked=0, ray=False, mismatch=False, old=False, next_aim=0, post=0,
             player=position, eye=position, point=position, crosshair_point=None, wrong_ray=False,
             target_override=None):
        target = target_override or sample.current() or (*support, 4)
        cell = support if old else target[:3]
        face = (target[3] + int(mismatch)) % 6
        ray_cell = (0, 0, 0) if wrong_ray else target[:3]
        if crosshair_point is None:
            crosshair_point = point
        commands.append(("step", kind, *cell, face, blocked, int(sample.modern),
                         *player, *eye, int(ray), *ray_cell, *point, *crosshair_point, next_aim, post))
        expected.append(sample.phase_one(kind, cell, face, blocked, player, eye, ray, ray_cell,
                                         point, crosshair_point, next_aim, post))

    start()
    aim(2)
    step()
    step(kind=0)
    step()
    step(mismatch=True)
    step()
    step(kind=-1)
    step()
    step()
    step(next_aim=1, post=2)
    step()
    step(old=True)
    step()
    step()
    step()
    step()

    start()
    step(blocked=2)
    step(blocked=1)
    step(blocked=1)
    step(blocked=1)
    step()
    step()

    start()
    step(kind=2)
    step(kind=2, ray=True, wrong_ray=True)
    step(kind=2, ray=True, point=(0, 0, 0), player=(0, 0, 0), eye=(2, 0, 0), crosshair_point=(3, 0, 0))
    step(kind=2, ray=True, point=(0, 0, 0), player=(1.5, 0, 0), eye=(2, 0, 0))
    step(kind=2, ray=True, point=(0, 0, 0), player=(2, 0, 0), eye=(2, 0, 0))
    step(kind=2, ray=True, point=(0, 0, 0), player=(1, 0, 0), eye=(1, 0, 0))
    step(kind=2, ray=True, point=(0, 0, 0), player=(0, 0, 0), eye=(0, 0, 0))
    step()

    start()
    step(post=5)
    step()
    start(initial_aim=1, initial_post=2, restart=True)
    step()
    step()
    step()
    step()

    position = (1.5, -2.5, -0.5)
    support = (-2, -1, -1)
    start()
    step(player=position, post=1)
    step(player=position)
    step(player=position)

    sentinel = (-1, -1, -1, 5)
    for blocked, mismatch in ((0, False), (0, True), (1, False), (2, False)):
        start()
        step(player=position, post=1)
        step(player=position, target_override=sentinel, blocked=blocked, mismatch=mismatch)
        step(player=position, target_override=sentinel)

    start()
    step(player=position, post=1)
    step(kind=2, ray=True, target_override=sentinel, point=(1, 0, 0), player=(0, 0, 0), eye=(0, 0, 0))
    step(player=position)

    position = (0.5, -2.5, -0.5)
    for blocked in (0, 1):
        start()
        step(player=position, post=1)
        step(player=position, target_override=sentinel, blocked=blocked)

    position = (1.5, -2.5, -0.5)
    start()
    step(player=position, post=1)
    step(player=position, target_override=sentinel, post=2)
    step(player=position, target_override=sentinel)
    step(player=position, target_override=sentinel)

    trace = "".join(" ".join(map(str, command)) + "\n" for command in commands)
    output = subprocess.run([str(native.resolve())], input=trace, text=True, capture_output=True, check=True)
    lines = output.stdout.splitlines()
    commands = [command for command in commands if command[0] not in ("world", "aim")]
    assert len(lines) == len(expected) == len(commands)
    for index, (line, original, command) in enumerate(zip(lines, expected, commands)):
        if command[0] == "start":
            observed = tuple(map(float, line.split()))
        elif command[0] == "select":
            observed = read_target(line)
        else:
            action, pending, obstruction_skipped, advanced, target = line.split(" ", 4)
            observed = (int(action), int(pending), int(obstruction_skipped), int(advanced), read_target(target))
        assert observed == original, (index, command, observed, original)
    return len(expected)


def compare_actor_bounds(sample, native):
    commands = []
    expected = []
    cell = (-3, 25, 16)
    center = tuple(axis + 0.5 for axis in cell)
    shifts = ((0, -0.5, 0), (0, 0.5, 0), (0, 0, -0.5), (0, 0, 0.5), (-0.5, 0, 0), (0.5, 0, 0), (0, 0, 0))
    for face, shift in enumerate(shifts):
        point = tuple(a + b for a, b in zip(center, shift))
        displaced = tuple(axis + 0.01 for axis in point)
        other = (point, point, False)
        player = (point, point, True)
        outside = (displaced, displaced, False)
        for actors in ([], [outside], [other], [player], [other, player], [outside, player, other]):
            commands.append(("obstruction", *cell, face, len(actors),
                             *(axis for low, high, same in actors for axis in (*low, *high, int(same)))))
            expected.append(sample.actor_obstruction(cell, face, actors))
    trace = "".join(" ".join(map(str, command)) + "\n" for command in commands)
    output = subprocess.run([str(native.resolve())], input=trace, text=True, capture_output=True, check=True)
    observed = list(map(int, output.stdout.splitlines()))
    assert observed == expected, (observed, expected)
    return len(expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    arguments = parser.parse_args()
    for image in arguments.images:
        source = image.read_bytes()
        selector, = struct.unpack_from("<i", source, 0x49E208)
        sample = TargetSample(source, selector == 54)
        planning = compare_planning(sample, arguments.native)
        phase_one = compare_phase_one(sample, arguments.native)
        actor_bounds = compare_actor_bounds(sample, arguments.native)
        print(f"{image.parent.name}: {planning} target, {phase_one} phase 1, and {actor_bounds} actor checkpoints")


if __name__ == "__main__":
    main()
