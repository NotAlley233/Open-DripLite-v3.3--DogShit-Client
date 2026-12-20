"""Compare the module #10 inventory swap and timers with both captured images."""

import argparse
import sys
from dataclasses import dataclass, replace
import math
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
                              UC_X86_REG_RDX, UC_X86_REG_RSP, UC_X86_REG_XMM0)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.shared.scheduled_bindings_sample import ScheduledBindingsSample
from tests.shared.scheduled_window_events_sample import WindowSample


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


@dataclass(frozen=True)
class Frame:
    now: int = 1000
    player: bool = True
    world: bool = True
    settings: bool = True
    interactable: bool = True
    inventory_open: bool = False
    health_threshold: int = 10
    delay: int = 150
    restore: bool = True
    health: float = 7
    maximum: float = 20
    first_effect: bool = False
    second_effect: bool = False
    offhand: int = 2  # 0 missing, 1 empty, 2 other item, 3 totem.
    inventory_totem: int = 11
    menu_totem: int = 17
    forward_down: bool = True
    draw: float = 0.5
    operation: str = "step"
    empty_after_swap: bool = False

    def command(self, version, scan_close):
        return (self.operation, version, int(scan_close), self.now, int(self.player), int(self.world),
                int(self.settings), int(self.interactable), int(self.inventory_open), self.health_threshold,
                self.delay, int(self.restore), bits(self.health), bits(self.maximum), int(self.first_effect),
                int(self.second_effect), self.offhand, self.inventory_totem, self.menu_totem,
                int(self.forward_down), self.draw, int(self.empty_after_swap))


class TotemSample(WindowSample):
    module = WindowSample.heap + 0x4000
    menu = WindowSample.heap + 0x5000
    menu_slots = menu + 0x100
    item_stack = WindowSample.heap + 0x6000
    offhand = item_stack + 0x100
    player_bridge = WindowSample.heap + 0x6200
    player_table = WindowSample.vtable + 0x600
    menu_table = WindowSample.vtable + 0xa00
    menu_slots_table = WindowSample.vtable + 0xb00
    draw_table = WindowSample.vtable + 0xc00
    stack_table = WindowSample.vtable + 0xd00
    scan_close_identity = 0x473aecb8

    def __init__(self, image, version):
        super().__init__(image)
        assert self.get("i", 0x49e208) == (version,)
        identity, = self.get("I", 0x49e210)
        self.scan_close = identity == self.scan_close_identity
        self.put("Q", 0x465210, 0x49e208)
        self.put("Q", self.module + 0x98, self.draw_table)
        self.put("Q", self.player, self.player_bridge)
        self.put("Q", self.player_bridge, self.player_table)
        self.put("Q", self.menu, self.menu + 0x40)
        self.put("Q", self.menu + 0x40, self.menu_table)
        self.put("Q", self.menu + 0x28, self.menu_slots)
        self.put("Q", self.menu_slots, self.menu_slots + 0x40)
        self.put("Q", self.menu_slots + 0x40, self.menu_slots_table)
        self.put("i", self.menu_slots + 0x24, 46)
        stack_bridge = self.offhand + 0xc0
        self.put("2Q", self.offhand, stack_bridge, 1)
        self.put("Q", stack_bridge, self.stack_table)
        self.put("Q", self.stack_table + 0x60, 0xf1c70)
        for index, (slot, callback) in enumerate((
            (self.player_table + 0x68, self.missing_offhand),
            (self.draw_table + 0x10, self.random_unit),
            (self.menu_table + 0x38, self.swap_offhand),
            (self.menu_slots_table + 0x18, self.menu_slot),
            (self.vtable + 0x150, self.forward_binding),
            (0x48d9b8, self.key_down),
            (self.stack_table + 0x10, self.offhand_item),
        )):
            address = self.exit + 0x100 + index * 16
            self.put("Q", slot, address)
            self.stub(address, callback)
        self.stub(0x586b0, self.read_menu)
        self.stub(0x3ac80, self.inventory_slot)
        self.reset()

    def reset(self):
        # Module state initialized by 0x41a3e..0x41a64. Randomness comes from the frame.
        self.put("Qiii4B", self.module + 0xa80, 0, -1, -1, 0, 0, 0, 0, 0)

    def read_menu(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.menu if self.frame.inventory_open else 0, 0)

    def missing_offhand(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0)

    def write_slot(self, slot, matched):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.item_stack if slot == matched else 0, 0)

    def inventory_slot(self, *_):
        self.write_slot(self.reg(UC_X86_REG_R8), self.frame.inventory_totem)

    def menu_slot(self, *_):
        self.write_slot(self.reg(UC_X86_REG_R9), self.frame.menu_totem)

    def offhand_item(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.offhand + 0x80, 0)

    def swap_offhand(self, *_):
        slot = self.reg(UC_X86_REG_R8) & 0xffffffff
        slot = slot if slot < (1 << 31) else slot - (1 << 32)
        button = self.reg(UC_X86_REG_R9)
        kind, = self.get("i", self.reg(UC_X86_REG_RSP) + 0x28)
        self.swaps.append((slot, button, kind))
        if self.frame.empty_after_swap:
            self.put("i", self.offhand + 0xa4, 0)

    def random_unit(self, *_):
        self.draws += 1
        value, = struct.unpack("<Q", struct.pack("<d", self.frame.draw))
        self.set(UC_X86_REG_XMM0, value)

    def forward_binding(self, *_):
        slot = self.reg(UC_X86_REG_R8)
        if slot == 2:
            self.set(UC_X86_REG_RAX, 87)
        else:
            assert slot == 10 and self.codes
            self.scan_code()

    def key_down(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 87
        self.forward_checks += 1
        self.set(UC_X86_REG_RAX, 0x8000 if self.frame.forward_down else 0)

    def prepare(self, frame, *, clear_queues):
        self.frame = frame
        self.swaps = []
        self.draws = self.forward_checks = 0
        self.micros = frame.now * 1000
        self.stride = self.clock_reads = 0
        if clear_queues:
            window_begin, = self.get("Q", self.scheduler + 0x18)
            logical_begin, = self.get("Q", self.scheduler)
            self.put("Q", self.scheduler + 0x20, window_begin)
            self.put("Q", self.scheduler + 8, logical_begin)
        self.put("3Q", self.context + 0x200, self.window if frame.world else 0,
                 self.player if frame.player else 0, self.settings if frame.settings else 0)
        self.put("Q", self.context + 0x50, frame.now)
        self.put("B", self.context + 0x64, frame.interactable)
        self.put("B", self.context + 0x67, frame.inventory_open)
        self.put("2f", self.player + 0xf8, frame.maximum, frame.health)
        self.put("2B", self.player + 0x19d, frame.first_effect, frame.second_effect)
        self.put("Q", self.player + 0x38, self.offhand if frame.offhand else 0)
        self.put("Q", self.item_stack + 0x28, self.item_stack + 0x80)
        self.put("Q", self.offhand + 0x28, self.offhand + 0x80)
        self.put("i", self.item_stack + 0xa4, 1215)
        self.put("i", self.offhand + 0xa4, (0, 0, 1, 1215)[frame.offhand])
        self.put("B", self.offhand + 0x57, 0xff)
        self.put("i", self.settings + 0x2c, -1)
        self.put("B3xii", self.config + 0x42c, frame.restore, frame.delay, frame.health_threshold)

    def run(self, frame):
        self.prepare(frame, clear_queues=True)
        if frame.operation == "reset":
            self.reset()
        else:
            self.call(0x5ec00 if frame.operation == "deactivate" else 0x5de70, self.module, self.context)

        state = self.get("Qiii3B", self.module + 0xa80)
        windows = self.window_events()
        bindings = self.entries()
        values = [*state, self.draws, self.forward_checks, len(self.swaps)]
        for swap in self.swaps:
            values.extend(swap)
        values.append(len(windows))
        for window in windows:
            values.extend(window)
        values.append(len(bindings))
        for binding in bindings:
            values.extend(binding)
        return " ".join(map(str, values))


class TotemDepthSample(TotemSample):
    bus = TotemSample.heap + 0x7000
    host = bus + 0x200
    host_table = host + 0x100
    render_state = host + 0x200
    directory = host + 0x240
    clear_target = TotemSample.exit + 0x200
    tick_reader = TotemSample.exit + 0x210

    def __init__(self, image, version):
        super().__init__(image, version)
        self.modern = version == 54
        self.callbacks = []
        self.reads = 0
        self.put("Q", 0x49ead8, self.render_state)
        self.put("I", self.render_state + 0x20, 0x2c981288)
        self.put("Q", 0x49eb58, self.clear_target)
        self.put("B", 0x49eb60, 1)
        self.put("Q", 0x49ea48, self.bus)
        self.put("Q", 0x465680, self.bus + 0x1e0)
        self.put("Q", self.context, self.host)
        bridge = self.host + 0x80
        self.put("Q", self.host, bridge)
        self.put("Q", bridge, self.host_table)
        self.put("Q", self.host_table + 0x48, self.tick_reader)
        self.stub(self.tick_reader, self.read_tick)
        self.stub(0xe8d20, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.stub(0x30e70, lambda *_: None)
        self.stub(0x30f90, lambda *_: None)
        self.stub(0x30e900, lambda *_: self.set(UC_X86_REG_RAX, 0))
        self.stub(0x31530, self.copy_host_frame)

        # Keep directory order and normalized virtual slots from both images.
        image_base = self.get("Q", 0x468528)[0] - 0x5ea50
        neighbors = self.host + 0x300
        entries = ((6, 0x467d18, 0x54480, (2,)), (10, 0x468528, 0x5de70, (2,)),
                   (12, 0x468e40, 0x67590, (2, 14)), (15, 0x469e48, 0x7d960, (5, 2)))
        for index, (ordinal, table, callback, phases) in enumerate(entries):
            obj = self.module if ordinal == 10 else neighbors + index * 0x100
            translated = self.host + 0x800 + index * 0x40
            stages = self.host + 0x900 + index * 8
            self.put("Q", self.directory + index * 8, obj)
            self.put("Q", obj, translated)
            self.put("3Q", obj + 0x60, stages, stages + 4 * len(phases), stages + 8)
            self.put(f"{len(phases)}i", stages, *phases)
            self.put("B", obj + 0x84, int(ordinal != 10))
            for offset in (0x10, 0x20, 0x28, 0x30, 0x38):
                value, = self.get("Q", table + offset)
                self.put("Q", translated + offset, value - image_base)
            assert self.get("Q", translated + 0x38) == (callback,)
            if ordinal != 10:
                self.cpu.mem_write(callback, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, self.record_callback, user_data=ordinal,
                              begin=callback, end=callback)
        self.stub(0x3da90, lambda *_: self.put(
            "3Q", self.reg(UC_X86_REG_RCX), self.directory, self.directory + 32, self.directory + 32))
        self.call(0x5230)

    def record_callback(self, _cpu, _address, _size, ordinal):
        self.callbacks.append(ordinal)

    def read_tick(self, *_):
        self.reads += 1
        self.set(UC_X86_REG_RAX, self.tick & 0xffffffff)

    def copy_host_frame(self, *_):
        now, = self.get("Q", self.reg(UC_X86_REG_RDX))
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), bytes(self.cpu.mem_read(self.context, 0x78)))
        self.put("Q", self.reg(UC_X86_REG_RCX) + 0x50, now)

    def enable(self, enabled, frame):
        self.prepare(frame, clear_queues=False)
        self.put("B", self.config + 0x424, int(enabled))
        self.call(0x5ebd0, self.module)
        assert self.get("B", self.module + 0x84) == (enabled,)
        self.call(0x3e380, self.module, self.context, int(enabled))
        self.call(0x5230)

    def clear(self, tick, frame, *, mask=0x100, fresh=True, read=True, callbacks=(), clock_stride=0):
        if fresh:
            self.cpu.emu_start(0x2e8dc, 0x2e8e6, count=1)
        self.prepare(frame, clear_queues=False)
        self.now = frame.now
        self.stride = clock_stride
        self.tick = tick
        self.callbacks.clear()
        reads = self.reads
        self.call(0x2de20, self.clear_target, mask)
        assert self.reads - reads == read, (tick, self.reads - reads)
        assert tuple(self.callbacks) == callbacks, (tick, self.callbacks)
        if read:
            assert self.get("i", 0x49eae4) == (tick,)

    def check_lifecycle(self):
        menu = Frame(interactable=False, inventory_open=True, delay=0)
        closed = replace(menu, interactable=True, inventory_open=False)
        subscribed = (6, 10, 12, 15)
        self.enable(True, menu)
        tick, = self.get("i", 0x49eae4)
        self.clear(tick, menu)
        self.clear(tick + 1, menu, mask=0x4100, read=False)
        # A swap/main-frame boundary supplies no stage 2 callback on its own.
        self.clear(tick + 1, menu, fresh=False, callbacks=subscribed)
        assert self.swaps == ([(17, 40, 2)] if self.modern else [])
        retained = self.get("Qiii3B", self.module + 0xa80)
        self.clear(tick + 2, menu, fresh=False, read=False)

        for delta, ref in enumerate(("player", "world", "settings"), 2):
            self.clear(tick + delta, replace(menu, **{ref: False}))
            self.clear(tick + delta, menu)
            assert self.get("Qiii3B", self.module + 0xa80) == retained

        # A falling GUI count still broadcasts. No player-age value participates.
        self.clear(0, replace(menu, offhand=3), callbacks=subscribed)
        self.clear(1, closed, callbacks=subscribed, clock_stride=1000)
        if self.modern:
            assert self.entries() == [(1075, 10, 1, 0), (1126, 10, 0, 0)]
        self.enable(False, replace(menu, now=1200))
        if self.modern:
            assert self.entries()[2:] == [(1275, 10, 1, 1), (1325, 10, 0, 1), (1325, 2, 1, 0)]
            assert self.get("Qiii3B", self.module + 0xa80) == (0, 17, -1, 0, 0, 0, 0)
        self.clear(2, replace(menu, now=1250), callbacks=(6, 12, 15))
        self.enable(True, menu)
        self.clear(2, replace(menu, now=1300))
        self.clear(3, replace(menu, now=1350, health=12, offhand=3), callbacks=subscribed)
        assert self.swaps == ([(17, 40, 2)] if self.modern else [])

        if self.modern:
            self.codes[10] = 18
            self.cursor_x = self.cursor_y = 0
            checks = ((1074999, 31, "pending 1"), (1075000, 31, "direct 10 1 pending 1"),
                      (1126000, 47, "direct 10 0 pending 1"), (1275000, 47, "scan 1 18 1 pending 1"),
                      (1325000, 47, "direct 2 1 scan 1 18 0 pending 0"))
            for time, gates, expected in checks:
                actual = ScheduledBindingsSample.step(self, "dispatch", time, gates, 1, 1)
                assert actual == expected, (time, actual, expected)


def cases():
    base = Frame()
    reset = replace(base, operation="reset")
    menu = replace(base, interactable=False, inventory_open=True)
    yield base
    yield replace(base, now=1100)  # Wait for the module-opened inventory without another key pair.
    yield replace(menu, now=1200)
    yield replace(menu, now=1349)
    yield replace(menu, now=1350)  # Inclusive deadline, save the replaced offhand.
    yield replace(base, now=1500, health=11, offhand=3)
    yield replace(base, now=1600, health=12, offhand=3)
    yield replace(menu, now=1800, health=12, offhand=3)
    yield replace(menu, now=1950, health=12, offhand=3)  # Swap the prior offhand back.

    yield reset
    yield replace(base, offhand=3)
    yield replace(base, inventory_totem=-1)
    yield replace(menu, delay=0, offhand=1, health=10)  # Already open by the player. Leave it open.
    yield replace(menu, now=1050, delay=0, offhand=3)
    yield replace(base, now=1100, health=20, offhand=3)
    yield reset
    yield replace(menu, delay=0, offhand=0)
    yield replace(menu, now=1050, delay=0, offhand=2, player=False)

    yield reset
    yield base
    yield replace(menu, now=1200, offhand=3, forward_down=False)  # Owned inventory is closed on cancellation.
    yield reset
    yield base
    yield replace(menu, now=1200, operation="deactivate")
    yield reset
    yield base
    yield replace(base, now=1100, interactable=False)
    yield replace(base, now=1200)

    yield reset
    for tick in range(20):
        yield replace(base, now=1000 + tick * 50, first_effect=True, second_effect=True)
    yield replace(base, now=2000, world=False)
    yield replace(base, now=2050, first_effect=True, second_effect=True)
    yield reset
    yield replace(base, first_effect=True)
    yield reset
    yield replace(base, second_effect=True)

    for draw, delay in ((0.0, 100), (0.5, 150), (math.nextafter(1.0, 0.0), 200), (1.0, 200)):
        yield reset
        yield replace(menu, draw=draw)
        yield replace(menu, now=1000 + delay - 1, draw=draw)
        yield replace(menu, now=1000 + delay, draw=draw)
    yield reset
    yield replace(menu, delay=0, restore=False)
    yield replace(menu, now=1050, health=20, offhand=3, restore=False)
    yield reset
    yield replace(menu, delay=0, menu_totem=-1)
    yield reset
    yield replace(menu, delay=0, health=math.nan)
    yield replace(menu, delay=0, health=-1)
    yield replace(menu, delay=0, health=12, maximum=math.nan, offhand=3)
    yield reset
    yield replace(menu, delay=0, empty_after_swap=True)
    yield replace(menu, delay=0, health=12, offhand=3)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    commands = tuple(cases())
    for path, version in zip(args.images, (15, 54)):
        image = path.read_bytes()
        sample = TotemSample(image, version)
        source = "".join(" ".join(map(str, frame.command(version, sample.scan_close))) + "\n" for frame in commands)
        native = subprocess.run([str(args.native.resolve())], input=source, capture_output=True, text=True, check=True)
        expected = native.stdout.splitlines()
        assert len(expected) == len(commands), native.stdout + native.stderr
        for index, (frame, line) in enumerate(zip(commands, expected)):
            observed = sample.run(frame)
            assert observed == line, (path.parent.name, index, frame, observed, line)
        print(f"{path.parent.name}: {len(commands)} offhand totem checkpoints")
        TotemDepthSample(image, version).check_lifecycle()
        print(f"{path.parent.name}: offhand totem stage 2 dispatch and timed queue")


if __name__ == "__main__":
    main()
