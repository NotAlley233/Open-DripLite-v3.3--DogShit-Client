"""Replay the original texture, depth-clear, and label batch lifecycle."""

import argparse
import sys
from pathlib import Path

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_R8,
    UC_X86_REG_R9, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.item_esp_overlay_sample import Image, OverlaySample, RECORD, record


# Module configuration, refresh callback, vtable, and saved matrix offsets.
MATRIX_SUBSCRIBERS = (
    ("Bed Plates", 0x560, 0x66400, 0x468988, 0x148, 0x1c8),
    ("Fireballs", 0x4e0, 0x838f0, 0x46a5c0, 0xa8, 0x128),
)


class LifecycleSample(OverlaySample):
    frame = OverlaySample.memory + 0x8000
    client = OverlaySample.memory + 0x8100
    bridge = OverlaySample.memory + 0x8200
    jni = OverlaySample.memory + 0x8500
    jni_table = OverlaySample.memory + 0x8600
    player = OverlaySample.memory + 0x8a00
    settings = OverlaySample.memory + 0x8c00
    subscriptions = OverlaySample.memory + 0x9000
    config = OverlaySample.memory + 0x9400
    callback_record = OverlaySample.memory + 0x9b00
    shaders = OverlaySample.memory + 0x9c00
    matrix_subscriber = OverlaySample.memory + 0xa000
    matrix_queue = OverlaySample.memory + 0xa300
    model_view = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.25, -0.125, 0, 1)
    projection = (0.75, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)

    def __init__(self, image):
        super().__init__(image)
        self.labels = []
        self.drawn = []
        self.fields = {0x30: 2, 0x38: 3, 0x228: 4}
        self.read_fields = []
        self.gui_tick = 19
        self.other_stage14 = False
        self.clear_target = self.stop + 0x40

        self.put("Q", self.frame, self.client)
        self.put("2Q", self.client, self.bridge, 1)
        self.put("2Q", self.bridge, self.base + 0x471d50, self.bridge)
        self.put("Q", self.bridge + 0x18, self.jni)
        self.put("Q", self.jni, self.jni_table)
        for index, (slot, callback) in enumerate(((0x2f8, self.get_object), (0x320, self.get_tick),
                                                 (0xb8, lambda: None))):
            pointer = self.stop + 0x100 + index * 0x10
            self.put("Q", self.jni_table + slot, pointer)
            self.stub(pointer, callback)
        for slot in (*self.fields, 0x230):
            self.put("Q", self.bridge + slot, slot)

        self.put("Q", self.frame + 0x10, self.player + 0x100)
        self.put("Q", self.frame + 0x20, self.player)
        self.put("Q", self.frame + 0x30, self.player)
        self.put("Q", self.frame + 0x40, self.settings)
        self.put("f", self.player + 0x108, 1.62)
        self.put("i", self.settings + 0x2ac, 0)
        self.put("I", self.callback_record + 0x20, 0x2c981288)
        self.put("Q", self.base + 0x49ead8, self.callback_record)
        self.put("Q", self.base + 0x49eb58, self.clear_target)
        self.put("B", self.base + 0x49eb60, 1)
        self.put("Q", self.base + 0x48d5a8, self.clear_target)
        self.stub(self.clear_target, lambda: None)

        self.put("Q", self.base + 0x49ea48, self.subscriptions)
        self.put("Q", self.module, self.base + 0x46bae8)
        self.put("Q", self.subscriptions + 0x1e0, self.module)
        self.put("2Q", self.subscriptions + 0x198, self.subscriptions + 0x1e0, self.subscriptions + 0x1e8)
        self.put("Q", self.get("Q", self.base + 0x465688)[0], self.config)
        self.put("Q", self.get("Q", self.base + 0x465208)[0], self.type1)
        self.put("Q", self.get("Q", self.base + 0x4651f0)[0], self.type0)
        self.put("3Q", self.type0 + 0x12920, self.batch, self.batch, self.batch + self.batch_capacity)
        self.put("Q", self.type0 + 0x128a0, 1)
        self.put("I", self.type0 + 0x12938, 1)
        self.put("2Q", self.module + 0xa8, self.records, self.records + 0x90)
        self.put(RECORD, self.records, *record(amount=7))
        self.put("B", self.base + 0x49ea60, 0)

        self.stub(self.base + 0xe8d20, lambda: self.result(UC_X86_REG_RAX, self.frame))
        self.stub(self.base + 0x4228c0, lambda: self.result(UC_X86_REG_RAX, 0))
        self.stub(self.base + 0x30e910, lambda: self.result(UC_X86_REG_RAX, self.shaders))
        self.stub(self.base + 0xd3440, lambda: self.result(UC_X86_REG_RAX, self.shaders))
        self.stub(self.base + 0xd7d40, self.upload)
        for rva in (0x263710, 0x30e70, 0x30db30, 0x30d940, 0x30d970, 0x30dd30, 0x18ec0,
                    0xd7d00, 0xdb3e0, 0xdf5a0, 0xe1400, 0xe1580, 0xe15a0, 0xe1560):
            self.stub(self.base + rva, lambda: None)
        self.cpu.hook_add(UC_HOOK_CODE, self.camera_setup, begin=self.base + 0x62e4, end=self.base + 0x62e4)
        self.cpu.hook_add(UC_HOOK_CODE, self.draw_batch, begin=self.base + 0x1d2d0, end=self.base + 0x1d2d0)
        self.enabled(True)

    def get_object(self):
        client, field = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8)
        assert client == 1
        self.read_fields.append(field)
        self.result(UC_X86_REG_RAX, self.fields[field])

    def get_tick(self):
        gui, field = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8)
        assert (gui, field) == (4, 0x230)
        self.result(UC_X86_REG_RAX, self.gui_tick)

    def camera_setup(self, *_):
        # Keep the real wrapper's entry checks and substitute an already prepared camera.
        stack, = self.registers(UC_X86_REG_RSP)
        self.put("B", stack + 0x40, 0)
        self.put("B", stack + 0x36c, 1)
        self.put("B", stack + 0x4a1, 0)
        self.put("Q", stack + 0x498, self.type0)
        self.put("3d", stack + 0x228, *self.get("3d", self.origins))
        self.put("3d", stack + 0x210, *self.get("3d", self.origins + 24))
        render = stack + 0x240
        if self.other_stage14:
            for index, matrix in enumerate((self.model_view, self.projection)):
                queue = render + index * 0x30
                page_map = self.matrix_queue + index * 8
                page = self.matrix_queue + 0x10 + index * 0x80
                self.put("Q", page_map, page)
                self.put("16d", page, *matrix)
                self.put("Q", queue + 8, page_map)
                self.put("2Q", queue + 0x20, 0, 1)
        self.result(UC_X86_REG_RBX, render)
        self.result(UC_X86_REG_RIP, self.base + 0x7a2d)

    def upload(self):
        size, stack = self.registers(UC_X86_REG_R9, UC_X86_REG_RSP)
        source, = self.get("Q", stack + 0x28)
        self.uploaded = tuple(self.get("I", slot + 0x44)[0] for slot in range(source, source + size, 0x70))

    def draw_batch(self, *_):
        font, batch = self.registers(UC_X86_REG_RCX, UC_X86_REG_R8)
        assert font == self.type0
        assert self.get("Q", batch + 0x20) == (len(self.uploaded),)
        self.drawn.extend(self.uploaded)
        self.result(UC_X86_REG_RIP, self.base + 0x1d90a)

    def enabled(self, enabled):
        self.put("B", self.config + 0x460, enabled)
        self.call(0x9ce70, self.module)
        self.call(0x3e380, self.module, self.frame, enabled)
        self.call(0x49070, self.module)
        subscribed, = self.registers(UC_X86_REG_RAX)
        assert subscribed & 0xff == enabled
        # Leave item boxes out of the phase-14 bucket to isolate the font wrapper.
        self.put("B", self.subscriptions + 0x1d6, enabled or self.other_stage14)
        self.put("B", self.subscriptions + 0x1d9, enabled)

    def enable_matrix_subscriber(self, config_offset, refresh, vtable):
        self.put("B", self.config + config_offset, 1)
        self.put("Q", self.matrix_subscriber, self.base + vtable)
        self.call(refresh, self.matrix_subscriber)
        self.call(0x49070, self.matrix_subscriber)
        subscribed, = self.registers(UC_X86_REG_RAX)
        assert subscribed & 0xff == 1
        bucket = self.subscriptions + 0x1f0
        self.put("Q", bucket, self.matrix_subscriber)
        self.put("2Q", self.subscriptions + 0x150, bucket, bucket + 8)
        self.other_stage14 = True

    def bind(self, target=0xde1):
        self.read_fields.clear()
        self.call(0x2e100, 0, target)
        tick, = self.get("i", self.base + 0x49eaec)
        armed, = self.get("B", self.base + 0x49ea50)
        return tick, armed, tuple(self.read_fields)

    def draw(self):
        self.drawn.clear()
        self.labels.clear()
        tick = self.gui_tick if self.fields[0x228] else 0
        self.put("i", self.base + 0x49eae4, tick)
        self.call(0x2de20, self.clear_target, 0x100)
        return "".join(map(chr, self.drawn))

    def swap(self):
        self.put("B", self.base + 0x49eae8, 0)
        self.put("i", self.base + 0x49eae0, 0)
        self.put("i", self.callback_record, 3)
        self.call(0x58f0, self.render, self.callback_record)


class DepthClearSample(LifecycleSample):
    matrix_subscriber = LifecycleSample.memory + 0xb000

    def stub(self, address, callback):
        if address - self.base not in (0xdf5a0, 0xe15a0):
            if address == getattr(self, "clear_target", None):
                callback = self.clear_depth
            super().stub(address, callback)

    def __init__(self, image):
        super().__init__(image)
        self.uploaded = ()
        bridge, renderer, vtable = (self.memory + offset for offset in (0xa500, 0xa520, 0xa540))
        self.put("Q", self.frame + 0x50, bridge)
        self.put("Q", bridge, renderer)
        self.put("Q", renderer, vtable)
        for index, slot in enumerate((0x18, 0x28, 0x38, 0x48, 0x58, 0x68, 0x88, 0x98)):
            address = self.stop + 0x200 + 16 * index
            self.put("Q", vtable + slot, address)
            self.stub(address, self.restore_depth if slot == 0x38 else lambda: None)
        for rva in (0xd7e00, 0xd7ea0, 0xd7eb0, 0xd7ed0, 0xd8080, 0xd82d0, 0xd82e0):
            self.stub(self.base + rva, lambda: None)
        self.put("Q", self.base + 0x48d5f8, self.stop + 0x300)
        self.stub(self.stop + 0x300, self.write_depth)

    def camera_setup(self, *args):
        stack, = self.registers(UC_X86_REG_RSP)
        super().camera_setup(*args)
        self.put("B", stack + 0x36c, self.capable)
        self.put("B", stack + 0x3e0, self.depth_write)

    def draw_batch(self, *args):
        if self.uploaded:
            renderer, = self.registers(UC_X86_REG_RDX)
            self.depth_events.append(("glyph", self.get("B", renderer + 0x1a0)[0]))
        super().draw_batch(*args)

    def write_depth(self):
        mask, = self.registers(UC_X86_REG_RCX)
        self.depth_write = mask & 0xff
        self.depth_events.append(("write", self.depth_write))

    def restore_depth(self):
        mask, stack = self.registers(UC_X86_REG_R9, UC_X86_REG_RSP)
        assert self.get("Q", stack) == (self.base + 0xdf9c3,)
        self.depth_write = mask & 0xff
        self.depth_events.append(("bridge", self.depth_write))

    def clear_depth(self):
        mask, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RSP)
        assert self.get("Q", stack) == (self.base + 0x2e0e2,)
        self.depth_events.append(("clear", mask, self.depth_write))

    def check_depth(self, *, publish=False, capable=True, initial=0):
        self.swap()
        if publish:
            self.gui_tick += 1
            assert self.bind()[1] == 1
        self.capable = capable
        self.depth_write = initial
        self.depth_events = []
        return self.draw(), self.depth_events

    def verify(self, config_offset, refresh, vtable):
        self.enabled(False)
        for initial in (0, 1):
            assert self.check_depth(initial=initial) == ("", [])
        self.enable_matrix_subscriber(config_offset, refresh, vtable)
        self.enabled(False)
        for initial in (0, 1):
            tail = ([("write", 1)] if initial == 0 else []) + [("bridge", 1), ("clear", 0x100, 1)]
            for capable in (False, True):
                assert self.check_depth(initial=initial, capable=capable) == ("", tail)
            for field in (0x10, 0x20, 0x30, 0x40):
                saved, = self.get("Q", self.frame + field)
                self.put("Q", self.frame + field, 0)
                expected = [("clear", 0x100, initial)] if field == 0x30 else []
                assert self.check_depth(initial=initial) == ("", expected), (field, initial, self.depth_events)
                self.put("Q", self.frame + field, saved)
        self.enabled(True)
        for initial in (0, 1):
            tail = ([("write", 1)] if initial == 0 else []) + [("bridge", 1), ("clear", 0x100, 1)]
            assert self.check_depth(publish=True, initial=initial) == ("7", [("glyph", initial), *tail])

    def check_empty_trajectories(self):
        sites = []
        for rva in (0xc8b40, 0xdd166, 0xdd39c, 0xde070, 0xdba60):
            address = self.base + rva
            self.cpu.hook_add(UC_HOOK_CODE, lambda _cpu, site, *_: sites.append(site - self.base),
                              begin=address, end=address)
        self.enabled(False)
        self.enable_matrix_subscriber(0x56c, 0xcbd20, 0x46e6a8)
        self.enabled(False)
        for initial in (0, 1):
            sites.clear()
            tail = ([("write", 1)] if initial == 0 else []) + [("bridge", 1), ("clear", 0x100, 1)]
            assert self.check_depth(initial=initial) == ("", tail)
            assert sites == [0xc8b40], (initial, sites)


def check(sample, config_offset, refresh, vtable, model_offset, projection_offset):
    sample.swap()
    sample.put("i", sample.base + 0x49eaec, 0)
    assert sample.bind(0x8513) == (0, 0, ())
    assert sample.bind() == (19, 1, (0x30, 0x38, 0x228))
    assert sample.draw() == "7"
    sample.swap()
    assert sample.bind() == (19, 0, (0x30, 0x38, 0x228))
    assert sample.draw() == "7" and not sample.labels

    for cached_ref in (0x20, 0x30, 0x40):
        sample.swap()
        saved, = sample.get("Q", sample.frame + cached_ref)
        sample.put("Q", sample.frame + cached_ref, 0)
        assert sample.draw() == "" and sample.uploaded == (ord("7"),)
        sample.swap()
        sample.put("Q", sample.frame + cached_ref, saved)
        assert sample.draw() == "7" and not sample.labels

    for field, reads in ((0x30, (0x30,)), (0x38, (0x30, 0x38))):
        sample.swap()
        saved = sample.fields[field]
        sample.fields[field] = 0
        assert sample.bind() == (0, 0, reads)
        sample.fields[field] = saved
        assert sample.bind() == (0, 0, ())
        assert sample.draw() == "7" and not sample.labels
        sample.swap()
        assert sample.bind() == (19, 1, (0x30, 0x38, 0x228))
        assert sample.draw() == "7" and sample.labels

    sample.swap()
    sample.fields[0x228] = 0
    assert sample.bind() == (0, 1, (0x30, 0x38, 0x228))
    assert sample.draw() == "7" and sample.labels
    sample.fields[0x228] = 4
    sample.swap()

    sample.enabled(False)
    assert sample.bind() == (19, 1, (0x30, 0x38, 0x228))
    assert sample.draw() == "" and sample.uploaded == (ord("7"),)
    sample.swap()
    sample.enabled(True)
    assert sample.bind() == (19, 0, (0x30, 0x38, 0x228))
    assert sample.draw() == "7" and not sample.labels

    sample.swap()
    sample.put("Q", sample.module + 0xb0, sample.records)
    assert sample.draw() == "7" and not sample.labels
    sample.swap()
    sample.gui_tick += 1
    assert sample.bind() == (20, 1, (0x30, 0x38, 0x228))
    assert sample.draw() == "" and sample.uploaded == ()
    sample.swap()
    sample.put("Q", sample.module + 0xb0, sample.records + 0x90)
    sample.gui_tick += 1
    assert sample.bind() == (21, 1, (0x30, 0x38, 0x228))
    assert sample.draw() == "7"

    sample.swap()
    sample.enable_matrix_subscriber(config_offset, refresh, vtable)
    sample.enabled(False)
    assert sample.draw() == "7" and not sample.labels
    assert sample.get("16d", sample.matrix_subscriber + model_offset) == sample.model_view
    assert sample.get("16d", sample.matrix_subscriber + projection_offset) == sample.projection
    sample.swap()
    sample.gui_tick += 1
    assert sample.bind() == (22, 1, (0x30, 0x38, 0x228))
    assert sample.draw() == "" and sample.uploaded == ()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    for path in parser.parse_args().images:
        image = Image(path)
        for name, *subscriber in MATRIX_SUBSCRIBERS:
            check(LifecycleSample(image), *subscriber)
            DepthClearSample(image).verify(*subscriber[:3])
            print(f"{path.parent}: dropped item lifecycle and glyph reuse with {name} alone checked")
            print(f"{path.parent}: 16 phase-14/17 depth clear states with {name} checked")
        DepthClearSample(image).check_empty_trajectories()
        print(f"{path.parent}: 2 phase-14 depth clear states with enabled but empty trajectories checked")
