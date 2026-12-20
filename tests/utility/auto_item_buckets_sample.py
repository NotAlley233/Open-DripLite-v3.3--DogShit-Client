"""Replay the #8 water and lava paths in both raw captures."""

import argparse
import sys
from dataclasses import dataclass, replace
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R15, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_R9, UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI,
    UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.utility.block_in_inventory_sample import InventorySample


@dataclass(frozen=True)
class Player:
    bounds: tuple = (0.1, 64.0, 0.0, 0.9, 65.8, 0.7)
    local: int = 0
    alive: int = 1


@dataclass(frozen=True)
class Case:
    state: int = 0
    water: int = 1
    lava: int = 1
    setting: float = 6.0
    on_ground: int = 1
    burning: int = 1
    tick: int = 45
    y: float = 64.2
    player_bounds: tuple = (0.1, 64.2, -0.2, 1.0, 66.0, 0.7)
    hit_kind: int = 1
    hit_cell: tuple = (0, 63, 0)
    has_pick: int = 1
    face: int = 1
    pick_cell: tuple = (0, 63, 0)
    selected: int = 6
    held: int = 0
    hotbar: tuple = (0,) * 9
    players: tuple = (Player(),)
    draws: tuple = (0.5,) * 4

    def line(self, version):
        values = [self.state, self.water, self.lava, self.setting, int(version == 54), self.on_ground,
                  self.burning, self.tick, self.y, *self.player_bounds, self.hit_kind,
                  *self.hit_cell, self.has_pick, self.face, *self.pick_cell, self.selected, self.held,
                  *self.hotbar, len(self.players)]
        for player in self.players:
            values.extend((player.local, player.alive, *player.bounds))
        return " ".join(map(str, (*values, *self.draws)))


class BucketSample(InventorySample):
    crosshair = InventorySample.heap + 0x7000
    pick = crosshair + 0x100
    player_list = pick + 0x100
    player_box = player_list + 0x200
    candidates = player_box + 0x100

    def __init__(self, image, version):
        super().__init__(image, version)
        self.put("Q", self.module + 0x98, self.restore_draw_bridge)
        self.put("Q", 0x4A4EA0, self.item_bridges)
        self.stub(0xE6740, self.schedule)
        self.install(self.player_bridge, 0x20, self.read_face)
        self.install(self.player_bridge, 0x78, self.ray_pick)
        self.install(self.player_bridge, 0xC0, self.same_player)
        self.put("Q", self.context + 0x38, self.player_list)
        for address, callback in ((0x59239, lambda cpu, *_: cpu.emu_stop()),
                                  (0x59205, self.water_status), (0x59230, self.lava_status)):
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)
        self.call(0x5CA30, self.module)

    def schedule(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.item_bridges
        assert self.get("i", self.reg(UC_X86_REG_RSP) + 0x28) == (1,)
        key = self.reg(UC_X86_REG_RDX)
        self.events.extend((int(key != 2), key, self.reg(UC_X86_REG_R8) & 0xFF, self.reg(UC_X86_REG_R9)))

    def read_face(self, *_):
        self.set(UC_X86_REG_RAX, self.case.face & 0xFFFFFFFF)

    def ray_pick(self, *_):
        assert self.reg(UC_X86_REG_XMM3) & 0xFFFFFFFFFFFFFFFF == struct.unpack("<Q", struct.pack("<d", 4.5))[0]
        assert self.get("f", self.reg(UC_X86_REG_RSP) + 0x28) == (1.0,)
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.pick if self.case.has_pick else 0, 0)

    def same_player(self, *_):
        self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RDX) == self.reg(UC_X86_REG_R8))

    def rng(self, *_):
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", next(self.draws)))[0])

    def water_status(self, *_):
        if self.reg(UC_X86_REG_RAX) & 0xFFFFFFFF == 0xFFFFFFFD:
            self.path = 1

    def lava_status(self, *_):
        if self.reg(UC_X86_REG_RAX) & 0xFFFFFFFF == 0xFFFFFFFD:
            self.path = 2

    def sample_players(self, players):
        list_begin = self.player_list + 0x10
        self.put("2Q", self.player_list, list_begin, list_begin + len(players) * 16)
        for index, player in enumerate(players):
            address = self.candidates + index * 0x280
            box = address + 0x200
            self.put("2Q", address, self.player_bridge + 0x170, 0 if player.local else address)
            self.put("B", address + 0x18D, int(not player.alive))
            self.put("2Q", address + 0x48, box, 0)
            self.put("6d", box + 0x28, *player.bounds)
            self.put("2Q", list_begin + index * 16, address, 0)

    def step(self, case):
        self.case = case
        distance_before, previous_distance_before = self.get("2Q", self.module + 0xAB0)
        self.path = 0
        self.events, self.writes = [], []
        self.draws = iter(case.draws)
        if case.state == 2:
            self.call(0x5CA30, self.module)
        elif case.state == 0:
            self.frame(1, case.selected, case.held, 0, 0, 0, 0, *(0,) * 9)
            self.hotbar = [self.stack_at(index + 2, 0, item) if item else 0
                           for index, item in enumerate(case.hotbar)]
            self.put("i", self.inventory + 0x478, case.selected)
            self.put("i", self.player + 0xD0, case.tick)
            self.put("d", self.player + 0x148, case.y)
            self.put("B", self.player + 0x188, case.burning)
            self.put("2Q", self.player + 0x48, self.player_box, 0)
            self.put("6d", self.player_box + 0x28, *case.player_bounds)
            self.put("4i", self.crosshair + 0x38, *case.hit_cell, case.hit_kind)
            self.put("2Q", self.pick, self.player_bridge + 0x170, self.pick)
            self.put("5i", self.pick + 0x38, *case.pick_cell, 1, case.face)
            self.sample_players(case.players)
            self.put("2B", self.config + 0x414, case.lava, case.water)
            self.put("f", self.config + 0x418, case.setting)
            stack = self.stack - 8
            self.put("2Q", stack + 0x30, self.crosshair, 0)
            self.put("2Q", stack + 0x40, self.inventory, 0)
            for register, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_RDI, self.context),
                                    (UC_X86_REG_RDX, self.context), (UC_X86_REG_RSI, self.module),
                                    (UC_X86_REG_R15, self.config), (UC_X86_REG_RAX, case.on_ground)):
                self.set(register, value)
            self.cpu.emu_start(0x58D04, 0x58DD9, count=1000)
            assert self.reg(UC_X86_REG_RIP) == 0x58DD9
            self.set(UC_X86_REG_RDX, self.context)
            self.cpu.emu_start(0x591E3, 0x5933E, count=30000)
            assert self.reg(UC_X86_REG_RIP) in (0x59239, 0x5933E)
        selected = self.writes[0] if self.writes else -1
        assert len(self.writes) <= 1
        water_tick, water_action_ticks, lava_tick = self.get("3i", self.module + 0xAC4)
        distance, previous_distance = self.get("2Q", self.module + 0xAB0)
        expected_previous = previous_distance_before if case.state == 1 else (
            0 if case.state == 2 or case.on_ground else distance_before
        )
        assert previous_distance == expected_previous
        return (self.path, selected, *self.get("i", self.module + 0xA84),
                water_tick, lava_tick, water_action_ticks,
                distance, *self.events)


def cases(version):
    water = 326 if version == 15 else 942
    lava = water + 1
    both = Case(held=lava, hotbar=(0, water, 0, water, 0, 0, lava, 0, 0))
    yield Case(state=2)
    yield both
    yield replace(both, tick=64)
    yield replace(both, tick=65, selected=8, draws=(0.0, 0.0, 0.0, 0.0))
    yield replace(both, tick=66, held=water)
    yield replace(both, tick=12, held=water, hit_cell=(1, 64, 0), draws=(1.0, 1.0, 1.0, 1.0))
    yield replace(both, tick=13, state=1)
    yield replace(both, tick=32, hit_cell=(1, 64, 0), draws=(0.1, 0.3, 0.2, 0.7))
    yield replace(both, tick=52, hit_cell=(2, 64, 0))
    yield replace(both, tick=53, hit_cell=(1, 65, 0))
    yield replace(both, tick=54, hit_cell=(1, 62, 0))
    yield replace(both, state=2)
    placed_lava = replace(both, water=0, hit_kind=2)
    yield placed_lava
    yield replace(placed_lava, tick=64)
    yield replace(placed_lava, tick=65, draws=(0.21, 0.24, 0.53, 0.78))
    yield replace(placed_lava, tick=1)
    yield replace(placed_lava, tick=21, held=0)
    yield replace(placed_lava, tick=22, has_pick=0)
    yield replace(placed_lava, tick=23, hit_kind=0)
    yield replace(placed_lava, tick=24, players=(Player(local=1), Player(alive=0)))
    yield replace(placed_lava, tick=25, players=(Player(bounds=(1.1, 64.0, 0, 1.9, 65.9, 0.7)),))
    for face, cell in enumerate(((0, 65, 0), (0, 63, 0), (0, 64, 1), (0, 64, -1), (1, 64, 0), (-1, 64, 0))):
        yield replace(placed_lava, tick=26 + face * 20, pick_cell=cell, face=face)
    yield replace(placed_lava, tick=146, pick_cell=(0, 64, 0), face=-1)
    yield Case(state=2)
    falling = replace(both, lava=0, burning=0, on_ground=0, setting=10.0, hit_cell=(0, 58, 0))
    yield replace(falling, on_ground=1, y=68.5)
    yield replace(falling, y=69.0)
    yield replace(falling, y=66.0)
    yield replace(falling, y=65.5)
    yield replace(falling, tick=46, y=64.0)
    yield replace(falling, tick=65, y=63.5)
    yield replace(falling, tick=66, on_ground=1, y=62.0)
    yield replace(falling, tick=67, burning=1, hit_cell=(0, 61, 0), y=62.0, hotbar=(0,) * 9)
    yield replace(falling, state=2)
    boundary = replace(falling, hit_cell=(0, 60, 0), y=67.0, held=water)
    yield replace(boundary, water=0)
    yield replace(boundary, tick=46, y=64.0001)
    yield replace(boundary, state=1, y=62.0)
    yield replace(boundary, tick=47, y=64.0)
    yield replace(boundary, tick=67, y=64.001)
    yield replace(boundary, tick=68, y=64.0)
    yield replace(boundary, tick=88, on_ground=1, y=63.0)
    yield replace(boundary, state=2)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path, required=True)
    args = parser.parse_args()
    for path in args.images:
        image = path.read_bytes()
        version, = struct.unpack_from("<i", image, 0x49E208)
        assert version in (15, 54)
        steps = tuple(cases(version))
        trace = "\n".join(case.line(version) for case in steps) + "\n"
        native = subprocess.run([str(args.native.resolve())], input=trace, text=True, capture_output=True, check=True)
        expected = [tuple(map(int, line.split())) for line in native.stdout.splitlines()]
        sample = BucketSample(image, version)
        for index, (case, result) in enumerate(zip(steps, expected, strict=True)):
            observed = sample.step(case)
            assert observed == result, (path.parent, index, case, observed, result)
        print(f"{path.parent.name}: {len(steps)} bucket checkpoints")


if __name__ == "__main__":
    main()
