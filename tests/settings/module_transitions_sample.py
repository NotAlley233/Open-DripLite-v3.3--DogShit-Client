"""Replay settings changes through the original Chat, HUD and Notifications modules."""

import argparse
from pathlib import Path
import sys

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
)

ROOT = Path(__file__).resolve().parents[2]
if not __package__:
    sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tools"))

from image_index import Image
from module_index import collect, load_base
from tests.visual.notifications_queue_differential import ProducerSample


class SettingsSample(ProducerSample):
    def __init__(self, image):
        super().__init__(image.data)
        base = load_base(image)
        config_alias, config_slot = 0x465688, 0x4A4E98
        assert image.unpack("Q", config_alias) == (base + config_slot,)
        config_pointer, = image.unpack("Q", config_slot)
        assert config_pointer and not base <= config_pointer < base + len(image.data)
        assert image.unpack("Q", 0x466220) == (base + 0x4A4EA8,)
        self.put("Q", 0x466220, 0x4A4EA8)

        self.chat = self.objects
        self.subscriptions = self.take(0x1E0)
        self.rows = self.take(0x58)
        self.stage = self.context + 0x180
        self.put("Q", 0x49EA48, self.subscriptions)
        self.put("3Q", self.hud + 0x130, self.rows, self.rows, self.rows + 0x58)
        self.put("d", self.window + 0xF8, 240.0)
        self.put("B", self.config + 0x630, 1)
        self.put("f", self.config + 0x644, 0.5)

        ordinals = {4: self.chat, 25: self.hud, 30: self.queue}
        directory = []
        for module in collect(image):
            if module.ordinal not in ordinals:
                continue
            obj = ordinals[module.ordinal]
            directory.append(obj)
            self.put("Q", obj, module.table)
            self.put("16Q", module.table, *module.slots)
            self.put("B", obj + 0x85, module.hud_listed)
            phases = tuple(phase for _, registration in module.phases for phase in registration)
            stages = self.take(len(phases) * 4)
            self.put(f"{len(phases)}i", stages, *phases)
            self.put("3Q", obj + 0x60, stages, stages + len(phases) * 4, stages + len(phases) * 4)
        assert directory == [self.chat, self.hud, self.queue]
        self.put("3Q", self.list, *directory)
        self.put("3Q", 0x49EC98, self.list, self.list + 24, self.list + 24)
        for index, (obj, label) in enumerate(((self.chat, b"Chat"), (self.hud, b"HUD"))):
            name = self.strings + index * 0x80
            wrapper = self.strings + 0x200 + index * 0x10
            self.cpu.mem_write(name, label + b"\0")
            self.put("Q", wrapper + 8, name)
            self.put("Q", obj + 8, wrapper)

        self.put("B", self.queue + 0x84, 1)
        self.rebuilds = 0
        self.callbacks = []
        self.list_callbacks = []
        for address, name in ((0x99530, "Chat cleanup"), (0x490A0, "HUD cleanup"),
                              (0xA7BB0, "Notifications")):
            self.cpu.hook_add(UC_HOOK_CODE, self.on_callback, name, begin=address, end=address)
        for address in (0x8C150, 0x8A590, 0x8A722, 0x8AC20):
            self.cpu.hook_add(UC_HOOK_CODE, self.on_list_callback, begin=address, end=address)
        self.cpu.hook_add(UC_HOOK_CODE, self.on_rebuild, begin=0x5230, end=0x5230)
        # Keep the notification layout separate from the list check.
        self.cpu.mem_write(0x8AC20, b"\xc3")
        self.stub(0x4643C0, self.copy)
        self.invoke(0x5230)

    def copy(self, *_):
        source, size = self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8)
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), bytes(self.cpu.mem_read(source, size)))

    def on_callback(self, _cpu, _address, _size, name):
        self.callbacks.append(name)

    def on_list_callback(self, _cpu, address, *_):
        self.list_callbacks.append(address)

    def on_rebuild(self, *_):
        self.rebuilds += 1

    def run_span(self, start, end):
        self.cpu.emu_start(start, end, count=50000)
        assert self.reg(UC_X86_REG_RIP) == end

    def invoke(self, address, rcx=0, rdx=0):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, rcx)
        self.set(UC_X86_REG_RDX, rdx)
        self.run_span(address, self.exit)

    def maintain(self, now):
        stack = self.stack - 0x208
        self.cpu.mem_write(stack + 0x50, bytes(self.cpu.mem_read(self.context, 0x78)))
        self.put("Q", stack + 0xA0, now)
        self.set(UC_X86_REG_RSP, stack)
        self.run_span(0x2E966, 0x2EA0F)

    def dispatch(self, phase, now):
        self.now = now
        self.put("I", self.stage, phase)
        self.put("Q", self.context + 0x50, now)
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.set(UC_X86_REG_RCX, phase)
        self.set(UC_X86_REG_RDI, self.stage)
        self.set(UC_X86_REG_RSI, self.context)
        self.run_span(0x5AF3, 0x5B43)

    def buckets(self):
        stages = {}
        for index in range(19):
            begin, end = self.get("2Q", self.subscriptions + index * 24)
            present, = self.get("B", self.subscriptions + 0x1C8 + index)
            assert bool(present) == (begin != end)
            if present:
                stages[index] = self.get(f"{(end - begin) // 8}Q", begin)
        return stages

    def assert_list(self, now, *, active, notices=False):
        self.list_callbacks.clear()
        self.put("f", self.hud + 0xF8, 1.0)
        self.dispatch(4, now)
        expected = [0x8C150, 0x8A590] if active else []
        if notices:
            expected.append(0x8AC20)
        assert self.list_callbacks == expected
        assert self.get("2Q", self.hud + 0x130) == (self.rows, self.rows)
        assert self.get("f", self.hud + 0xF8) == (0.0 if active else 1.0,)


def replay(sample):
    chat, hud, notices = sample.chat, sample.hud, sample.queue
    assert sample.buckets() == {} and sample.rebuilds == 1

    sample.put("B", sample.config + 0x654, 1)
    sample.maintain(1000)
    assert sample.get("Q", chat + 0x78) == (1000,)
    assert sample.buckets() == {2: (chat,), 16: (chat,)} and sample.rebuilds == 2
    assert sample.pending_names() == ((b"Chat",), ())
    sample.dispatch(6, 1000)
    assert sample.notices() == [] and sample.callbacks == []
    sample.assert_list(1000, active=False)

    sample.put("I", sample.config + 0x658, 0x72)
    sample.put("I", sample.config + 0x62C, 0x73)
    sample.maintain(1050)
    assert sample.get("I", chat + 0x80) == (0x72,) and sample.get("I", hud + 0x80) == (0x73,)
    assert sample.get("Q", chat + 0x78) == (1000,) and sample.get("Q", hud + 0x78) == (0,)
    assert sample.rebuilds == 2 and sample.pending_names() == ((b"Chat",), ())
    sample.assert_list(1050, active=False)

    sample.put("B", sample.config + 0x628, 1)
    sample.maintain(1100)
    assert sample.buckets() == {2: (chat,), 3: (hud,), 4: (hud,), 6: (notices,), 16: (chat, hud)}
    assert sample.rebuilds == 3 and sample.pending_names() == ((b"Chat", b"HUD"), ())
    sample.dispatch(6, 1100)
    assert sample.callbacks == ["Notifications"] and sample.pending_names() == ((), ())
    kind = 0x78C8BFDE
    assert sample.notices() == [(kind, 0x20, None, b"2 mods have been enabled")]
    sample.assert_list(1100, active=True)

    sample.maintain(1150)
    assert sample.rebuilds == 3 and sample.pending_names() == ((), ())
    assert sample.get("Q", hud + 0x78) == (1100,)
    sample.assert_list(1150, active=True)

    sample.put("I", sample.config + 0x658, 0x74)
    sample.maintain(1160)
    assert sample.rebuilds == 3 and sample.pending_names() == ((), ())
    assert sample.get("I", chat + 0x80) == (0x74,)
    assert sample.get("Q", chat + 0x78) == (1000,)
    sample.assert_list(1160, active=True)

    for address in (chat + 0x110, chat + 0x1B8, 0x4A4EA8):
        sample.put("B", address, 1)
    sample.put("B", sample.config + 0x654, 0)
    sample.put("B", sample.config + 0x628, 0)
    sample.maintain(1400)
    assert sample.buckets() == {} and sample.rebuilds == 4
    assert sample.callbacks == ["Notifications", "Chat cleanup", "HUD cleanup"]
    assert all(sample.get("B", address) == (0,) for address in (chat + 0x110, chat + 0x1B8, 0x4A4EA8))
    assert sample.pending_names() == ((), (b"Chat", b"HUD"))
    sample.dispatch(6, 1400)
    assert sample.pending_names() == ((), (b"Chat", b"HUD"))
    assert sample.get("B", notices + 0x84) == (1,)
    sample.assert_list(1400, active=False)

    sample.put("B", sample.config + 0x628, 1)
    sample.maintain(1440)
    assert sample.buckets() == {3: (hud,), 4: (hud,), 6: (notices,), 16: (hud,)} and sample.rebuilds == 5
    assert sample.get("Q", hud + 0x78) == (1230,)  # Reversing the 40 ms exit preserves continuity.
    assert sample.pending_names() == ((b"HUD",), (b"Chat", b"HUD"))
    sample.dispatch(6, 1440)
    assert sample.pending_names() == ((), ())
    assert sample.notices() == [(kind, 0x20, None, b"2 mods have been enabled"),
                                (kind, 0x20, b"HUD", b"Module has been enabled"),
                                (kind, 0x20, None, b"2 mods have been disabled")]
    sample.assert_list(1440, active=True)

    sample.put("B", sample.config + 0x631, 1)
    sample.maintain(1490)
    assert sample.rebuilds == 5 and sample.pending_names() == ((), ())
    sample.assert_list(1490, active=True, notices=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    for path in parser.parse_args().images:
        replay(SettingsSample(Image(path)))
        print(f"{path}: 8 settings frames, 5 subscription rebuilds, "
              "8 stage-4 list checks and 4 stage-6 dispatches passed")


if __name__ == "__main__":
    main()
