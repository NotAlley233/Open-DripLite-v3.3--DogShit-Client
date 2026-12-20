"""Replay module #15 stage 2, stage 5, and stop against both originals."""

import argparse
import sys
from dataclasses import dataclass, replace
from pathlib import Path
import random
import subprocess
from sys import float_info

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
                              UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.utility.refill_sample import RefillSample


@dataclass(frozen=True)
class Frame:
    operation: str = "phase5"
    now: int = 1000
    gates: int = 23
    options: int = 0
    speed: int = 6
    key: int = 0xa0
    pressed: int = 1
    partial_tick: float = 0.5
    sample: float = 0.5
    forward: int = 1
    supported: int = 1
    title: int = -1
    local: str = "WEXM" + "." * 32
    menu: str = "F.MWEXSO" + "." * 19

    def command(self, version, modern):
        return " ".join(map(str, (self.operation, version, int(modern), self.now, self.gates, self.options,
                                  self.speed, self.key, self.pressed, self.partial_tick, self.sample, self.forward,
                                  self.supported, self.title, self.local, self.menu)))


class TransferSample(RefillSample):
    plan_memory = RefillSample.module + 0x3400
    plan_records = plan_memory + 0xc0
    plan_items = plan_memory + 0x340
    title_record = plan_memory + 0x800

    def __init__(self, image, version):
        super().__init__(image, version)
        self.stub(0xe6260, self.convert_key)
        self.stub(0x587c0, self.read_container_slots)
        self.stub(0x73d20, self.read_inventory)
        self.stub(0x7d970, self.read_title)
        self.stub(0x4070, lambda *_: self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RCX)))
        self.stub(0x464430, self.find_substring)
        self.stub(0x7db20, self.build_plan)
        self.stub(0x7e3d0, lambda *_: None)
        self.stub(0x4226e0, lambda *_: None)
        for slot, entry, callback in (
            (self.screen_table + 0x20, self.exit + 0x600, self.check_type),
            (self.item_table + 0x28, self.exit + 0x610, self.item_maximum),
        ):
            self.put("Q", slot, entry)
            self.stub(entry, callback)
        self.put("Q", self.title_record + 0x10, self.title_record + 0x20)
        self.put("5s", self.title_record + 0x40, b"good\0")
        self.put("7s", self.title_record + 0x50, b"second\0")
        for index in range(len(self.items)):
            self.put("i", self.item_base + index * self.item_size + 0x3c, -1)

    def reset(self):
        self.cpu.mem_write(self.module, bytes(0xb78))
        self.put("11i", self.module + 0x94, *([-1] * 11))
        self.put("2Q", self.module + 0x110, self.title_record + 0x40, self.title_record + 0x40)
        self.put("Q", self.module + 0x130, self.title_record + 0x50)
        self.put("Q", self.module + 0x140, self.random_table)
        self.put("i", self.module + 0xb6c, -1)
        self.put("128i", self.filters, *([-1] * 128))

    def read_clock(self, *_):
        self.events.append("C")
        super().read_clock()

    def read_menu(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.menu, 0)

    def read_menu_slot(self, *_):
        slot = self.reg(UC_X86_REG_R9)
        self.write_item(self.frame.menu[slot] if self.frame.menu != "-" and slot < len(self.frame.menu) else ".")

    def read_container_slots(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.menu_slots if self.frame.menu != "-" else 0, 0)

    def read_title(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.title_record if self.frame.title >= 0 else 0, 0)

    def find_substring(self, *_):
        def string(address):
            return bytes(self.cpu.mem_read(address, 7)).split(b"\0", 1)[0]

        address = self.reg(UC_X86_REG_RCX)
        offset = string(address).find(string(self.reg(UC_X86_REG_RDX)))
        self.set(UC_X86_REG_RAX, address + offset if offset >= 0 else 0)

    def check_type(self, *_):
        self.set(UC_X86_REG_RAX, self.frame.supported)

    def item_maximum(self, *_):
        code = self.compact_item()
        self.set(UC_X86_REG_RAX, 1 if code == "W" else 64)

    def item_id(self, *_):
        code = self.compact_item()
        self.set(UC_X86_REG_RAX, 0 if code == "E" else ord("M" if code == "X" else code))

    def build_plan(self, *_):
        assert self.reg(UC_X86_REG_R9) == self.config + 0x1b0
        assert self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28) == (self.config + 0x1b4,)
        plan = self.plan_memory
        buckets, node, items = plan + 0x50, plan + 0x60, plan + 0x90
        slots = [index for index, code in enumerate(self.frame.menu) if code not in ".E"]
        self.cpu.mem_write(plan, bytes(0x750))
        if slots:
            self.put("4Q", plan, buckets, 2, node, 1)
            self.put("Q", buckets, plan + 0x10)
            self.put("2Qi4x2Q", node, 0, 12, 12, items, 0)
            self.put("3Q", items + 0x10, self.plan_records, self.plan_records + 16 * len(slots),
                     self.plan_records + 16 * len(slots))
            for index, slot in enumerate(slots):
                record = self.plan_items + 16 * index
                self.put("2Q", self.plan_records + 16 * index, record, 0)
                self.put("8x2i", record, 12, slot)
        self.put("Q", self.reg(UC_X86_REG_RCX), plan)

    def prepare(self, frame):
        self.frame = frame
        self.gates = frame.gates
        self.events = []
        self.clicked_edge = 0
        self.put("3Q", self.context + 0x200, self.window if frame.gates & 2 else 0,
                 self.player if frame.gates & 1 else 0, self.settings if frame.gates & 4 else 0)
        self.put("f", self.context + 0x58, frame.partial_tick)
        self.put("2B", self.context + 0x67, bool(frame.gates & 8), bool(frame.gates & 16))
        self.put("Q", self.player + 0x28, self.inventory if frame.local != "-" else 0)
        self.put("B", self.menu + 0x50, 0xff)
        self.put("2i", self.menu + 0x48, self.gui_y if frame.now & 1 else -1, self.gui_x if frame.now & 2 else -1)
        self.put("2i", self.window + 0xd4, self.raw_height if frame.now & 1 else -1,
                 self.raw_width if frame.now & 2 else -1)
        self.put("2d", self.window + 0xe0, self.logical_height if frame.now & 2 else float_info.max,
                 self.logical_width if frame.now & 1 else float_info.max)
        self.put("i", self.inventory + 0x47c, -2)
        self.put("i", self.settings + 0x2c, -1)
        self.put("i", self.settings + 0x4c, -1)
        self.put("2B2xi", self.config + 0x1a8, bool(frame.options & 1), bool(frame.options & 2), frame.speed)
        self.put("7s", self.title_record + 0x20, b"second\0" if frame.title else b"reject\0")

    def step(self, frame):
        self.prepare(frame)
        if frame.operation == "reset":
            self.reset()
        elif frame.operation == "key":
            self.call(0x7d940, self.module, frame.key, 0, frame.pressed)
        elif frame.operation == "stop":
            self.call(0x7e3c0, self.module, self.context)
        else:
            self.put("i", self.phase, 2 if frame.operation == "phase2" else 5)
            self.call(0x7d960, self.module, self.context, self.phase)

        return self.snapshot()

    def snapshot(self):
        active, physical, synthetic, _, resumed, close, delayed = self.get("7B", self.module + 0xb70)
        plan, = self.get("Q", self.module + 0xc8)
        filters, = self.get("B", self.module + 0xc0)
        attempts, capacity, last = self.get("3i", self.module + 0xb64)
        delay, started = self.get("2Q", self.module + 0xb30)
        assert self.clicked_edge == 0
        return " ".join((*map(str, (active, int(bool(plan)), filters, physical, synthetic, resumed, close, delayed,
                                    attempts, capacity, last, started, delay)), *self.events))


class TransferCapacitySample(TransferSample):
    backing_slot = TransferSample.base + 0x37200

    def __init__(self, image, version):
        super().__init__(image, version)
        self.put("Q", self.inventory_table + 0x18, self.backing_slot)
        self.stub(self.backing_slot, self.read_backing_slot)
        self.cpu.hook_add(UC_HOOK_CODE, self.record_slot, begin=0x3ac80, end=0x3ac80)
        self.backing_reads = []
        self.capacity_reads = []
        self.acceptance_reads = []
        self.metadata_reads = []
        self.replace_empty_stack = False

    def stub(self, address, callback):
        if address != 0x3ac80:
            super().stub(address, callback)

    def record_slot(self, *_):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        slot = self.reg(UC_X86_REG_R8)
        if caller == 0x7bf8b:
            self.capacity_reads.append(slot)
        else:
            assert caller in (0x7c206, 0x7c337), hex(caller)
            if caller == 0x7c206:
                self.acceptance_reads.append([])
            self.acceptance_reads[-1].append(slot)

    def read_backing_slot(self, *_):
        slot = self.reg(UC_X86_REG_R9)
        code = self.frame.local[slot]
        # Model the ID-0 filtering of the slot bridge under the real cache.
        if code == "E":
            code = "W" if self.replace_empty_stack and slot in self.backing_reads else "."
        self.backing_reads.append(slot)
        self.write_item(code)

    def item_count(self, *args):
        self.metadata_reads.append(("count", self.compact_item()))
        super().item_count(*args)

    def item_maximum(self, *args):
        self.metadata_reads.append(("maximum", self.compact_item()))
        super().item_maximum(*args)

    @classmethod
    def check_capacity(cls, image, version):
        frame = Frame(operation="phase2")
        slots = list(range(36))
        sample = cls(image, version)
        sample.step(replace(frame, local="X" * 36))
        assert sample.capacity_reads == sample.backing_reads == slots
        assert sample.acceptance_reads == [slots] * 36
        assert sample.get("i", sample.module + 0xb68) == (0,)

        sample = cls(image, version)
        sample.step(replace(frame, local="FXM" + "W" * 33))
        assert sample.capacity_reads == sample.backing_reads == slots
        assert sample.acceptance_reads == [[0], [0, 1, 2], [0, 1, 2]] + [slots] * 33
        assert sample.metadata_reads == [(field, code) for code in "FXMW" for field in ("count", "maximum")]
        assert sample.get("i", sample.module + 0xb68) == (2,)

        sample = cls(image, version)
        sample.replace_empty_stack = True
        sample.step(replace(frame, local="XEM" + "W" * 33))
        assert sample.capacity_reads == slots
        assert sample.backing_reads == [0, 1, 1] + slots[2:]
        assert sample.acceptance_reads == [[0, 1], slots, [0, 1, 2]] + [slots] * 33
        assert sample.get("i", sample.module + 0xb68) == (1,)

        sample = cls(image, version)
        sample.step(replace(frame, local="-"))
        assert not (sample.capacity_reads or sample.acceptance_reads or sample.backing_reads)
        assert sample.get("i", sample.module + 0xb68) == (0,)

        sample = cls(image, version)
        sample.prepare(replace(frame, local="FM" + "W" * 34))
        candidate = sample.item_base + sample.items.index("X") * sample.item_size
        sample.put("4Q", sample.plan_memory, sample.inventory, 0, candidate, 0)
        sample.call(0x7c1e0, 0, sample.plan_memory, sample.plan_memory + 16)
        assert sample.reg(UC_X86_REG_RAX) & 0xff == 1
        assert sample.acceptance_reads == [[0, 1]]
        assert sample.metadata_reads == [("count", "M"), ("maximum", "M")]
        return 5


class TransferLifecycleSample(TransferSample):
    bus = TransferSample.heap + 0x8000
    client = bus + 0x200
    host_table = client + 0x100
    render_state = host_table + 0x100
    directory = render_state + 0x40
    timer = directory + 0x20
    table = timer + 0x40
    stages = table + 0x40
    clear_target = TransferSample.exit + 0x640

    def __init__(self, image, version):
        super().__init__(image, version)
        self.clear_reads = []
        self.callbacks = []
        self.put("Q", 0x49ead8, self.render_state)
        self.put("I", self.render_state + 0x20, 0x2c981288)
        self.put("Q", 0x49eb58, self.clear_target)
        self.put("B", 0x49eb60, 1)
        self.put("i", 0x49eae4, 0)
        self.put("Q", 0x49ea48, self.bus)
        self.put("Q", 0x465680, self.bus + 0x1e0)
        self.put("Q", 0x49eaf8, self.timer)
        self.put("Q", self.context, self.client)
        self.put("Q", self.client, self.client + 0x40)
        self.put("Q", self.client + 0x40, self.host_table)
        tick_reader = self.clear_target + 0x10
        self.put("Q", self.host_table + 0x48, tick_reader)
        self.stub(tick_reader, self.read_tick)
        self.stub(0xe8d20, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.stub(0x30e70, lambda *_: None)
        self.stub(0x30f90, lambda *_: None)
        self.stub(0x30e900, lambda *_: self.set(UC_X86_REG_RAX, 0))
        self.stub(0x31530, self.copy_frame)

        image_base = self.get("Q", 0x469e48)[0] - 0x7e160
        self.put("Q", self.module, self.table)
        self.put("3Q", self.module + 0x60, self.stages, self.stages + 8, self.stages + 8)
        self.put("2i", self.stages, 5, 2)
        self.put("Q", self.directory, self.module)
        for offset, target in ((0x10, 0x49070), (0x20, 0x7e390), (0x28, 0x3e380),
                               (0x30, 0x7e3c0), (0x38, 0x7d960)):
            assert self.get("Q", 0x469e48 + offset)[0] - image_base == target
            self.put("Q", self.table + offset, target)
        self.stub(0x3da90, lambda *_: self.put(
            "3Q", self.reg(UC_X86_REG_RCX), self.directory, self.directory + 8, self.directory + 8))
        self.stub(0x3e680, lambda *_: self.set(UC_X86_REG_RAX, self.client))
        self.cpu.hook_add(UC_HOOK_CODE, self.record_callback, begin=0x7d960, end=0x7d960)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.callbacks.append("stop"), begin=0x7e3c0, end=0x7e3c0)

    def read_clock(self, _cpu, address, *_):
        if address == 0x4228c0:
            self.clear_reads.append("clock")
            self.set(UC_X86_REG_RAX, self.frame.now * 1000)
        else:
            super().read_clock()

    def read_tick(self, *_):
        self.clear_reads.append("tick")
        self.set(UC_X86_REG_RAX, self.tick & 0xffffffff)

    def copy_frame(self, *_):
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), bytes(self.cpu.mem_read(self.context, 0x78)))

    def record_callback(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.module
        self.callbacks.append(f"phase{self.get('i', self.reg(UC_X86_REG_R8))[0]}")

    def clear(self, frame, tick, expected, *, mask=0x100, fresh=True, read=True):
        if fresh:
            self.cpu.emu_start(0x2e8dc, 0x2e8e6, count=1)
        self.prepare(frame)
        self.tick = tick
        self.clear_reads.clear()
        self.callbacks.clear()
        self.call(0x2de20, self.clear_target, mask)
        # The first two matching clears take wall time. Only the first reads the GUI tick.
        expected_reads = (["clock"] if mask == 0x100 else []) + (["tick"] if read else [])
        assert self.clear_reads == expected_reads, self.clear_reads
        if read:
            assert self.get("i", 0x49eae4) == (tick,)
        return self.check(expected)

    def main_span(self, start, end):
        stack = self.stack - 0x200 - 8
        self.cpu.mem_write(stack - 0x800, bytes(0xa00))
        self.set(UC_X86_REG_RSP, stack)
        self.cpu.mem_write(stack + 0x50, bytes(self.cpu.mem_read(self.context, 0x78)))
        self.put("Q", stack + 0xa0, self.frame.now)
        self.cpu.emu_start(start, end, count=100000)
        assert self.reg(UC_X86_REG_RIP) == end

    def configure(self, frame, enabled, expected):
        self.prepare(frame)
        self.callbacks.clear()
        self.put("B", self.config + 0x1a0, enabled)
        self.main_span(0x2e966, 0x2ea0f)
        assert self.get("B", self.module + 0x84) == (enabled,)
        assert self.get("B", self.bus + 0x1ca) == (enabled,)
        assert self.get("B", self.bus + 0x1cd) == (enabled,)
        return self.check(expected)

    def phase5(self, frame, steps, expected):
        self.prepare(frame)
        self.callbacks.clear()
        self.put("i", self.timer + 0x30, steps)
        self.main_span(0x2ea8d, 0x2eabf)
        return self.check(expected)

    def check(self, expected):
        assert self.callbacks == ([expected] if expected else []), self.callbacks
        return self.snapshot()


def compare_lifecycle(sample, binary):
    base = Frame(options=1)
    sample.prepare(base)
    previous = sample.snapshot()
    observed = [previous]
    frames = [replace(base, operation="reset")]
    checkpoints = 0

    def record(raw, frame, operation=None):
        nonlocal previous, checkpoints
        if operation:
            frames.append(replace(frame, operation=operation))
            observed.append(raw)
        else:
            # A skipped callback changes neither the state nor the event trace.
            assert raw == " ".join(previous.split()[:13])
        previous = raw
        checkpoints += 1

    record(sample.clear(base, 0, None), base)
    record(sample.clear(base, 1, None), base)
    record(sample.configure(base, True, None), base)
    record(sample.clear(base, 1, None), base)
    record(sample.clear(base, 2, None, mask=0x4100, read=False), base)
    record(sample.clear(base, 2, "phase2", fresh=False), base, "phase2")
    record(sample.clear(base, 3, None, fresh=False, read=False), base)
    for tick, gate in enumerate((1, 2, 4), 3):
        missing = replace(base, gates=base.gates ^ gate)
        record(sample.clear(missing, tick, None), missing)
        record(sample.clear(base, tick, None), base)

    record(sample.phase5(base, 0, None), base)
    record(sample.phase5(base, 3, "phase5"), base, "phase5")
    moved = replace(base, now=1050)
    record(sample.phase5(moved, 1, "phase5"), moved, "phase5")
    missing = replace(base, now=1051, gates=0, partial_tick=0.9375)
    record(sample.phase5(missing, 3, "phase5"), missing, "phase5")
    record(sample.configure(missing, False, "stop"), missing, "stop")
    assert f" K 3 {0x2a if sample.modern else 0xa0} 0 56" in previous
    record(sample.phase5(missing, 3, None), missing)
    record(sample.clear(base, 6, None), base)
    record(sample.configure(base, True, None), base)
    record(sample.clear(base, 6, None), base)
    record(sample.clear(base, 0, "phase2"), base, "phase2")
    resumed = replace(base, now=1200)
    record(sample.phase5(resumed, 2, "phase5"), resumed, "phase5")
    lost = replace(base, gates=7, now=1201)
    record(sample.phase5(lost, 1, "phase5"), lost, "phase5")
    assert previous.split()[:5] == ["0", "0", "1", "0", "1"]
    record(sample.phase5(lost, 1, "phase5"), lost, "phase5")
    assert previous.split()[:5] == ["0", "0", "0", "0", "0"]

    native = run_native(binary, frames, sample.version, sample.modern)
    for expected, actual, frame in zip(observed, native, frames, strict=True):
        assert expected == actual, (frame, expected, actual)
    return checkpoints


def cases(version):
    base = Frame()
    for options in range(4):
        for title in (-1, 0, 1):
            frame = replace(base, options=options, title=title)
            yield replace(frame, operation="reset")
            yield replace(frame, operation="phase2")
            if options == 1 and title == 1:
                yield replace(frame, operation="key", key=0xa1)
            yield frame
            for time in (1049, 1050, 1080, 1100, 1180, 1260, 1340, 1420, 1500, 1650, 1700):
                yield replace(frame, now=time)
            yield replace(frame, operation="phase2", gates=7, now=1710)
            yield replace(frame, gates=7, now=1720)
            yield replace(frame, operation="stop", now=1730)

    for local, menu, next_menu in (("W" * 36, "F", "F"), ("X" * 35 + "M", "F", "F"),
                                   ("X" * 35 + "M", "M", "M"), ("W" + "." * 35, "FM", "F.")):
        frame = replace(base, local=local, menu=menu)
        yield replace(frame, operation="reset")
        yield replace(frame, operation="phase2")
        yield frame
        yield replace(frame, now=1200, menu=next_menu)
        yield replace(frame, now=1250, gates=7)

    rng = random.Random(15 + version)
    for _ in range(64):
        local = "".join(rng.choices(".EWFOMX", k=36))
        menu = "".join(rng.choices(".EWFOMX", k=rng.choice((9, 27, 36))))
        frame = replace(base, options=rng.randrange(4), title=rng.randrange(-1, 2),
                        local=local, menu=menu, speed=rng.randrange(-2, 15), sample=rng.random(),
                        partial_tick=rng.random(), forward=rng.randrange(2))
        yield replace(frame, operation="reset")
        yield replace(frame, operation="phase2", gates=rng.choice((7, 23, 31)),
                      supported=rng.randrange(2))
        yield replace(frame, operation="key", key=rng.choice((0xa0, 0xa1, 65)), pressed=rng.randrange(2))
        yield replace(frame, now=1000)
        yield replace(frame, now=1049)
        yield replace(frame, now=1050)
        yield replace(frame, now=1150, menu=rng.choice((menu, "." * len(menu), "-")))
        yield replace(frame, now=1200, gates=rng.choice((7, 23, 31)))
        yield replace(frame, operation="phase2", now=1210, local=rng.choice((local, "-")))
        yield replace(frame, now=1500, gates=rng.choice((0, 7, 23, 31)))
        yield replace(frame, operation="stop", now=1520)


def run_native(binary, frames, version, modern):
    commands = "\n".join(frame.command(version, modern) for frame in frames)
    result = subprocess.run([binary.resolve()], input=commands + "\n", capture_output=True, text=True, check=True)
    return result.stdout.splitlines()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", type=Path, required=True)
    args = parser.parse_args()
    for version, path in zip((15, 54), args.images, strict=True):
        image = path.read_bytes()
        sample = TransferSample(image, version)
        frames = tuple(cases(version))
        for index, (frame, native) in enumerate(zip(frames, run_native(args.native, frames, version, sample.modern), strict=True)):
            original = sample.step(frame)
            assert native == original, (path.parent.name, index, frame, original, native)
        assert sample.direct_moves and sample.shift_moves
        checkpoints = compare_lifecycle(TransferLifecycleSample(image, version), args.native)
        capacity = TransferCapacitySample.check_capacity(image, version)
        print(f"{path.parent.name}: {len(frames)} transfer checkpoints, "
              f"{sample.direct_moves} quick moves, {sample.shift_moves} shift clicks, {checkpoints} lifecycle checkpoints, "
              f"{capacity} capacity and inventory-cache cases")

    # The reconstruction keeps slot 53 separate from the original packed flags.
    large = replace(Frame(), menu="." * 53 + "F")
    large_frames = (replace(large, operation="phase2"), large, replace(large, now=1200))
    native = run_native(args.native, large_frames, 15, False)
    assert " T 53 0" in native[1] and " K 2 27 1 " in native[2], native


if __name__ == "__main__":
    main()
