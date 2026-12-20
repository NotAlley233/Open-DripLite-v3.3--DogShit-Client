"""Compare the #2 selector with the native C++ path using two original images."""

import argparse
import sys
from dataclasses import dataclass
import math
from pathlib import Path
import struct
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_XMM0, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


BOUND, DEAD, LOCAL, VEHICLE, PLAYER, LISTED, TEAM_A, TEAM_B, CLASSIFIED = (1 << bit for bit in range(9))


@dataclass(frozen=True)
class Entity:
    id: int
    minimum: float
    maximum: float = 20.0
    flags: int = BOUND | PLAYER
    health: float = 20.0


@dataclass(frozen=True)
class Case:
    name: str
    expected: tuple[int, int]
    players: tuple[Entity, ...] = ()
    living: tuple[Entity, ...] = ()
    selected_list: int = 0
    block_point: tuple[float, float, float] | None = None
    eye: tuple[float, float, float] = (0.0, 0.0, 0.0)
    look: tuple[float, float, float] = (1.0, 0.0, 0.0)
    use_reach: bool = False
    reach: float = 3.0
    expand_bounds: bool = False
    margin: float = 0.0
    extend: int = 0
    exclude_listed: bool = False
    exclude_team: bool = False
    team_a: bool = False
    team_b: bool = False
    classification: bool = False
    exclude_classified: bool = False
    expected_flags: tuple[int, int] = (0, 0)

    def native_line(self, modern):
        values = [int(modern), self.selected_list, int(self.use_reach), self.reach, int(self.expand_bounds),
                  self.margin, self.extend, int(self.exclude_listed), int(self.exclude_team),
                  int(self.classification and self.exclude_classified), len(self.players), len(self.living),
                  int(self.block_point is not None), *self.eye, *self.look,
                  *(self.block_point or (0.0, 0.0, 0.0))]
        for entity in self.players + self.living:
            flags = entity.flags
            if not self.team_a:
                flags &= ~TEAM_A
            if not self.team_b:
                flags &= ~TEAM_B
            values.extend((entity.id, entity.health, flags, entity.minimum, entity.maximum))
        return " ".join(map(str, values))


class SelectionSample(Sample):
    def __init__(self, image):
        super().__init__(image)
        self.modern = self.get("I", 0x49E208)[0] == 54
        assert self.get("I", 0x49E208)[0] in (15, 54)
        self.put("Q", 0x465210, 0x49E208)
        self.entity_bridge = self.vtable + 0x800
        self.vector_bridge = self.vtable + 0xA00
        self.box_bridge = self.vtable + 0xB00
        for bridge, slots in (
            (self.entity_bridge, {
                0x10: self.vehicle, 0x70: self.bounds, 0x78: self.block_ray, 0x80: self.eye, 0x88: self.look,
                0xC0: self.identity, 0xE8: self.team_a, 0xF0: self.team_b,
                0x138: self.dead, 0x148: self.player, 0x1E8: self.health,
            }),
            (self.vector_bridge, {0x10: self.offset_vector, 0x20: self.distance, 0x28: self.x,
                                  0x30: self.y, 0x38: self.z}),
            (self.box_bridge, {0x10: self.legacy_clip, 0x18: self.modern_clip, 0x20: self.expand,
                               0x30: self.contains}),
        ):
            table = bridge + 0x800
            self.put("Q", bridge, table)
            for offset, handler in slots.items():
                stub = self.exit + 0x200 + table - self.vtable + offset
                self.put("Q", table + offset, stub)
                self.stub(stub, handler)
        self.stub(0x3E6A0, lambda *_: self.set(UC_X86_REG_RAX, self.reach_module))
        self.stub(0x3E500, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.stub(0x28940, lambda *_: self.wrapped_flag(UC_X86_REG_RCX, LISTED))
        self.stub(0x535B0, lambda *_: self.wrapped_flag(UC_X86_REG_RDX, CLASSIFIED))

    def alloc(self, size=0x80):
        address = self.next_address
        self.next_address += size
        self.cpu.mem_write(address, bytes(size))
        return address

    def call_output(self, pointer):
        destination = self.reg(UC_X86_REG_RCX)
        self.put("2Q", destination, pointer, 0)
        self.set(UC_X86_REG_RAX, destination)

    def flag(self, bit, entity=None):
        if entity is None:
            entity = self.reg(UC_X86_REG_RDX)
        self.set(UC_X86_REG_RAX, bool(self.entities[entity].flags & bit))

    def wrapped_flag(self, register, bit):
        self.flag(bit, self.get("Q", self.reg(register))[0])

    def vehicle(self, *_):
        self.call_output(self.vehicle_pointer)

    def bounds(self, *_):
        entity = self.entities[self.reg(UC_X86_REG_R8)]
        self.call_output(self.box(entity.minimum, entity.maximum) if entity.flags & BOUND else 0)

    def block_ray(self, *_):
        assert self.xmm("d", UC_X86_REG_XMM3) == 4.5
        assert self.get("f", self.reg(UC_X86_REG_RSP) + 0x28)[0] == 1.0
        self.call_output(self.hit_result(self.case.block_point) if self.case.block_point is not None else 0)

    def eye(self, *_):
        assert self.xmm("f", UC_X86_REG_XMM3) == 1.0
        self.call_output(self.vector(self.case.eye))

    def look(self, *_):
        assert self.xmm("f", UC_X86_REG_XMM3) == 1.0
        self.call_output(self.vector(self.case.look))

    def identity(self, *_):
        self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RDX) == self.reg(UC_X86_REG_R8))

    def team_a(self, *_):
        self.flag(TEAM_A)

    def team_b(self, *_):
        self.flag(TEAM_B)

    def dead(self, *_):
        self.flag(DEAD)

    def player(self, *_):
        self.flag(PLAYER)

    def health(self, *_):
        self.float_result(self.entities[self.reg(UC_X86_REG_RDX)].health)

    def object(self, bridge):
        address = self.alloc()
        self.put("2Q", address, bridge, address)
        return address

    def vector(self, xyz):
        address = self.object(self.vector_bridge)
        self.put("3d", address + 0x28, *xyz)
        return address

    def box(self, minimum, maximum):
        address = self.object(self.box_bridge)
        self.put("2d", address + 0x28, minimum, maximum)
        return address

    def hit_result(self, point):
        address = self.alloc()
        self.put("Q", address + 0x28, self.vector(point))
        return address

    def xyz(self, address):
        return self.get("3d", address + 0x28)

    def point(self, register):
        return self.xyz(self.reg(register))

    def stack_value(self, fmt, offset):
        return self.get(fmt, self.reg(UC_X86_REG_RSP) + offset)[0]

    def xmm(self, fmt, register):
        size = struct.calcsize("<" + fmt)
        return struct.unpack("<" + fmt, self.reg(register).to_bytes(16, "little")[:size])[0]

    def double_result(self, value):
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", value))[0])

    def offset_vector(self, *_):
        offset = (self.xmm("d", UC_X86_REG_XMM3), self.stack_value("d", 0x28), self.stack_value("d", 0x30))
        self.endpoint = tuple(a + b for a, b in zip(self.point(UC_X86_REG_R8), offset))
        self.call_output(self.vector(self.endpoint))

    def distance(self, *_):
        dx, dy, dz = (a - b for a, b in zip(self.point(UC_X86_REG_RDX), self.point(UC_X86_REG_R8)))
        distance = math.sqrt(dx * dx + dy * dy + dz * dz)
        if not self.modern:
            distance, = struct.unpack("<f", struct.pack("<f", distance))
        self.double_result(distance)

    def x(self, *_):
        self.double_result(self.point(UC_X86_REG_RDX)[0])

    def y(self, *_):
        self.double_result(self.point(UC_X86_REG_RDX)[1])

    def z(self, *_):
        self.double_result(self.point(UC_X86_REG_RDX)[2])

    def expand(self, *_):
        self.margin = self.xmm("d", UC_X86_REG_XMM3)
        assert self.margin == self.stack_value("d", 0x28) == self.stack_value("d", 0x30)
        minimum, maximum = self.get("2d", self.reg(UC_X86_REG_R8) + 0x28)
        self.call_output(self.box(minimum - self.margin, maximum + self.margin))

    def clip(self):
        self.clips += 1
        minimum, _ = self.get("2d", self.reg(UC_X86_REG_R8) + 0x28)
        eye = self.point(UC_X86_REG_R9)
        end = self.xyz(self.stack_value("Q", 0x28))
        assert eye == self.case.eye and end == self.endpoint
        return (minimum, *eye[1:]) if eye[0] <= minimum <= end[0] else None

    def legacy_clip(self, *_):
        assert not self.modern
        point = self.clip()
        self.call_output(self.hit_result(point) if point is not None else 0)

    def modern_clip(self, *_):
        assert self.modern
        point = self.clip()
        self.call_output(self.vector(point) if point is not None else 0)

    def contains(self, *_):
        minimum, maximum = self.get("2d", self.reg(UC_X86_REG_RDX) + 0x28)
        eye = self.point(UC_X86_REG_R8)
        assert eye == self.case.eye
        self.set(UC_X86_REG_RAX, minimum < eye[0] < maximum)

    def entity(self, entity):
        address = self.alloc(0x200)
        self.put("2Q", address, self.entity_bridge, address)
        self.put("I", address + 0xFC, 0x7F7FFFFF)
        self.put("B", address + 0x18D, 0xFF)
        self.put("B", address + 0x196, 0xFF)
        self.put("B", address + 0x19F, 0xFF)
        self.entities[address] = entity
        if entity.flags & LOCAL:
            self.local_pointer = address
        if entity.flags & VEHICLE:
            self.vehicle_pointer = address
        return address

    def entity_list(self, values):
        container = self.alloc()
        start = self.alloc(max(0x10, len(values) * 0x10))
        self.put("2Q", container, start, start + len(values) * 0x10)
        for index, entity in enumerate(values):
            self.put("Q", start + index * 0x10, self.entity(entity))
        return container

    def run(self, case):
        self.case = case
        self.next_address = self.base + 0x10000
        self.entities = {}
        self.local_pointer = self.alloc(0x200)
        self.vehicle_pointer = 0
        self.clips = 0
        self.margin = 0.0
        self.put("2Q", self.local_pointer, self.entity_bridge, self.local_pointer)
        self.reach_module = self.alloc(0xB20)
        self.put("f", self.reach_module + 0xB08, case.reach)
        for offset, fmt, value in (
            (0x2C8, "B", case.use_reach), (0x2E0, "B", case.expand_bounds), (0x2E4, "f", case.margin),
            (0x368, "I", case.selected_list), (0x374, "i", case.extend), (0x6A5, "B", case.exclude_listed),
            (0x6B9, "B", case.exclude_team), (0x6A8, "B", case.team_a), (0x6A9, "B", case.team_b),
            (0x618, "B", case.classification), (0x625, "B", case.exclude_classified),
        ):
            self.put(fmt, self.config + offset, value)
        frame, player_link, output, flag = (self.alloc() for _ in range(4))
        self.put("2Q", frame + 0x38, self.entity_list(case.players), self.entity_list(case.living))
        self.put("Q", player_link, self.local_pointer)
        self.put("Q", frame + 0x18, player_link)
        self.put("Q", self.stack, self.exit)
        for reg, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, output),
                           (UC_X86_REG_R8, frame), (UC_X86_REG_R9, flag)):
            self.set(reg, value)
        self.cpu.emu_start(0xCDAF0, self.exit, count=100_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        winner, = self.get("Q", output)
        result = self.entities[winner].id if winner else -1, self.get("B", flag)[0]
        return (*result, self.clips, *(self.endpoint if self.clips else (0.0, 0.0, 0.0)), self.margin)


def cases():
    near = Entity(1, 1.6)
    far = Entity(2, 2.2)
    inside_a = Entity(3, -1)
    inside_b = Entity(4, -1)
    yield Case("empty", (-1, -1))
    yield Case("player list", (1, 1), (near,), (far,))
    yield Case("living list", (2, 2), (near,), (far,), selected_list=1)
    yield Case("nearest later", (1, 1), (far, near))
    yield Case("missing box", (2, 2), (Entity(1, 1.0, flags=PLAYER), far))
    yield Case("ineligible entities", (2, 2),
               (Entity(5, 0.1, flags=BOUND | LOCAL), Entity(6, 0.2, flags=BOUND | VEHICLE),
                Entity(7, 0.3, flags=BOUND | DEAD), Entity(8, 0.4, health=0.0),
                Entity(9, 0.5, health=-1.0), far))
    yield Case("float-rounding tie", (1, 5), (near, Entity(5, near.minimum)))
    cancel_legacy_margin = -struct.unpack("<f", struct.pack("<f", 0.1))[0]
    yield Case("strict stored tie", (1, 1), (Entity(1, 1.5), Entity(5, 1.5)), use_reach=True,
               expand_bounds=True, margin=0.5)
    yield Case("strict range bound", (-1, 1), (Entity(1, 3.0),), use_reach=True,
               expand_bounds=True, margin=cancel_legacy_margin)
    yield Case("reach floor", (-1, 2), (Entity(2, 3.5),), use_reach=True, reach=2.0)
    yield Case("reach state", (2, 2), (Entity(2, 3.5),), use_reach=True, reach=4.0)
    yield Case("active margin", (2, 2), (Entity(2, 3.5),), use_reach=True, expand_bounds=True, margin=0.6)
    yield Case("inactive margin", (-1, 2), (Entity(2, 3.5),), expand_bounds=True, margin=0.6)
    yield Case("later containing box wins", (4, 4), (inside_a, inside_b))
    yield Case("inside then intersecting box", (2, 2), (inside_a, far))
    yield Case("intersection then inside", (3, 3), (far, inside_a))
    yield Case("block ray point obscures", (-1, 1), (near,), block_point=(1.3, 0, 0))
    yield Case("strict block equality", (-1, -1), (Entity(1, 2.25),), block_point=(1.5, 0, 0))
    yield Case("containing box blocked at zero", (-1, -1), (inside_a,), block_point=(0, 0, 0))
    yield Case("negative extension", (-1, -1), (Entity(1, 9.5),), extend=-1)
    yield Case("positive extension distance flag", (-1, 1), (Entity(1, 9.5),), extend=1, expected_flags=(0, 1))
    yield Case("post-filter distance flag", (-1, -1), (Entity(1, 9.5, flags=BOUND | PLAYER | LISTED),),
               extend=1, exclude_listed=True, expected_flags=(0, 1))
    yield Case("listed winner suppresses fallback", (-1, -1), (Entity(1, near.minimum, flags=BOUND | PLAYER | LISTED), far),
               exclude_listed=True)
    yield Case("both team tests off", (1, 1), (Entity(1, near.minimum, flags=BOUND | PLAYER | TEAM_A | TEAM_B),),
               exclude_team=True)
    yield Case("team tests enabled independently", (-1, -1), (Entity(1, near.minimum, flags=BOUND | PLAYER | TEAM_B), far),
               exclude_team=True, team_b=True)
    yield Case("classification requires two options", (1, 1),
               (Entity(1, near.minimum, flags=BOUND | PLAYER | CLASSIFIED), far), classification=True)
    yield Case("classified winner suppresses fallback", (-1, -1),
               (Entity(1, near.minimum, flags=BOUND | PLAYER | CLASSIFIED), far),
               classification=True, exclude_classified=True)
    yield Case("non-player bypasses exclusions", (1, 1),
               living=(Entity(1, near.minimum, flags=BOUND | LISTED | TEAM_A | CLASSIFIED), far),
               selected_list=1, exclude_listed=True, exclude_team=True, team_a=True, classification=True,
               exclude_classified=True)
    yield Case("endpoint component rounding", (1, 1), (Entity(1, 1.0),), eye=(0.5, 0.125, -0.375),
               look=(0.412345678901, 0.209876543210, -0.103456789012), extend=1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    scenarios = list(cases())
    for path in args.images:
        sample = SelectionSample(path.read_bytes())
        reference = []
        for case in scenarios:
            result = sample.run(case)
            expected = case.expected[sample.modern], case.expected_flags[sample.modern]
            assert result[:2] == expected, (path, case.name, expected, result)
            reference.append(result)
        print(f"{path.parent.name}: {len(scenarios)} original selector cases")
        trace = "\n".join(case.native_line(sample.modern) for case in scenarios) + "\n"
        output = subprocess.run([str(args.native.resolve())], input=trace, check=True, capture_output=True, text=True)
        actual = []
        for line in output.stdout.splitlines():
            winner, flag, clips, *geometry = line.split()
            actual.append((int(winner), int(flag), int(clips), *map(float, geometry)))
        assert len(actual) == len(reference), (len(actual), len(reference))
        for case, wanted, result in zip(scenarios, reference, actual):
            assert wanted == result, (path, case.name, wanted, result)
        print(f"{path.parent.name}: {len(actual)} matching C++ selector results")


if __name__ == "__main__":
    main()
