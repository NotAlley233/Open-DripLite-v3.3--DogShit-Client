"""Replay the module 6 exclusion writer and its lookup in both captures."""

import argparse
import sys
from dataclasses import dataclass
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R12, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RCX,
    UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.radar_policy_sample import PolicySample


BUILD_EXCLUSIONS = 0x54480
LOOK_UP_EXCLUSION = 0x535B0
EXCLUSION_SETS = (0x98, 0xC0, 0xE8, 0x110, 0x138, 0x160)
STAGE2_TICK = 0x49EAE4
PITCH_UNREAD = 3.4028234663852886e38


@dataclass
class Player:
    name: bytes = b"Al"
    pitch: float = 0
    entity_id: int = 42
    grounded: bool = False
    invisible: bool = False
    movement: float = 0
    in_roster: bool = True


class ExclusionSample(PolicySample):
    def __init__(self, data):
        super().__init__(data)
        self.host_reference = self.context + 0x110
        self.candidate_entry = self.list + 16
        self.uuid = self.base + 0xFEC0
        self.calls = []
        self.reads = []
        self.frames = 0
        self.players = ()
        self.trace_commands = []
        self.trace_results = []
        self.wrappers = (self.entity, self.fireball)
        self.names = (self.name, self.strings + 0x40)
        self.name_wrappers = (self.name_wrapper, self.strings)

        # The original version object is in the capture. The fixture maps its RVA at zero.
        self.put("Q", 0x465210, 0x49E208)
        self.put("Q", self.context + 0x10, self.context + 0x108)
        self.put("Q", self.context + 0x28, self.host_reference)
        self.put("2Q", self.context + 0x108, 1, 1)
        self.put("Q", self.context + 0x38, self.context + 0x140)
        self.put("2Q", self.context + 0x140, self.list, self.list + 32)
        self.put("6Q", self.list, self.player, 0, self.entity, 0, self.fireball, 0)
        self.put("Q", self.player, self.entity_bridge)

        # Start all sets empty with the constructor's load factor.
        self.cpu.mem_write(self.exclusion + EXCLUSION_SETS[0], bytes(0xF0))
        for offset in EXCLUSION_SETS:
            self.put("f", self.exclusion + offset + 0x20, 1.0)

        self.put("Q", self.vtable + 0x1C0, 0xF3EA0)
        self.hook_bridge(0x58, self.read_name)
        self.hook_bridge(0x20, lambda *_: self.set(UC_X86_REG_RAX, self.uuid + self.player_index()))
        self.hook_bridge(0xF8, lambda *_: self.read_observation('v', 'invisible'))
        self.hook_bridge(0x140, lambda *_: self.read_observation('g', 'grounded'))
        self.hook_bridge(0x1C8, lambda *_: self.set(UC_X86_REG_RAX,
                                                    self.players[self.player_index()].entity_id & 0xFFFFFFFF))
        self.hook_bridge(0x328, lambda *_: self.read_pitch())
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.reads.append('i'), begin=0x54312, end=0x54312)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.reads.append('m'), begin=0x53F2A, end=0x53F2A)
        self.hook_bridge(0xB8, lambda *_: None)
        self.stub(0x54BA0, self.query_roster)

        # Match the host wrapper and JNI local-reference release used by the UUID path.
        self.put("Q", self.context + 8, self.context + 0x118)
        self.put("Q", self.context + 0x118, self.window)
        self.put("Q", self.window, self.vtable)
        self.put("Q", self.entity_bridge + 8, self.entity_bridge + 0x10)
        self.put("Q", self.entity_bridge + 0x28, self.window)

    def hook_bridge(self, slot, callback):
        address = self.exit + 0x200 + slot
        self.put("Q", self.vtable + slot, address)
        self.stub(address, callback)

    def player_index(self, register=UC_X86_REG_RDX):
        return self.reg(register) - 2

    def read_name(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.name_wrappers[self.player_index(UC_X86_REG_R8)], 0)

    def name_length(self, *_):
        name = self.reg(UC_X86_REG_RCX)
        assert name in self.names
        self.set(UC_X86_REG_RAX, len(self.string(name)))

    def read_observation(self, read, field):
        self.reads.append(read)
        self.set(UC_X86_REG_RAX, int(getattr(self.players[self.player_index()], field)) & 0xFFFFFFFF)

    def read_pitch(self):
        self.reads.append('p')
        bits, = struct.unpack("<I", struct.pack("<f", self.players[self.player_index()].pitch))
        self.set(UC_X86_REG_XMM0, bits)

    def query_roster(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.window
        index = self.reg(UC_X86_REG_RDX) - self.uuid
        self.reads.append('r')
        self.set(UC_X86_REG_RAX, self.players[index].in_roster)

    def run_exclusion_function(self, address, argument):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.exclusion)
        self.set(UC_X86_REG_RDX, argument)
        self.cpu.emu_start(address, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        return self.reg(UC_X86_REG_RAX) & 0xFF

    def expect_frame(self, excluded, *, check_roster=False, check_visible=False,
                     check_ground=False, check_movement=False, **observation):
        rules = check_roster, check_visible, check_ground, check_movement
        self.expect_players((Player(**observation),), (excluded,), rules)

    def expect_players(self, players, expected, rules=(False, False, False, False)):
        assert len(players) == len(expected) <= len(self.wrappers)
        self.prepare_players(players, rules)
        self.run_exclusion_function(BUILD_EXCLUSIONS, self.context)
        self.frames += 1
        self.trace_results.append("reads " + ("".join(self.reads) or "-"))
        assert self.get("Q", self.player + 0xE8) == (0,)
        for index, excluded in enumerate(expected):
            self.expect_lookup(index, excluded)

    def prepare_players(self, players, rules):
        self.reads.clear()
        self.players = players
        self.put("Q", self.context + 0x148, self.candidate_entry + 16 * len(players))
        self.put("4B", self.config + 0x620, *rules)
        rules_bits = sum(int(rule) << position for position, rule in enumerate(rules))
        self.trace_commands.append(f"frame {rules_bits} {len(players)}")
        for index, player in enumerate(players):
            entity, name = self.wrappers[index], self.names[index]
            self.cpu.mem_write(name, player.name + b"\0")
            self.put("Q", self.name_wrappers[index] + 0x10, name)
            self.put("Q", entity + 0xE8, 0)
            self.put("Q", entity + 0x78, self.name_wrappers[index])
            self.put("i", entity + 0xE0, player.entity_id)
            self.put("f", entity + 0x124, PITCH_UNREAD)
            self.put("B", entity + 0x195, 0xFF)
            self.put("B", entity + 0x1A0, 0xFF)
            self.put("6d", entity + 0x140, player.movement, 0, 0, 0, 0, 0)
            pitch_bits, = struct.unpack("<I", struct.pack("<f", player.pitch))
            moving = player.movement * player.movement != 0.0
            flags = (int(player.grounded) | int(player.invisible) << 1 |
                     int(moving) << 2 | int(player.in_roster) << 3)
            self.trace_commands.append(f"{player.name.hex() or '-'} {player.entity_id} {pitch_bits} {flags}")
    def expect_lookup(self, index, excluded):
        name = self.string(self.names[index])
        actual = self.run_exclusion_function(LOOK_UP_EXCLUSION, self.candidate_entry + index * 16)
        assert actual == excluded, (self.frames, name, actual, excluded)
        self.trace_commands.append(f"query {name.hex() or '-'}")
        self.trace_results.append(str(actual))

    def invalidate_frame(self):
        self.put("Q", self.host_reference, 0)
        self.run_exclusion_function(BUILD_EXCLUSIONS, self.context)
        self.put("Q", self.host_reference, 1)
        for offset in EXCLUSION_SETS:
            assert self.get("2Q", self.exclusion + offset + 0x10) == (0, 0)
        self.trace_commands.append("reset")
        self.expect_lookup(0, False)

    def compare_native(self, executable):
        output = subprocess.run(
            [executable.resolve()], input="\n".join(self.trace_commands) + "\n",
            text=True, stdout=subprocess.PIPE, check=True)
        actual = output.stdout.splitlines()
        for index, (expected, restored) in enumerate(zip(self.trace_results, actual, strict=True), 1):
            assert expected == restored, (index, expected, restored)
        return sum(value.isdigit() for value in actual)


class Stage2Sample(ExclusionSample):
    def __init__(self, data):
        super().__init__(data)
        self.stage2_calls = 0
        self.client_wrapper = self.take(0x10)
        self.bridge = self.take(0x238)
        self.gui = self.take(4)
        self.client_vtable = self.take(0x50)
        self.module_vtable = self.take(0x40)
        self.buckets = self.take(0x200)
        subscriber = self.take(8)
        state = self.take(1)

        self.put("Q", self.client_wrapper + 8, self.client_wrapper)
        self.put("2Q", self.bridge, self.client_vtable, self.bridge)
        self.put("Q", self.bridge + 0x18, self.window)
        self.put("2Q", self.bridge + 0x228, 1, 2)
        self.put("Q", self.client_vtable + 0x48, 0x263520)
        self.hook_bridge(0x2F8, self.read_gui)
        self.hook_bridge(0x320, self.read_tick)

        self.put("Q", self.exclusion, self.module_vtable)
        self.put("2Q", self.module_vtable + 0x30, 0x490A0, BUILD_EXCLUSIONS)
        self.put("Q", 0x465680, state)
        self.put("Q", 0x49EA48, self.buckets)
        self.put("2Q", self.buckets + 2 * 24, subscriber, subscriber + 8)
        self.put("Q", subscriber, self.exclusion)
        self.put("i", STAGE2_TICK, 0)
        self.stub(0x30E70, lambda *_: None)
        self.stub(0x30F90, lambda *_: None)
        self.stub(0x31530, self.copy_frame)
        self.stub(0xE8D20, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.cpu.hook_add(UC_HOOK_CODE, self.count_stage2, begin=BUILD_EXCLUSIONS, end=BUILD_EXCLUSIONS)

    def read_gui(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.client_wrapper
        assert self.reg(UC_X86_REG_R8) == 1
        self.set(UC_X86_REG_RAX, self.gui)

    def read_tick(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.gui
        assert self.reg(UC_X86_REG_R8) == 2
        tick, = self.get("I", self.gui)
        self.set(UC_X86_REG_RAX, tick)

    def copy_frame(self, *_):
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), bytes(self.cpu.mem_read(self.context, 0x78)))

    def count_stage2(self, *_):
        self.stage2_calls += 1

    def enable(self, enabled):
        self.put("B", self.config + 0x618, enabled)
        self.run_exclusion_function(0x54FC0, 0)
        assert self.get("B", self.exclusion + 0x84) == (enabled,)
        self.set(UC_X86_REG_R8, enabled)
        self.run_exclusion_function(0x3E380, self.context)
        self.put("B", self.buckets + 0x1C8 + 2, enabled)

    def phase(self, tick, *, dispatch, expected):
        before = self.stage2_calls
        if self.gui:
            self.put("i", self.gui, tick)
        else:
            assert tick == 0
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.set(UC_X86_REG_RAX, self.client_wrapper)
        self.set(UC_X86_REG_RBX, self.bridge)
        self.set(UC_X86_REG_RBP, 1)
        self.set(UC_X86_REG_RSI, self.context)
        self.set(UC_X86_REG_RDI, 1000)
        self.cpu.emu_start(0x2DF54, 0x2E0EA, count=50000)
        assert self.reg(UC_X86_REG_RIP) == 0x2E0EA
        assert self.get("i", STAGE2_TICK) == (tick,)
        assert self.stage2_calls - before == dispatch
        self.expect_lookup(0, expected)


def verify_stage2_gate(sample):
    rules = (True, False, False, False)
    sample.enable(True)
    sample.prepare_players((Player(in_roster=False),), rules)
    sample.phase(0, dispatch=False, expected=False)
    sample.phase(1, dispatch=True, expected=True)

    sample.prepare_players((Player(),), rules)
    for tick, offset in enumerate((0x18, 0x10, 0x28), 2):
        reference, = sample.get("Q", sample.context + offset)
        original, = sample.get("Q", reference)
        sample.put("Q", reference, 0)
        sample.phase(tick, dispatch=False, expected=True)
        sample.put("Q", reference, original)
        sample.phase(tick, dispatch=False, expected=True)
    sample.phase(5, dispatch=True, expected=False)

    sample.prepare_players((Player(in_roster=False),), rules)
    sample.put("Q", sample.context + 0x108, 2)  # Replacement world wrapper.
    sample.gui = sample.take(4)  # Replacement GUI object with the same integer.
    sample.phase(5, dispatch=False, expected=False)
    sample.enable(False)
    sample.phase(6, dispatch=False, expected=False)
    sample.enable(True)
    sample.phase(6, dispatch=False, expected=False)
    sample.phase(7, dispatch=True, expected=True)

    sample.prepare_players((), rules)
    sample.phase(8, dispatch=True, expected=False)
    sample.prepare_players((Player(in_roster=False),), rules)
    sample.phase(8, dispatch=False, expected=False)
    sample.phase(9, dispatch=True, expected=True)

    sample.prepare_players((Player(),), rules)
    sample.gui = 0
    sample.phase(0, dispatch=True, expected=False)
    sample.gui = sample.take(4)
    sample.phase(0, dispatch=False, expected=False)
    sample.phase(1, dispatch=True, expected=False)


def replay(sample):
    sample.expect_frame(True, pitch=90.01)
    assert sample.get("Q", sample.entity + 0xE8) == (2123,)
    sample.expect_frame(True, pitch=0)
    sample.expect_frame(False, name=b"Mike")
    sample.expect_frame(True, name=b"B", entity_id=1000000000)
    sample.expect_frame(True, name=b"C" * 19)
    sample.expect_frame(False, name=b"Boundary", pitch=-90, entity_id=999999999)
    sample.expect_frame(False, name=b"X" * 18, pitch=90, entity_id=0)
    sample.expect_frame(False, name=b"Unordered", pitch=float("nan"))
    sample.expect_frame(True, name=b"Infinity", pitch=float("inf"))
    sample.expect_frame(True, name=b"NegativePitch", pitch=float("-inf"))
    sample.expect_frame(True, name=b"NegativeId", entity_id=-1)
    sample.expect_frame(True, name=b"", entity_id=0)
    sample.expect_frame(False, name=b"\xc3\xa9" * 9)
    sample.expect_frame(True, name=b"\xc3\xa9" * 9 + b"z")

    sample.expect_frame(True, name=b"Earth", check_ground=True)
    sample.expect_frame(False, name=b"Earth", check_ground=True, grounded=True)
    sample.expect_frame(False, name=b"Earth", check_ground=True)
    sample.expect_frame(True, name=b"Dark", check_visible=True, invisible=True)
    sample.expect_frame(False, name=b"Dark", check_visible=True)
    sample.expect_frame(False, name=b"Dark", check_visible=True, invisible=True)
    sample.expect_frame(True, name=b"Still", check_movement=True)
    sample.expect_frame(False, name=b"Still", check_movement=True, movement=1)
    sample.expect_frame(False, name=b"Still", check_movement=True)
    sample.expect_frame(True, name=b"MinusZero", check_movement=True, movement=-0.0)
    sample.expect_frame(True, name=b"Underflow", check_movement=True, movement=1e-200)
    sample.expect_frame(False, name=b"UnorderedMove", check_movement=True, movement=float("nan"))
    sample.expect_frame(False, name=b"UnorderedMove", check_movement=True)

    sample.expect_frame(True, name=b"Roster", check_roster=True, in_roster=False)
    sample.expect_frame(False, name=b"Roster", check_roster=True)
    sample.expect_frame(True, name=b"Roster", check_roster=True, in_roster=False)

    # A passing later check only accumulates after the earlier checks have passed.
    required = (True, True, True, True)
    ordered = (
        Player(b"Ordered", movement=1),
        Player(b"Ordered", grounded=True, invisible=True),
        Player(b"Ordered"),
        Player(b"Ordered", invisible=True, movement=1, in_roster=False),
        Player(b"Ordered", invisible=True),
        Player(b"Ordered", invisible=True, in_roster=False),
    )
    for player, excluded in zip(ordered, (True, True, True, True, False, True), strict=True):
        sample.expect_players((player,), (excluded,), required)

    # Disabled checks preserve prior passes and do not learn new ones.
    sample.expect_frame(False, name=b"Ordered", invisible=True, in_roster=False)
    sample.expect_players((Player(b"Ordered", invisible=True),), (False,), required)
    sample.expect_frame(False, name=b"RuleSwitch", movement=1)
    sample.expect_frame(True, name=b"RuleSwitch", check_movement=True)
    sample.expect_players((), ())
    sample.expect_lookup(0, False)

    # A later pass for the same key cannot retract an earlier exclusion in the frame.
    ground = False, False, True, False
    sample.expect_players((Player(b"Twin"), Player(b"Twin", entity_id=43, grounded=True)),
                          (True, True), ground)
    sample.expect_frame(False, name=b"Twin", entity_id=44, check_ground=True)
    sample.expect_players((Player(b"Reverse", grounded=True), Player(b"Reverse", entity_id=43)),
                          (False, False), ground)

    # Module 6 uses unsigned bytes and a different key from the module 22 roster.
    sample.expect_players((Player(b"A\xc2\x80", pitch=91), Player(b"Dfa")), (True, True))
    assert sample.get("Q", sample.entity + 0xE8) == (68607,)
    assert sample.get("Q", sample.fireball + 0xE8) == (68607,)
    sample.expect_frame(True, name=b"Dfa", entity_id=44)

    sample.invalidate_frame()
    sample.expect_frame(False)
    sample.expect_frame(True, name=b"Earth", check_ground=True)
    sample.expect_frame(True, name=b"Dark", check_visible=True, invisible=True)
    sample.expect_frame(True, name=b"Still", check_movement=True)
    sample.expect_frame(False, name=b"Dfa")


def verify_roster_signature(sample):
    arguments = []

    def resolve(*_):
        address = sample.reg(UC_X86_REG_RCX)
        arguments.append(sample.string(address))
        sample.set(UC_X86_REG_RAX, address)

    # Enter the constructor after class lookup and stop at the two string resolutions.
    sample.stub(0x3B26B0, resolve)
    sample.set(UC_X86_REG_RSP, sample.stack - 8)
    sample.set(UC_X86_REG_RDI, sample.objects)
    sample.set(UC_X86_REG_R12, 0)
    sample.cpu.emu_start(0x232B95, 0x232D61, count=1000)
    assert sample.reg(UC_X86_REG_RIP) == 0x232D61
    assert arguments == [b"func_175106_d", b"()Ljava/util/Collection;"], arguments


def verify_roster_cache(data):
    sample = PolicySample(data)
    client = sample.take(0x38)
    bridge = sample.take(8)
    bridge_table = sample.take(0x90)
    entry = sample.take(16)
    entry_table = sample.take(0x28)
    rows = sample.take(16)
    calls = []
    roster_value = None

    sample.put("Q", 0x465210, 0x49E208)
    sample.put("2Q", client, bridge, 1)
    sample.put("Q", bridge, bridge_table)
    sample.put("Q", rows, entry)
    sample.put("Q", entry, entry_table)

    def read_roster(*_):
        assert sample.reg(UC_X86_REG_R8) == client + 0x28
        calls.append("load")
        if roster_value is not None:
            sample.put("Q", entry + 8, roster_value)
            sample.put("2Q", client + 0x28, rows, rows + 16)

    def read_entry(*_):
        assert sample.reg(UC_X86_REG_RCX) == entry
        sample.set(UC_X86_REG_RAX, sample.get("Q", entry + 8)[0])

    def compare(*_):
        calls.append("compare")
        sample.set(UC_X86_REG_RAX, sample.reg(UC_X86_REG_RDX) == sample.reg(UC_X86_REG_R8))

    for table, slot, stub, callback in ((bridge_table, 0x70, 0x620, read_roster),
                                        (bridge_table, 0x88, 0x630, compare),
                                        (entry_table, 0x20, 0x640, read_entry)):
        sample.put("Q", table + slot, stub)
        sample.stub(stub, callback)

    def lookup(uuid, expected, events):
        calls.clear()
        sample.put("Q", sample.stack, sample.exit)
        sample.set(UC_X86_REG_RSP, sample.stack)
        sample.set(UC_X86_REG_RCX, client)
        sample.set(UC_X86_REG_RDX, uuid)
        sample.cpu.emu_start(0x54BA0, sample.exit, count=1000)
        assert sample.reg(UC_X86_REG_RIP) == sample.exit
        assert bool(sample.reg(UC_X86_REG_RAX) & 1) == expected and calls == events, (uuid, calls)

    lookup(8, False, ["load"])
    lookup(9, False, ["load"])
    roster_value = 8
    lookup(8, True, ["load", "compare"])
    lookup(9, False, ["compare"])
    sample.put("2Q", client + 0x28, 0, 0)
    roster_value = 0  # A roster with one null UUID still has one entry.
    lookup(8, False, ["load", "compare"])
    lookup(9, False, ["compare"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("legacy", type=Path)
    parser.add_argument("modern", type=Path)
    parser.add_argument("--native", type=Path, help="compare the restored C++ trace with both images")
    args = parser.parse_args()
    for path in (args.legacy, args.modern):
        data = path.read_bytes()
        sample = ExclusionSample(data)
        replay(sample)
        verify_roster_signature(sample)
        verify_roster_cache(data)
        print(f"{path}: {sample.frames} exclusion frames, invalid-frame reset, roster signature and 6 cache checks passed")
        verify_stage2_gate(Stage2Sample(data))
        print(f"{path}: stage 2 tick consumption, host replacement and subscription changes passed")
        if args.native:
            print(f"{path}: {sample.compare_native(args.native)} matching C++ lookups and {sample.frames} read sequences")


if __name__ == "__main__":
    main()
