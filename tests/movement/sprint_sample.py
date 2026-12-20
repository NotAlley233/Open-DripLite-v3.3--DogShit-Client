"""Replay module #35's stage 1, deactivation and secondary-attack tail in both captures."""

import argparse
import sys
from dataclasses import dataclass
from itertools import product
from pathlib import Path
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDI,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


CONSTRUCT, PHASE, DEACTIVATE, SECONDARY_ATTACK = "n", "p", "d", "a"
COLD = 0xff
UNCHANGED = -1


@dataclass(frozen=True)
class Step:
    name: str
    operation: str = PHASE
    interactable: bool = True
    host_sprinting: bool = False
    binding_cache: int = UNCHANGED
    sprint_cache: int = UNCHANGED
    initial_ticks: int = 0

    def native_line(self):
        return (f"{self.operation} {int(self.interactable)} {int(self.host_sprinting)} "
                f"{self.binding_cache} {self.sprint_cache} {self.initial_ticks}")


class Module35Sample(Sample):
    module = Sample.heap
    settings = Sample.heap + 0x200
    player = Sample.heap + 0x600
    holders = Sample.context + 0x200
    settings_bridge = Sample.heap + 0xa00
    player_bridge = Sample.heap + 0xa08
    reference_methods = Sample.heap + 0xa20
    settings_methods = Sample.heap + 0xb00
    player_methods = Sample.heap + 0xc00
    reference_offset = 0x40

    def __init__(self, image, settings_indirect, player_indirect):
        super().__init__(image)
        image_base = self.get("Q", 0x465210)[0] - 0x49e208
        vtable_base = self.get("Q", 0x467968)[0] - image_base
        self.module_vtable = vtable_base + 0x10
        self.put("Q", 0x467968, vtable_base)
        for slot, entry in ((0x30, 0xbf1a0), (0x38, 0xbf090)):
            assert self.get("Q", self.module_vtable + slot)[0] - image_base == entry
            self.put("Q", self.module_vtable + slot, entry)
        self.put("Q", 0x49edc0, self.module)

        self.put("Q", self.context + 0x28, self.holders)
        self.put("Q", self.context + 0x18, self.holders + 8)
        self.put("2Q", self.holders, self.settings, self.player)
        self.put("Q", self.settings_bridge, self.settings_methods)
        self.put("Q", self.player_bridge, self.player_methods)
        self.references = {}
        self.handles = {}
        for index, (wrapper, bridge, indirect) in enumerate((
            (self.settings, self.settings_bridge, settings_indirect),
            (self.player, self.player_bridge, player_indirect),
        ), 1):
            direct_handle = 0x100 + index
            resolved_handle = 0x200 + index
            reference = wrapper + self.reference_offset
            self.put("3Q8xB", wrapper, bridge, direct_handle, reference, indirect)
            self.put("Q", reference, self.reference_methods)
            self.references[reference] = resolved_handle
            self.handles[bridge] = resolved_handle if indirect else direct_handle
        for index, (slot, callback) in enumerate((
            (self.reference_methods + 0x20, self.resolve_reference),
            (self.settings_methods + 0x58, self.set_binding),
            (self.player_methods + 0x110, self.read_sprinting),
            (self.player_methods + 0x128, self.set_sprinting),
        )):
            address = self.exit + 0x100 + index * 8
            self.put("Q", slot, address)
            self.stub(address, callback)

    def resolve_reference(self, *_):
        reference = self.reg(UC_X86_REG_RCX)
        self.set(UC_X86_REG_RAX, self.references[reference])

    def assert_receiver(self, bridge):
        assert self.reg(UC_X86_REG_RCX) == bridge
        assert self.reg(UC_X86_REG_RDX) == self.handles[bridge]

    def set_binding(self, *_):
        self.assert_receiver(self.settings_bridge)
        assert self.reg(UC_X86_REG_R8) == 8
        pressed = self.reg(UC_X86_REG_R9) & 0xff
        assert pressed in (0, 1)
        blocked_ticks, = self.get("i", self.module + 0x94)
        self.events.extend(("bind", pressed, blocked_ticks))

    def read_sprinting(self, *_):
        self.assert_receiver(self.player_bridge)
        assert self.get("B", self.player + 0x18a) == (COLD,)
        self.events.extend(("read", int(self.step.host_sprinting)))
        self.set(UC_X86_REG_RAX, self.step.host_sprinting)

    def set_sprinting(self, *_):
        self.assert_receiver(self.player_bridge)
        sprinting = self.reg(UC_X86_REG_R8) & 0xff
        assert sprinting in (0, 1)
        self.events.extend(("sprint", sprinting))

    def execute(self, entry, end):
        self.cpu.emu_start(entry, end, count=2000)
        assert self.reg(UC_X86_REG_RIP) == end, (self.step.name, hex(self.reg(UC_X86_REG_RIP)))

    def virtual_call(self, slot):
        vtable, = self.get("Q", self.module)
        address, = self.get("Q", vtable + slot)
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.execute(address, self.exit)

    def run(self, step):
        self.step = step
        self.events = []
        self.put("B", self.context + 0x64, step.interactable)
        if step.binding_cache != UNCHANGED:
            self.put("B", self.settings + 0x22c, step.binding_cache)
        if step.sprint_cache != UNCHANGED:
            self.put("B", self.player + 0x18a, step.sprint_cache)

        if step.operation == CONSTRUCT:
            self.set(UC_X86_REG_RSI, self.module)
            self.put("i", self.module + 0x94, -1)
            # Replay the vtable and counter initialization before phase registration.
            self.execute(0x473bf, 0x473d7)
            assert self.get("Q", self.module) == (self.module_vtable,)
            assert self.get("i", self.module + 0x94) == (0,)
            if step.initial_ticks:
                self.put("i", self.module + 0x94, step.initial_ticks)
        elif step.operation == PHASE:
            self.virtual_call(0x38)
        elif step.operation == DEACTIVATE:
            self.virtual_call(0x30)
        else:
            assert step.operation == SECONDARY_ATTACK
            # The selected secondary attack already passed its upstream gates.
            self.set(UC_X86_REG_RDI, self.context)
            self.set(UC_X86_REG_RSP, self.stack - 8)
            self.execute(0xcd72e, 0xcd75f)

        blocked_ticks, = self.get("i", self.module + 0x94)
        binding_cache, = self.get("B", self.settings + 0x22c)
        sprint_cache, = self.get("B", self.player + 0x18a)
        return " ".join(map(str, (blocked_ticks, binding_cache, sprint_cache, *self.events, "end")))


def cases():
    yield Step("constructor initializes the counter", CONSTRUCT, binding_cache=COLD, sprint_cache=COLD)
    yield Step("closed interaction gate leaves both cold caches untouched", interactable=False)
    yield Step("uncached false permits only the binding write")
    yield Step("cached false takes precedence over the live host", host_sprinting=True)
    yield Step("uncached true writes the binding before the sprint read and write",
               host_sprinting=True, sprint_cache=COLD)
    yield Step("cached true writes sprinting without reading the host")
    yield Step("a nonzero warm sprint byte is normalized to one", sprint_cache=2)
    yield Step("deactivation releases binding with a closed interaction gate",
               DEACTIVATE, interactable=False)
    yield Step("deactivation rewrites an already released binding", DEACTIVATE)
    yield Step("the secondary source sets its marker before releasing binding and sprinting",
               SECONDARY_ATTACK, binding_cache=1, sprint_cache=1)
    yield Step("the interaction gate preserves the secondary marker", interactable=False, sprint_cache=COLD)
    yield Step("deactivation preserves the secondary marker and cold sprint cache", DEACTIVATE)
    yield Step("the first interactable phase consumes the marker without host calls", host_sprinting=True)
    yield Step("the second interactable phase resumes with a fresh sprint read", host_sprinting=True)
    yield Step("the same secondary source pauses a later phase", SECONDARY_ATTACK)
    yield Step("another secondary occurrence overwrites the existing marker", SECONDARY_ATTACK, sprint_cache=1)
    yield Step("the repeated source still skips one interactable phase")
    yield Step("the next phase restores binding while sprint remains false")

    for ticks in (2, 0x7fffffff, -1, -0x80000000):
        yield Step(f"seed tick counter {ticks}", CONSTRUCT, initial_ticks=ticks)
        yield Step(f"closed gate preserves {ticks}", interactable=False)
        yield Step(f"check phase entry with {ticks}", host_sprinting=True, sprint_cache=COLD)
        yield Step(f"check next phase after {ticks}", host_sprinting=True)
        yield Step(f"secondary source overwrites the state after {ticks}", SECONDARY_ATTACK, sprint_cache=1)
        yield Step(f"consume the secondary marker after {ticks}")
        yield Step(f"resume after the secondary marker following {ticks}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    steps = tuple(cases())
    native = subprocess.run(
        [str(args.native.resolve())], check=True, capture_output=True, text=True,
        input="\n".join(step.native_line() for step in steps) + "\n",
    )
    results = native.stdout.splitlines()
    for path in args.images:
        image = path.read_bytes()
        for settings_indirect, player_indirect in product((False, True), repeat=2):
            sample = Module35Sample(image, settings_indirect, player_indirect)
            for step, actual in zip(steps, results, strict=True):
                original = sample.run(step)
                assert actual == original, (path, settings_indirect, player_indirect, step.name, actual, original)
        print(f"{path}: {len(steps)} transitions across four settings/player reference combinations")


if __name__ == "__main__":
    main()
