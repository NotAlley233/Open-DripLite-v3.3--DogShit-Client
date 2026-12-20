"""Compare the passive inventory hint with stage-16 text draws from both images."""

import argparse
import sys
from itertools import product
from pathlib import Path
import struct
import subprocess
from typing import NamedTuple

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_queue_differential import QueueSample
from tests.utility.anti_bot_radar_id_sources_sample import Stage2Sample


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


class Viewport(NamedTuple):
    width: int
    height: int
    text_width: float
    populated: bool


class HintSample(QueueSample):
    render_context = QueueSample.context + 0x500

    def __init__(self, image, viewport):
        super().__init__(image)
        self.raw_height = viewport.height
        self.raw_width = viewport.width
        self.text_width = viewport.text_width
        self.populated = viewport.populated
        self.put("Q", self.vtable + 0x78, self.exit + 0xb0)
        self.stub(self.exit + 0xb0, self.draw)
        self.labels = (self.strings, self.strings + 0x80)
        for index, (address, label) in enumerate(zip(self.labels, (b"First supply", b"Second supply"), strict=True)):
            wrapper = self.objects + index * 16
            self.put("Q", self.hud + 0xe8 + index * 16, wrapper)
            self.put("Q", wrapper + 8, address)
            self.cpu.mem_write(address, label + b"\0")

    def label_width(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.font
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == bits(10)
        assert self.reg(UC_X86_REG_R9) == 0x7fffffff
        self.measured = self.reg(UC_X86_REG_RDX)
        assert self.measured in self.labels
        self.float_result(self.text_width)

    def draw(self, *_):
        assert self.drawn is None
        assert self.reg(UC_X86_REG_RCX) == self.font
        assert self.reg(UC_X86_REG_RDX) == self.render_context
        assert self.reg(UC_X86_REG_R8) == self.measured
        assert self.get("I", self.font + 0x129a8) == (bits(0.1),)
        stack = self.reg(UC_X86_REG_RSP)
        x = self.reg(UC_X86_REG_XMM3) & 0xffffffff
        y, = self.get("I", stack + 0x28)
        assert self.get("I", stack + 0x30) == (bits(10),)
        color_address, = self.get("Q", stack + 0x38)
        argb, = self.get("I", color_address)
        self.drawn = self.labels.index(self.measured) + 1, x, y, argb

    def frame(self, enabled, hotbar_first, hotbar_second, inventory_first, inventory_second, now):
        self.measured = None
        self.drawn = None
        self.put("B", self.config + 0x403, enabled)
        self.put("4i", self.hud + 0xb8c, hotbar_first, hotbar_second, inventory_first, inventory_second)
        self.put("Q", self.context + 0x50, now)
        raw_size = self.raw_height, self.raw_width
        self.put("2i", self.window + 0xd4, *(raw_size if self.populated else (-1, -1)))
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, self.render_context)
        self.cpu.emu_start(0xbd170, self.exit, count=5000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert self.get("I", self.font + 0x129a8) == (0,)
        if self.drawn is None:
            assert self.measured is None
            return 0, 0, 0, 0
        assert self.get("2i", self.window + 0xd4) == raw_size
        return self.drawn


class InventorySample(Stage2Sample):
    def __init__(self, image):
        super().__init__(image)
        self.hint = self.take(0xba0)
        self.inventory = self.take(8)
        self.first_stack = self.take(0x60)
        self.second_stack = self.take(0x60)
        item = self.take(0x28)
        self.put("B", self.first_stack + 0x54, 1)
        self.put("Q", self.second_stack + 0x28, item)
        self.put("i", item + 0x24, 282 if self.get("i", 0x49e208) == (15,) else 880)
        self.put("Q", self.player + 0x28, self.inventory)
        self.put("Q", self.hint, self.module_vtable)
        self.put("Q", self.module_vtable + 0x38, 0xba9d0)
        subscriber, = self.get("Q", self.buckets + 2 * 24)
        self.put("Q", subscriber, self.hint)
        self.put("B", self.buckets + 0x1c8 + 2, 1)
        self.put("B", self.config + 0x403, 1)
        self.cpu.hook_add(UC_HOOK_CODE, self.count_stage2, begin=0xba9d0, end=0xba9d0)
        self.stub(0xbb260, lambda *_: None)  # Shared refill maintenance preceding the inventory counters.
        self.stub(0x3ac80, self.slot)
        self.hook_bridge(0x60, self.empty_inventory)
        self.slots = {0: self.first_stack, 8: self.second_stack, 9: self.first_stack, 35: self.second_stack}
        self.visited = []
        self.checks = 0

    def slot(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.inventory
        index = self.reg(UC_X86_REG_R8)
        self.visited.append(index)
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.slots.get(index, 0), 0)

    def empty_inventory(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0)

    def observe(self, tick, counts, *, dispatch=False, scan=False):
        self.visited.clear()
        self.phase(tick, dispatch=dispatch, expected=False)
        assert self.get("4i", self.hint + 0xb8c) == counts
        assert self.visited == (list(range(9, 36)) + list(range(9)) if scan else [])
        self.checks += 1

    def check_lifecycle(self):
        empty, both = (0, 0, 0, 0), (1, 1, 1, 1)
        self.observe(0, empty)
        self.observe(1, both, dispatch=True, scan=True)
        self.slots = {9: self.second_stack, 10: self.second_stack}
        for tick, offset in enumerate((0x10, 0x18, 0x28), 2):
            reference, = self.get("Q", self.context + offset)
            original, = self.get("Q", reference)
            self.put("Q", reference, 0)
            self.observe(tick, both)
            self.put("Q", reference, original)
            self.observe(tick, both)
        self.put("Q", self.context + 0x108, 2)  # Replace the world wrapper at the already-consumed tick.
        self.observe(4, both)
        self.observe(5, (0, 0, 0, 2), dispatch=True, scan=True)
        self.put("B", self.config + 0x403, 0)
        self.observe(5, (0, 0, 0, 2))
        self.observe(6, empty, dispatch=True)
        self.put("B", self.config + 0x403, 1)
        self.observe(6, empty)
        self.slots = {0: self.first_stack, 8: self.second_stack, 9: self.second_stack}
        self.observe(7, (1, 1, 0, 1), dispatch=True, scan=True)
        self.put("Q", self.player + 0x28, 0)
        self.observe(8, (1, 1, 0, 0), dispatch=True)
        self.put("Q", self.player + 0x28, self.inventory)
        self.slots = {0: self.second_stack, 9: self.first_stack, 10: self.first_stack}
        self.observe(8, (1, 1, 0, 0))
        self.observe(9, (0, 1, 2, 0), dispatch=True, scan=True)

        # The main-frame reset opens the next depth slot without consuming the new GUI tick.
        self.put("i", self.gui, 10)
        self.put("B", 0x49eae0, 1)
        self.cpu.emu_start(0x2e8dc, 0x2e8e6, count=1)
        assert self.reg(UC_X86_REG_RIP) == 0x2e8e6
        assert self.get("B", 0x49eae0) == (0,)
        assert self.get("i", 0x49eae4) == (9,)
        self.slots = {9: self.second_stack}
        self.observe(10, (0, 0, 0, 1), dispatch=True, scan=True)
        self.slots = {9: self.first_stack}
        self.observe(10, (0, 0, 0, 1))

        self.gui = 0
        self.observe(0, (0, 0, 1, 0), dispatch=True, scan=True)
        self.observe(0, (0, 0, 1, 0))
        return self.checks


def cases():
    for values in product((0, 1), (0, 2, 3), (0, 2, 3), (0, 1), (0, 1)):
        yield (*values, 1357)
    for values in (
        (1, -1, -1, -1, 1), (1, -1, -1, 1, -1), (1, 0, 0, -1, -1),
        (1, -2**31, 2**31 - 1, 2**31 - 1, 2**31 - 1),
        (1, 2**31 - 1, -2**31, 2**31 - 1, 2**31 - 1),
        (1, 2**31 - 1, 2**31 - 1, 2**31 - 1, 2**31 - 1),
    ):
        yield (*values, 1357)
    for now in (*range(500), 1000, 2**32, 2**40 + 777, 2**63, 2**64 - 1):
        yield (1, 2, 2, 1, 1, now)


def native_trace(executable, viewport, frames):
    geometry = bits(viewport.width / 2), bits(viewport.height / 2), bits(viewport.text_width)
    lines = [" ".join(map(str, (*frame, *geometry))) for frame in frames]
    output = subprocess.run([executable.resolve()], input="\n".join(lines) + "\n", text=True,
                            stdout=subprocess.PIPE, check=True)
    return [tuple(map(int, line.split())) for line in output.stdout.splitlines()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    frames = tuple(cases())
    viewports = (Viewport(639, 271, 31.25, True), Viewport(741, 385, 67.333, False))
    traces = [native_trace(args.executable, viewport, frames) for viewport in viewports]
    for path in args.images:
        image = path.read_bytes()
        stage_two = InventorySample(image).check_lifecycle()
        for viewport, trace in zip(viewports, traces, strict=True):
            sample = HintSample(image, viewport)
            for frame, actual in zip(frames, trace, strict=True):
                expected = sample.frame(*frame)
                assert actual == expected, (viewport, frame, actual, expected)
        print(f"{path}: {stage_two} inventory stage-2 steps and {len(frames) * len(viewports)} matching draws")


if __name__ == "__main__":
    main()
