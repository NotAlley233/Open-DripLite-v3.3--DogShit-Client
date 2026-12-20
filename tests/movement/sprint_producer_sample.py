"""Replay the phase-1 writes from module 2 to module 35 in both images.

The candidate and its distance, host object reads and writes, random samples,
and delay queue are fixture inputs. The module code, selection wrapper, sprint
cache, settings bridge, and phase gates execute from the original images.
"""

import argparse
import sys
from dataclasses import dataclass
from math import isclose
from pathlib import Path
import struct

from unicorn import UC_HOOK_MEM_WRITE
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.combat.triggerbot_sample import ACTION, CANDIDATE_ID, EVENT, PRIOR_ID, SecondaryAssociationSample


@dataclass(frozen=True)
class Case:
    name: str
    published_id: int = CANDIDATE_ID
    outcome: str = "hold"
    wait_for_descent: bool = True
    sprinting: bool = True
    grounded: bool = False
    passenger: bool = False
    interaction: bool = True
    valid_frame: bool = True
    has_candidate: bool = True
    candidate_id: int = CANDIDATE_ID
    higher_id: int = -1
    lower_id: int = -1
    y: float = 7.0
    ticks: int = 1
    ground_ticks: int = 0
    final_ground_ticks: int = 0
    threshold: float = 0.0
    last_cooldown: float = 0.0
    fixed_legacy_cooldown: bool = True
    exceeds_range: bool = False
    already_attempted_range: bool = False
    random_draws: tuple[float, ...] = ()


CASES = (
    Case("airborne descent", ground_ticks=3),
    Case("descent option off", outcome="publish", wait_for_descent=False),
    Case("grounded", outcome="publish", grounded=True, final_ground_ticks=1),
    Case("passenger", outcome="publish", passenger=True, final_ground_ticks=1),
    Case("not sprinting", outcome="publish", sprinting=False),
    Case("ground counter sign bit", outcome="publish", grounded=True, ground_ticks=0x7FFFFFFF,
         final_ground_ticks=0x80000000),
    Case("ground counter wrap", grounded=True, ground_ticks=0xFFFFFFFF),
    Case("warm-up preserves ID", PRIOR_ID, "early", ticks=0),
    Case("rising preserves ID", PRIOR_ID, "early", y=9.0),
    Case("level preserves ID", PRIOR_ID, "early", y=8.0),
    Case("cooldown preserves ID", PRIOR_ID, "early", wait_for_descent=False, threshold=2.0),
    Case("interaction clears ID", -1, "early", interaction=False),
    Case("invalid frame preserves ground counter", -1, "early", valid_frame=False, ground_ticks=5,
         final_ground_ticks=5),
    Case("no candidate", -1, "early", has_candidate=False),
    Case("higher priority conflict", -1, "early", higher_id=7),
    Case("higher priority match", higher_id=CANDIDATE_ID, lower_id=7),
    Case("sentinel ID with empty slots", -1, candidate_id=-1),
    Case("sentinel ID with lower priority conflict", -1, "early", candidate_id=-1, lower_id=7),
    Case("range roll rejects", -1, "early", exceeds_range=True, random_draws=(0.8,)),
    Case("range roll allows", exceeds_range=True, random_draws=(0.0, 0.8)),
    Case("equal cooldown preserves range attempt", exceeds_range=True, already_attempted_range=True,
         last_cooldown=1.0),
    Case("threshold resampling", fixed_legacy_cooldown=False),
)


class ProducerSample(SecondaryAssociationSample):
    sprint_module = SecondaryAssociationSample.hud + 0x100

    def __init__(self, image, case):
        super().__init__(image)
        self.case = case
        self.events = []
        self.random_draws = iter(case.random_draws)
        self.put("Q", 0x49EDC0, self.sprint_module)
        self.put("2Q", 0x4A4EC0, 0, 0)  # Leave the window dispatch unavailable.

        player_vtable = self.vtable + 0x800
        self.put("Q", player_vtable + 0x1C8, self.exit + 0x118)
        self.stub(self.exit + 0x118, lambda *_: self.integer_result(case.candidate_id))
        self.put("Q", player_vtable + 0x110, self.exit + 0x120)
        self.stub(self.exit + 0x120, self.read_sprinting)
        self.put("Q", player_vtable + 0x128, self.exit + 0x130)
        self.stub(self.exit + 0x130, self.write_sprinting)
        self.put("Q", player_vtable + 0x228, self.exit + 0x140)
        self.stub(self.exit + 0x140, lambda *_: self.integer_result(case.passenger))
        self.put("Q", player_vtable + 0x140, self.exit + 0x160)
        self.stub(self.exit + 0x160, lambda *_: self.integer_result(case.grounded))

        self.put("Q", self.module + 0xF870, self.vtable + 0xC00)
        self.put("Q", self.vtable + 0xC10, self.exit + 0x150)
        self.stub(self.exit + 0x150, self.random_sample)
        self.put("Q", self.window + 0x358, self.exit + 0x170)
        self.stub(self.exit + 0x170, self.write_binding)
        self.stub(0xE68E0, self.schedule_delay)
        hold_slot = self.sprint_module + 0x94
        self.cpu.hook_add(UC_HOOK_MEM_WRITE, self.record_hold, begin=hold_slot, end=hold_slot + 3)

    def stub(self, address, callback):
        # Continue past the stop used by the association publication fixture.
        if address != ACTION:
            super().stub(address, callback)

    def select_candidate(self, *_):
        super().select_candidate()
        self.put("f", self.reg(UC_X86_REG_R9), 10.0 if self.case.exceeds_range else 8.0)

    def record_write(self, cpu, access, address, size, value, data):
        super().record_write(cpu, access, address, size, value, data)
        self.events.append(("id", self.writes[-1]))

    def record_hold(self, _cpu, _access, address, size, value, _data):
        assert address == self.sprint_module + 0x94 and size == 4
        self.check_resampled_threshold()
        self.events.append(("hold", value))

    def integer_result(self, value):
        self.set(UC_X86_REG_RAX, value & 0xFFFFFFFF)

    def read_sprinting(self, *_):
        self.events.append(("read sprint",))
        self.integer_result(self.case.sprinting)

    def write_sprinting(self, *_):
        self.events.append(("player", self.reg(UC_X86_REG_R8)))

    def write_binding(self, *_):
        self.events.append(("binding", self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_R9)))

    def schedule_delay(self, *_):
        self.events.append(("delay",))

    def check_resampled_threshold(self):
        expected = 0.9 if self.case.fixed_legacy_cooldown else 0.8325
        threshold, = self.get("f", self.module + 0x10320)
        assert isclose(threshold, expected, abs_tol=1e-7), (self.case.name, threshold)

    def random_sample(self, *_):
        sample = next(self.random_draws, 0.5)
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", sample))[0])

    def run_producer(self):
        case = self.case
        self.candidate = self.target if case.has_candidate else 0
        self.put("Q", self.context + 0x118, self.player if case.valid_frame else 0)
        self.put("B", self.context + 0x64, case.interaction)
        self.put("B", self.config + 0x373, case.wait_for_descent)
        self.put("i", self.config + 0x36C, case.fixed_legacy_cooldown)
        self.put("f", self.config + 0x378, 90.0)
        self.put("i", self.target + 0xE0, case.candidate_id)
        self.put("i", self.player + 0xC8, 0)
        self.put("i", self.player + 0xD0, 10)
        self.put("d", self.player + 0x148, case.y)
        self.put("B", self.player + 0x195, 0xFF)
        self.put("B", self.player + 0x18A, 0xFF)
        self.put("B", self.window + 0x22C, 0xFF)
        self.put("6i", self.hud + 0x94, -1, -1, case.lower_id, PRIOR_ID, case.higher_id, -1)
        self.put("Ii", self.module + 0x102F8, case.ground_ticks, case.ticks)
        self.put("d", self.module + 0x10300, 8.0)
        self.put("2fB", self.module + 0x1031C, case.last_cooldown, case.threshold, case.already_attempted_range)

        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.cpu.emu_start(EVENT, self.exit, count=2000)

        assert self.reg(UC_X86_REG_RIP) == self.exit, case.name
        assert self.get("i", self.association_slot) == (case.published_id,), (case.name, self.events)
        assert self.get("I", self.module + 0x102F8) == (case.final_ground_ticks,), case.name
        final_ticks = 0 if case.outcome != "early" else case.ticks + int(case.valid_frame)
        assert self.get("i", self.module + 0x102FC) == (final_ticks,), case.name

        if case.outcome == "hold":
            assert self.events == [
                ("id", case.published_id), ("read sprint",), ("hold", 1), ("binding", 8, 0),
                ("player", 0), ("delay",),
            ], (case.name, self.events)
            assert self.get("B", self.player + 0x18A) == (0,), case.name
            assert self.get("B", self.window + 0x22C) == (0,), case.name
        elif case.outcome == "publish":
            expected = [("id", case.published_id)]
            if not case.sprinting:
                expected.append(("read sprint",))
            assert self.events == [*expected, ("delay",)], (case.name, self.events)
            self.check_resampled_threshold()
        else:
            assert all(event[0] == "id" for event in self.events), (case.name, self.events)
        if case.outcome != "hold":
            assert self.get("B", self.window + 0x22C) == (0xFF,), case.name
        assert self.get("i", self.sprint_module + 0x94) == (int(case.outcome == "hold"),), case.name


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    for path in parser.parse_args().images:
        image = path.read_bytes()
        for case in CASES:
            ProducerSample(image, case).run_producer()
        print(f"{path}: {len(CASES)} sprint hold producer cases matched")


if __name__ == "__main__":
    main()
