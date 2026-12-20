"""Replay shared phase-17 font admission and publication in both images."""

import argparse
import sys
from pathlib import Path
from unittest.mock import patch

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RIP,
    UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual import item_esp_shaders_sample
from tests.visual.hud_font_metrics_differential import FormattedSample, bits
from tests.visual.item_esp_lifecycle_sample import Image, LifecycleSample, RECORD, record


# Constructor call, program store and draw load displacements, program-set offset.
FONT_PROGRAMS = (
    (0x37ab57, 0x37ab79, 0x1d587, 0x1c8),  # Plain
    (0x37ff40, 0x37ff63, 0x1d662, 0x1d8),  # Wave tint
    (0x38575a, 0x38577c, 0x1d73c, 0x1e8),  # Shadow
    (0x38b7a9, 0x38b7d3, 0x1d819, 0x1f8),  # Shadow and wave tint
    (0x39b369, 0x39b38c, 0x1d43d, 0x218),  # Equipment icons
)


class PlayerTagLifecycle(LifecycleSample):
    players = LifecycleSample.memory + 0xa000
    tags = LifecycleSample.memory + 0xa400
    player_records = LifecycleSample.memory + 0xa800
    player_words = LifecycleSample.memory + 0xaa00
    items = LifecycleSample.memory + 0xac00
    templates = LifecycleSample.memory + 0xae00
    characters = LifecycleSample.memory + 0xaf00
    icons = LifecycleSample.memory + 0x54000

    def __init__(self, image):
        super().__init__(image)
        self.compute = True
        self.events = []
        self.published = [(), ()]
        self.partial = 0.25
        partial_reader, = image.unpack("Q", 0x471d50 + 0x158)
        self.stub(partial_reader, lambda: self.result(UC_X86_REG_XMM0, bits(self.partial)))
        self.put("B", self.text, 2)
        self.call(0x45d0, self.type1, self.text, budget=1000000)
        self.cpu.mem_write(self.text, b"%d\0")
        self.put("B", self.type1 + 0x12898, 1)
        self.put("B", self.type1 + 0x128a8, 1)
        self.put("Q", self.type1 + 0x128a0, 2)
        self.put("I", self.type1 + 0x12938, 2)
        self.put("3Q", self.type1 + 0x12920, self.icons, self.icons, self.icons + 0x1000)
        self.put("Q", self.base + 0x49ec60, self.type0)
        self.put("Q", self.base + 0x49ec70, self.type1)
        self.put("Q", self.base + 0x49ed90, self.tags)
        self.put("Q", self.tags, self.base + 0x46c3c8)
        self.put("I", self.tags + 0x1b8, 13)
        self.put("Q", self.players, self.base + 0x46cb60)
        self.put("2Q", self.players + 0x258, self.player_records, self.player_records + 0x200)
        self.put("2Q", self.players + 0x270, self.player_records, self.player_records + 0x200)
        self.put("Q", self.tags + 0x178, self.templates)
        self.put("Q", self.templates + 8, self.templates + 0x10)
        self.cpu.mem_write(self.templates + 0x10, b"%d\0")
        self.put("2B", self.config + 0x25e, 1, 1)
        self.set_tag_enabled(True)
        self.set_subscriptions()
        self.set_players("AB", (0x05, 0x22))

        self.stub(self.base + 0xac070, lambda: self.events.append(("phase14",)))
        for site in (0x9a110, 0xac040):
            name = "drops" if site == 0x9a110 else "players"
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, c=name: self.events.append((c,)),
                              begin=self.base + site, end=self.base + site)
        for site in (0x7dfe, 0x7e42):
            self.cpu.hook_add(UC_HOOK_CODE, self.compute_batch, begin=self.base + site, end=self.base + site)

    def set_players(self, names, icons):
        for index, (name, icon) in enumerate(zip(names, icons, strict=True)):
            row = self.player_records + index * 0x100
            words = self.player_words + index * 0x60
            item = self.items + index * 0x30
            text = self.characters + index * 0x20
            self.put("Q", row, words)
            self.put("Q", row + 0x50, item)
            self.put("8d", row + 0x70, 2.0 + index, 3.0, 4.0, 1.0 + index, 2.0, 3.0, 400.0, 25.0)
            self.put("f", row + 0xe8, 1.8125)
            self.put("Q", words + 0x18, text)
            self.put("B3xf", words + 0x38, 1, 6.0)
            self.put("B3xI9i", item, icon, 0xffffffff, *([0] * 7), index + 1, 1)
            self.cpu.mem_write(text, name.encode("ascii") + b"\0")

    def set_tag_enabled(self, enabled):
        self.put("B", self.config + 0x23c, enabled)
        self.call(0xa71a0, self.tags)
        self.call(0x3e380, self.tags, self.frame, enabled)

    def set_subscriptions(self, phase14=True, phase17=True):
        self.put("2Q", self.subscriptions + 0x150, self.subscriptions + 0x200, self.subscriptions + 0x208)
        self.put("Q", self.subscriptions + 0x200, self.players)
        self.put("2Q", self.subscriptions + 0x1e0, self.module, self.players)
        self.put("2Q", self.subscriptions + 0x198, self.subscriptions + 0x1e0, self.subscriptions + 0x1f0)
        self.put("B", self.subscriptions + 0x1d6, phase14)
        self.put("B", self.subscriptions + 0x1d9, phase17)

    def camera_setup(self, *_):
        super().camera_setup()
        stack, = self.registers(UC_X86_REG_RSP)
        self.put("B", stack + 0x36c, self.compute)

    def format_amount(self):
        dest, capacity, template, args = self.registers(
            UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        if capacity == 4:
            return super().format_amount()
        assert capacity == 6 and template == self.templates + 0x10
        amount, = self.get("i", args)
        assert amount in (1, 2)
        self.cpu.mem_write(dest, b"xy"[amount - 1:amount] + b"\0")
        self.result(UC_X86_REG_RAX, 1)

    def record_draw(self, *_):
        font, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RSP)
        assert font == self.type0
        text, size = self.get("Qf", stack + 0x28)
        self.events.append(("queue", self.c_string(text).decode("ascii"), size))

    def upload(self):
        buffer, size, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_R9, UC_X86_REG_RSP)
        source, = self.get("Q", stack + 0x28)
        assert buffer in (1, 2) and size % 0x70 == 0
        glyphs = tuple(self.get("II", slot + 0x44) for slot in range(source, source + size, 0x70))
        self.published[buffer - 1] = glyphs
        self.events.append(("upload", buffer, glyphs))

    def compute_batch(self, *_):
        font, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RSP)
        assert font in (self.type0, self.type1)
        self.events.append(("compute", 1 if font == self.type0 else 2, self.get("f", stack + 0x30)[0]))

    def draw_batch(self, *_):
        font, batch = self.registers(UC_X86_REG_RCX, UC_X86_REG_R8)
        assert font in (self.type0, self.type1)
        buffer = 1 if font == self.type0 else 2
        glyphs = self.published[buffer - 1]
        assert self.get("Q", batch + 0x20) == (len(glyphs),)
        self.events.append(("draw", buffer, glyphs))
        self.result(UC_X86_REG_RIP, self.base + 0x1d90a)

    def next_frame(self, *, bind=None, partial=0.25, advance=False):
        self.swap()
        self.events.clear()
        self.gui_tick += advance
        self.partial = partial
        if bind is not None:
            assert self.bind()[1] == bind
        self.draw()
        return tuple(self.events)


def check(sample):
    assert sample.next_frame() == (("phase14",), ("compute", 2, 0.25), ("compute", 1, 0.25))
    current = sample.next_frame(bind=1)
    assert current[:8] == (("phase14",), ("drops",), ("queue", "7", 9.0), ("players",),
                          ("queue", "x", 3.5), ("queue", "A", 8.0), ("queue", "y", 3.5), ("queue", "B", 8.0))
    normal, icons = sample.published
    assert normal == tuple(zip(map(ord, "AB7xy"), (0, 0, 2, 2, 2), strict=True)), normal
    assert sorted({glyph for glyph, _ in icons}) == [0x05, 0x22], icons
    assert current[8:] == (("upload", 1, normal), ("upload", 2, icons), ("compute", 2, 0.25),
                           ("draw", 2, icons), ("compute", 1, 0.25), ("draw", 1, normal))

    def reused(partial=0.25):
        return (("phase14",), ("compute", 2, partial), ("draw", 2, icons), ("compute", 1, partial),
                ("draw", 1, normal))

    sample.set_players("CD", (0x16, 0x23))
    sample.put(RECORD, sample.records, *record(amount=8))
    assert sample.next_frame(bind=0, partial=0.75) == reused(0.75)
    sample.compute = False
    assert sample.next_frame(bind=1, advance=True) == (("phase14",),)
    sample.compute = True
    assert sample.next_frame(bind=0) == reused()

    sample.set_subscriptions(phase14=False)
    assert sample.next_frame(bind=1, advance=True) == ()
    sample.set_subscriptions()
    assert sample.next_frame(bind=0) == reused()

    camera, = sample.get("Q", sample.frame + 0x30)
    sample.put("Q", sample.frame + 0x30, 0)
    assert sample.next_frame(bind=1, advance=True) == ()
    sample.put("Q", sample.frame + 0x30, camera)
    assert sample.next_frame(bind=0) == reused()

    assert sample.next_frame(advance=True) == reused()
    assert sample.bind()[1] == 1
    sample.events.clear()
    sample.draw()
    assert sample.events == [] and sample.published == [normal, icons]
    assert sample.next_frame(bind=0) == reused()

    sample.put("B", sample.config + 0x258, 1)
    current = sample.next_frame(bind=1, advance=True)
    names = () if sample.get("i", sample.base + 0x49e208)[0] == 15 else ("C", "D")
    queued = tuple(event[1] for event in current if event[0] == "queue")
    assert queued == (("8", "x", "y") if not names else ("8", "x", "C", "y", "D")), current
    assert sorted({glyph for glyph, _ in sample.published[1]}) == [0x16, 0x23]
    pending = [sample.published[0][:1], sample.published[1][:1]]
    pending_bytes = [bytes(sample.cpu.mem_read(address, 0x70)) for address in (sample.batch, sample.icons)]

    sample.events.clear()
    sample.set_tag_enabled(False)
    assert sample.events == [("upload", 1, ()), ("upload", 2, ())]
    assert sample.published == [(), ()]
    assert sample.get("2Q", sample.players + 0x258) == (sample.player_records, sample.player_records + 0x200)
    assert sample.get("I", sample.tags + 0x1b8) == (13,)
    assert sample.next_frame(bind=0) == (("phase14",), ("compute", 2, 0.25), ("compute", 1, 0.25))

    current = sample.next_frame(bind=1, advance=True)
    assert current[:4] == (("phase14",), ("drops",), ("queue", "8", 9.0), ("players",))
    assert sample.published == [((ord("8"), 2),), ()]
    sample.set_subscriptions(phase17=False)
    current = sample.next_frame(bind=1, advance=True)
    assert current == (("phase14",), ("upload", 1, ()), ("compute", 2, 0.25), ("compute", 1, 0.25))
    assert sample.published == [(), ()]

    sample.set_tag_enabled(True)
    queues = ((sample.type0, sample.batch), (sample.type1, sample.icons))
    for (font, address), glyph in zip(queues, pending_bytes, strict=True):
        sample.cpu.mem_write(address, glyph)
        sample.put("Q", font + 0x12928, address + 0x70)
    sample.events.clear()
    sample.set_tag_enabled(False)
    assert sample.events == [("upload", 1, pending[0]), ("upload", 2, pending[1])]
    assert sample.published == pending
    for font, address in queues:
        assert sample.get("2Q", font + 0x12920) == (address, address)


def check_mixed_style_sort(sample):
    # Twenty-four glyphs enter the quicksort path. Equal styles may move.
    original = tuple((glyph, 2 if glyph < 12 else 0) for glyph in range(24))
    for index, record_fields in enumerate(original):
        sample.put("II", sample.batch + index * 0x70 + 0x44, *record_fields)
    sample.put("Q", sample.type0 + 0x12928, sample.batch + len(original) * 0x70)
    sample.call(0x183e0, sample.type0)
    uploaded, _ = sample.published
    assert sorted(uploaded) == sorted(original)
    assert [style for _, style in uploaded] == [0] * 12 + [2] * 12
    assert uploaded != tuple(sorted(original, key=lambda entry: entry[1]))


def check_equal_icon_style_sort(sample):
    for count in (128, 129):
        expected = list(range(count))
        for index in expected:
            sample.put("II", sample.icons + index * 0x70 + 0x44, index, 0)
        sample.put("3Q", sample.type1 + 0x12920,
                   sample.icons, sample.icons + count * 0x70, sample.icons + 0x4000)
        sample.call(0x183e0, sample.type1)
        if count == 129:
            expected[0], expected[64] = expected[64], expected[0]
        assert sample.published[1] == tuple((index, 0) for index in expected), count


def seed_glyph_queue(sample, font, count):
    # Provide backing storage for the existing records and both possible new records.
    start = sample.allocation_end - 0x120000
    cursor = start + count * 0x70
    sample.put("3Q", font + 0x12920, start, cursor, start + 10002 * 0x70)
    return cursor


def check_text_capacity(sample):
    assert sample.get("2i", sample.type0 + 0x10108 + ord(" ") * 32) == (0, 0)
    sample.put("I", sample.color, 0x00123456)
    sample.put("Qf4xQB7xf4xB", sample.stack + 0x28, sample.text, 8.0, sample.color, 0, 0.0, 0)
    cases = (
        (0, b"A \t\xc2\xa7cB{123456}C\x01\xe2\x98\x83D\0ignored", b"A ?BC??D", (0, 0, 0, 1, 1, 1, 1, 1)),
        (9998, b"A \t\xc2\xa7cB{123456}C", b"A ?", (0, 0, 0)),
        (9999, b"{FF0055}\xc2\xa7c \tA", b" ?", (1, 1)),
        (10000, b"\xc2\xa7cBC", b"B", (1,)),
        (10000, b"\xc2\xa7c{ff00ff}", b"", ()),
        (10000, b"\0C", b"", ()),
        (10001, b"\xc2\xa7cBC", b"", ()),
    )
    for count, text, glyphs, alphas in cases:
        cursor = seed_glyph_queue(sample, sample.type0, count)
        sample.cpu.mem_write(sample.text, text + b"\0")
        sample.call(0x19ea0, sample.type0, sample.anchor, sample.anchor, sample.anchor + 24)
        end, = sample.get("Q", sample.type0 + 0x12928)
        assert end == cursor + len(glyphs) * 0x70, (count, text)
        for index, (glyph, alpha) in enumerate(zip(glyphs, alphas, strict=True)):
            assert sample.get("f4xI", cursor + index * 0x70 + 0x3c) == (alpha, glyph), (count, text)


def check_icon_capacity(sample):
    color = sample.origins + 64
    sample.put("I", color, 0x00123456)
    sample.put("Qf4xQB7xf4xB", sample.stack + 0x28, sample.text, 8.0, color, 1, 0.0, 0)
    cases = (
        (9999, 0, 0x05, (0.0,)),
        (9999, 1, 0x05, (0.005, 0.0)),
        (10000, 0, 0x05, ()),
        (10000, 1, 0x05, ()),
        (10001, 1, 0x05, ()),
        (9999, 1, 0x00, ()),
        (9999, 1, 0x20, (0.005, 0.0)),
        (9999, 0, 0xff, (0.0,)),
    )
    for count, outline, byte, depths in cases:
        cursor = seed_glyph_queue(sample, sample.type1, count)
        sample.put("B", sample.type1 + 0x129a0, outline)
        sample.put("2B", sample.text, byte, 0)
        height = sample.call(0x1a120, sample.type1, sample.origins, sample.origins, sample.origins + 24)
        assert height == bits(8.0 * 128.0 / 96.0 if byte else 0.0)
        end, = sample.get("Q", sample.type1 + 0x12928)
        assert end == cursor + len(depths) * 0x70, (count, outline, byte)
        signed_glyph = byte if byte < 0x80 else byte - 0x100
        for index, depth in enumerate(depths):
            slot = cursor + index * 0x70
            assert sample.get("f4xi", slot + 0x3c) == (0.0, signed_glyph)
            assert sample.get("I", slot + 0x54) == (bits(depth),)


def check_font_programs(image):
    for _, store, load, slot in FONT_PROGRAMS:
        assert image.unpack("I", store) == image.unpack("I", load) == (slot,)
    sites = [call for call, *_ in FONT_PROGRAMS]
    with patch.dict(item_esp_shaders_sample.PROGRAMS, dict.fromkeys(sites, ()), clear=True):
        programs = item_esp_shaders_sample.capture(image)
    regular_vertex = programs[sites[0]][0]
    assert b"r.z+=.005;" in regular_vertex and b"const vec2 t=vec2(-7.5)" in regular_vertex
    assert b"if(f.color.w==0.)" in regular_vertex and b"gl_Position=vec4(2,2,2,1);" in regular_vertex
    for style, site in enumerate(sites[:4]):
        vertex, fragment = programs[site]
        assert vertex == regular_vertex
        assert (b"texture(text,texCoord+shadowOffset)" in fragment) == (style >= 2)
        assert (b"sin(gl_FragCoord.y*150./lineHeight*.025+fragWaveOffset)" in fragment) == (style % 2 == 1)

    plain, wave, shadow, shadow_wave, icon = (programs[site][1] for site in sites)
    assert b"color=vec4(fragColor.xyz*s,s);" in plain
    assert b"color=vec4(i*t,t);" in wave
    assert b"e*=.75;" in shadow and b"color=mix(l,t,s);" in shadow
    assert b"z*=.75;" in shadow_wave and b"color=mix(m,t,s);" in shadow_wave
    assert b"texture(text,texCoord)*fragColor" in icon and icon.count(b"texture(glintTexture,") == 2
    return programs


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    captured = []
    for path in parser.parse_args().images:
        image = Image(path)
        sample = PlayerTagLifecycle(image)
        check(sample)
        check_mixed_style_sort(sample)
        check_equal_icon_style_sort(sample)
        check_icon_capacity(sample)
        check_text_capacity(FormattedSample(image))
        captured.append(check_font_programs(image))
        print(f"{path.parent}: phase-14 order, font publication and drawing, deactivation, and glyph capacity match")
    first, second = captured
    assert first == second
    print("Both images agree on mixed text and equal icon style sorting and all five world font programs")
