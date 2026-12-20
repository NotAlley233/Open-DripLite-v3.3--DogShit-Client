"""Exercise native loading in two running JVM fixtures with Attach disabled."""

import argparse
from collections import namedtuple
import json
import math
import os
import re
from pathlib import Path
import struct
import subprocess
import time


HISTORY_PIXELS = namedtuple(
    "HistoryPixels",
    "red cyan gray_bands caption_pixels top bottom badge "
    "cyan_left cyan_top cyan_width cyan_height cyan_split_rows cyan_top_left cyan_middle_left "
    "cyan_tint_pixels body_left",
)
EMPTY_HISTORY = HISTORY_PIXELS(*((0,) * len(HISTORY_PIXELS._fields)))
# At scale 0.5 the right-anchored status marker is beyond the history clip at x=156.
CLIPPED_STATUS_CAPTION = 2


def check_hud_texture_cache(version, command, present):
    def frame(*, small=False, scene=False):
        begin = "hud-texture-cache-begin-scene" if scene else "hud-texture-cache-begin"
        assert command(begin) == "ok"
        try:
            assert present("swap") == (0.5,)
        finally:
            seeded, sampled, edited, at_scene, terminal, java = json.loads(command("hud-texture-cache-end"))

        assert seeded[0] == 7 and sampled[0] == 3, (seeded, sampled)
        assert all(seeded[1:9]) and set(seeded[1:9]).isdisjoint(sampled[1:5]), (seeded, sampled)
        if small:
            assert terminal == [4, *seeded[1:]], terminal
            assert java == sampled and at_scene == [-1], (java, sampled, at_scene)
            return

        assert terminal[:9] == [0, *seeded[1:5], 0, 0, 0, 0], (seeded, terminal)
        assert terminal[9:13] == seeded[9:13], (seeded, terminal)
        expected = sampled[:]
        expected[0] = 0
        if scene:
            assert at_scene == [4], at_scene
            expected[1:3] = edited[1:3]
            expected[5:7] = edited[5:7]
        else:
            assert at_scene == [-1], at_scene
        assert java == expected, (java, expected)

    frame()
    assert command("hud-display 4 64") == "ok"
    try:
        assert command("gui-tick") == "ok"
        frame(small=True)
    finally:
        assert command("hud-display 176 64") == "ok"
        assert command("gui-tick") == "ok"
    if version == "1.8.9":
        frame(scene=True)  # OpenGlHelper calls into Java during the legacy scene texture lookup.
    print(version, "HUD texture cache matched normal and small WGL window frames")


def check_hud_raster_cache(version, command, control, present):
    legacy = version == "1.8.9"
    gl_never, gl_less, gl_lequal, gl_greater = 0x0200, 0x0201, 0x0203, 0x0204
    src_alpha, one_minus_src_alpha, dst_alpha, dst_color = 0x0302, 0x0303, 0x0304, 0x0306
    ref_live, ref_cached, ref_glyph = 0x3EC00000, 0x3F200000, 0x3DCCCCCD

    def probe(kind, swaps=1):
        assert present(f"hud-raster-{kind}", swaps=swaps) == (0.5,)
        return json.loads(command("hud-raster-result"))

    assert command("hud-raster-cache-init") == "ok"
    # Mode 1 caches the row and combined layers for 16 ms. Prime and sample
    # in the same JVM command, rejecting pairs preempted across that interval.
    control("hud-theme 15")
    for _ in range(6):
        warm = probe("warm", swaps=2)
        if warm[0][0] < 15:
            break
    else:
        raise AssertionError((version, "HUD warm swap pair crossed the cache interval", warm))
    _, raster, java_raster, blend, java_blend, alpha, java_alpha = warm
    assert raster == [1, gl_greater, 0, 0] and java_raster == [0, gl_less, 1, 1], warm
    assert blend == [0, 1, one_minus_src_alpha, 1, one_minus_src_alpha], warm
    assert java_blend == [1, 1, one_minus_src_alpha, 0, 1], warm
    assert alpha == [int(legacy), gl_never, ref_live], warm
    assert java_alpha == ([1, gl_lequal, ref_cached] if legacy else []), warm

    assert command("hud-display 4 64") == "ok"
    try:
        assert command("gui-tick") == "ok"
        small = probe("small")
        assert small[1:] == [
            [1, gl_greater, 0, 0], [0, gl_less, 1, 1],
            [0, src_alpha, dst_color, dst_alpha, 1], [1, dst_alpha, 0x0301, 0, 1],
            [int(not legacy), gl_never, ref_live], [1, gl_lequal, ref_cached] if legacy else [],
        ], small
    finally:
        assert command("hud-display 176 64") == "ok"
        assert command("gui-tick") == "ok"

    batched = command("graphics-compute") == "true"
    control("hud-header 2")
    try:
        assert present("hud-frame")[1] > 0
        glyph = probe("glyph")
        assert glyph[3] == [1, 1, one_minus_src_alpha, 1, one_minus_src_alpha], glyph
        assert glyph[4] == [1, 1, one_minus_src_alpha, 0, 1], glyph
        expected_live = [int(legacy), gl_never, ref_live]
        expected_java = [1, gl_lequal, ref_cached] if legacy else []
        if legacy and batched:
            expected_live = expected_java = [1, gl_greater, ref_glyph]
        assert glyph[5:] == [expected_live, expected_java], glyph
    finally:
        control("hud-header 0")
        control("hud-theme 13")
    print(version, "HUD raster and legacy alpha cache matched WGL state handoff")


def check_hud_scene_states(version, command, control, refresh, incoming, physical):
    control("hud-theme 6")  # Mode 0 without the ordinary filter, so only a scene changes the viewport.
    assert command("hud-window-scene-probe-begin") == "true"
    invalid_enum, invalid_value, invalid_operation = 0x0500, 0x0501, 0x0502
    keep, always = 0x1E00, 0x0207

    def scene(source, *, selected, pending_error=False):
        assert command(source) == "ok", (version, source)
        if pending_error:
            assert command("graphics-error-seed") == "0"
        viewport = refresh()
        faces = json.loads(command("hud-window-scene-probe-stencil"))
        assert faces is not None and len(faces) == 32, (version, source, faces)
        seeded, forwarded = faces[:16], faces[16:]
        assert seeded[0] == 1 and seeded[2] == 0x0200 and seeded[9] == 0x0205, (version, source, seeded)
        expected_faces = [0, seeded[1], *([always, 0, 0xFF, 0xFF, keep, keep, keep] * 2)] if selected else seeded
        assert forwarded == expected_faces, (version, source, seeded, forwarded, expected_faces)
        expected_viewport = physical if selected else incoming
        assert viewport == [*expected_viewport, 1.0], (version, source, viewport, expected_viewport)
        error = int(command("graphics-error-read"))
        assert command("graphics-error-read") == "0", (version, source, error)
        return error

    try:
        assert scene("scene-on", selected=True) == 0
        for unavailable in ("scene-zero", "scene-negative", "scene-null"):
            assert scene(unavailable, selected=False) == 0

        if version == "1.8.9":
            assert command("scene-disable") == "ok"
            try:
                assert scene("scene-on", selected=False) == 0
            finally:
                assert command("scene-enable") == "ok"

        assert command("scene-invalid-is-texture") == "false"
        error = scene("scene-invalid", selected=True)
        if error == 0:
            # Compatibility drivers may create an object when first binding an unused positive name.
            assert command("scene-invalid-is-texture") == "true", version
        else:
            assert error in (invalid_value, invalid_operation), (version, error)
        assert scene("scene-on", selected=True) == 0

        assert scene("scene-cube", selected=True) == invalid_operation
        assert scene("scene-on", selected=True) == 0
        assert scene("scene-on", selected=True, pending_error=True) == invalid_enum
    finally:
        assert command("scene-null") == "ok"
    print(version, "HUD scene stencil, viewport, driver error and recovery matched WGL checks")


def check_hud_window_state(version, version_id, command, control, present):
    assert command("graphics") == "true"
    control(f"start {version_id} false")
    try:
        control("hud-theme 15")  # Keep both row clocks at 16 ms, with no blur or text.
        control("hud-off")
        assert command("hud-clear-seed-zero") == "ok"
        assert present("swap") == (0.5,)
        framebuffer_state = json.loads(command("hud-window-probe-begin"))
        try:
            assert framebuffer_state is not None, (version, "could not create two host FBOs")
            draw, read, element_ms = framebuffer_state
            assert draw > 0 and read > 0 and draw != read, framebuffer_state
            warm_limit_us = (min(element_ms, 16) - 1) * 1000
            assert warm_limit_us > 0, framebuffer_state
            incoming = [13, 7, 103, 41]
            physical = [0, 0, 176, 64]

            def sample(*, warm=False):
                suffix = "warm-swap" if warm else "swap"
                gamma, elapsed_us = present(f"hud-window-probe-{suffix}", swaps=2 if warm else 1)
                assert gamma == 0.5
                state = json.loads(command("hud-window-probe-state"))
                assert state is not None and state[5:] == [draw, read], (draw, read, state)
                return elapsed_us, state[:5]

            def refresh():
                time.sleep(max(element_ms, 16) / 1000)
                return sample()[1]

            control("hud-on")
            cold = sample()[1]
            assert cold == [*physical, 1.0], (version, "cold", cold)
            refreshed = refresh()
            assert refreshed == [*incoming, 1.0], (version, "warm refresh", refreshed)

            for _ in range(8):
                time.sleep(max(element_ms, 16) / 1000)
                elapsed_us, warm = sample(warm=True)
                if elapsed_us < warm_limit_us:
                    break
            else:
                raise AssertionError((version, "warm swap pair crossed the cache interval", warm_limit_us, elapsed_us))
            assert warm == [*incoming, 0.375], (version, "warm without refresh", warm)

            control("hud-theme 16")  # Mode 0 with the ordinary filter enabled on the warm targets.
            filtered = refresh()
            assert filtered == [*physical, 1.0], (version, "filtered", filtered)

            assert command("hud-display 4 64") == "ok"
            try:
                assert command("gui-tick") == "ok"
                small = sample()[1]
                assert small == [*incoming, 0.375], (version, "small", small)
            finally:
                assert command("hud-display 176 64") == "ok"
                assert command("gui-tick") == "ok"
            check_hud_scene_states(version, command, control, refresh, incoming, physical)
        finally:
            assert command("hud-window-probe-end") == "ok"
    finally:
        control("stop")
        assert present("swap") == (0.5,)
        assert command("hud-clear-reset-cache") == "ok"
        assert command("graphics-stop") == "ok"
    print(version, "HUD forwarded viewport, clear depth and split FBO bindings matched five window paths")


def check_hud_clear_cache(version, version_id, command, control, present):
    transparent = [0.0] * 4
    live = [0.125, 0.25, 0.375, 0.5, 0.625]
    cold_stage16 = True
    for seed, cached in (("zero", transparent), ("nonzero", [0.875, 0.75, 0.625, 0.5])):
        if command("graphics") != "true":
            print(version, "HUD clear cache check requires an OpenGL 3.3 or later WGL context")
            return False
        control(f"start {version_id} false")
        control("hud-theme 13")
        control("hud-off")
        assert command(f"hud-clear-seed-{seed}") == "ok"
        assert present("swap") == (0.5,)
        assert json.loads(command("hud-clear-cache")) == cached
        assert json.loads(command("hud-clear-live")) == live

        control("hud-on")
        if cold_stage16:
            # 0x2eb77 skips 0x8470 while the live view is missing. The first
            # eligible entry only sets the marker, even after a blocked frame.
            assert command("camera-off") == "ok"
            assert present("swap") == (0.5,)
            assert json.loads(command("hud-clear-live")) == live
            assert command("camera-on") == "ok"
            assert command("gui-tick") == "ok"
            assert present("swap") == (0.5,)
            assert json.loads(command("hud-clear-live")) == live
            assert json.loads(command("hud-clear-cache")) == cached
            cold_stage16 = False
        assert present("swap") == (0.5,)
        if version_id == 0:
            expected_cache = transparent
            expected_live = (live[:4] if seed == "zero" else transparent) + [1.0]
        else:
            assert int(command("hud-clear-pixels")) > 0
            expected_cache, expected_live = cached, live[:4] + [1.0]
        cache, values = (json.loads(command(query)) for query in ("hud-clear-cache", "hud-clear-live"))
        assert cache == expected_cache, (seed, cache, expected_cache)
        assert values == expected_live, (seed, values, expected_live)
        if seed == "nonzero":
            check_hud_texture_cache(version, command, present)
            check_hud_raster_cache(version, command, control, present)

        control("stop")
        assert present("swap") == (0.5,)
        if seed == "nonzero":
            assert command("world-raster-cache-reset") == "ok"
        assert command("hud-clear-reset-cache") == "ok"
        assert command("graphics-stop") == "ok"
    check_hud_window_state(version, version_id, command, control, present)
    print(version, "HUD clear cache and live OpenGL values passed WGL checks")
    return True


def read_history_pixels(command, present, frame="panel-history-frame"):
    assert present(frame) == (0.5, 0, 0)
    pixels = HISTORY_PIXELS(*json.loads(command("panel-history-pixels")))
    assert min(pixels) >= 0 and pixels.bottom <= 176, pixels
    return pixels


def check_panel_badges(version, version_id, command, control, present, *, core=False):
    graphics = "panel-badge-graphics-core" if core else "panel-badge-graphics"
    context = "OpenGL 4.2 core" if core else "OpenGL 3.3 or later"
    if command(graphics) != "true":
        print(version, f"panel badge check requires a {context} WGL context")
        return False
    control(f"start {version_id} false")
    assert present("swap") == (0.5,)
    control("hud-theme 9")
    control("hud-panel-settings 3")

    def sample(left, top, width, height):
        encoded = json.loads(command(f"panel-badge-pixels {left} {top} {width} {height}"))
        assert encoded is not None and len(encoded) == width * height, (left, top, width, height)
        return {
            (left + i % width, top + height - 1 - i // width): (rgb >> 16, (rgb >> 8) & 255, rgb & 255)
            for i, rgb in enumerate(encoded)
        }

    def unread_region():
        assert present("panel-history-frame") == (0.5, 0, 0)
        return sample(10, 1195, 130, 30)

    def unread_marker_visible():
        return any(max(rgb) > min(rgb) + 24 for rgb in unread_region().values())

    control("hud-unread 1 true false 1.25")
    assert not unread_marker_visible()
    time.sleep(0.5)
    assert unread_marker_visible()
    control("hud-unread 0 false false 1.25")
    assert not unread_marker_visible()
    control("hud-unread 1 true false 1.25")
    assert unread_marker_visible()  # A missing list kept the completed entrance.

    control("hud-unread 1 true true 1.25 00ffff 60")
    assert present("panel-history-frame") == (0.5, 0, 0)
    control("hud-panel-dismiss")
    assert unread_marker_visible()  # The present list's default count -1 cleared the offset.

    control("hud-panel-count 1 0 0 true")
    control("hud-unread 0 false false 1.25")
    assert not unread_marker_visible()
    control("hud-unread 1 true false 1.25")
    assert not unread_marker_visible()  # The present, empty list reset the entrance.
    control("hud-panel-count -1 0 0 false")

    batched = command("graphics-compute") == "true"

    def frame(has_status):
        assert present("panel-history-frame-compute") == (0.5, 0, 0)
        invocations = int(command("panel-history-compute-invocations"))
        expected = 64 if has_status and batched else 0
        assert invocations in (-1, expected), (has_status, invocations, expected)

    def backdrop_sides(has_status, top=1140):
        frame(has_status)
        return tuple(any(rgb != (0, 0, 0) for rgb in sample(x, top, 4, 4).values()) for x in (25, 290))

    control("hud-unread 0 true true 0.4")
    control("hud-panel-count 1 0 1 true")
    assert backdrop_sides(False, 300) == (True, False)  # Reuse the closed badge's logical dimensions.
    assert command("gui-tick") == "ok"
    control("hud-panel-count 1 12 1 true")
    assert backdrop_sides(True) == (False, True)
    control("hud-panel-count -1 0 0 false")
    assert backdrop_sides(False) == (False, True)
    control("hud-unread 0 false true 0.4")
    assert backdrop_sides(False) == (False, True)
    control("hud-panel-count 1 0 0 false")
    assert backdrop_sides(False) == (True, False)

    control("hud-unread 0 true true 2")
    assert command("gui-tick") == "ok"
    control("hud-panel-insert false A                B")
    control("hud-panel-edit 65 false true")  # Select across a gap with no glyph coverage.

    def panel_blend_pixels(frame_command):
        assert present(frame_command) == (0.5, 0, 0)
        points = ((160, 1205), (70, 1205))
        box, selection = (sample(x, y, 1, 1)[x, y] for x, y in points)
        border = sample(8, 600, 8, 1).values()
        assert all(r == g == b for r, g, b in (box, selection, *border)), (box, selection, border)
        return box[0], selection[0], max(rgb[0] for rgb in border)

    additive = panel_blend_pixels("panel-history-frame")
    inherited = panel_blend_pixels("panel-history-frame-blend")
    # GL_MAX keeps the inner box fill and the selection fill over their darker destinations.
    assert 50 <= inherited[0] <= 52 and 101 <= inherited[1] <= 103, (additive, inherited)
    assert additive[0] > inherited[0] + 4 and additive[1] > inherited[1] + 15, (additive, inherited)
    # Read the independent outer border halfway down the straight side, away from the composer.
    assert 50 <= inherited[2] <= 52 and additive[2] > inherited[2] + 3, (additive, inherited)
    control("hud-panel-edit 8 false false")

    # At scale 2 the empty draft's caret starts at x=25. Just outside, its
    # 0.2-wide transition reaches the center of pixel 24 but misses pixel 23.
    control("hud-unread 0 true true 2")
    assert command("gui-tick") == "ok"
    frame(False)
    caret_edge = sample(23, 1170, 2, 50)
    assert any(caret_edge[24, y][0] - caret_edge[23, y][0] >= 10 for y in range(1170, 1220)), caret_edge

    # The negative text width shifts the caret over the center of these
    # pixels. In the second case the input box itself has negative width.
    for scale, x in ((0.04078, 19), (0.02578, 10)):
        control(f"hud-unread 0 true true {scale}")
        assert command("gui-tick") == "ok"
        frame(False)
        caret = sample(x, 1170, 1, 50)
        lit = sum(r == g == b > 100 for r, g, b in caret.values())
        assert lit >= 8, (scale, lit)

    # Both images submit this caret at x = -1.02001953125. Its one-unit
    # box is left of the viewport, but antialiasing reaches the first column.
    control("hud-panel-count 1 0 1 false")
    control("hud-unread 0 true true 1.295655227774433")
    assert command("gui-tick") == "ok"
    control(f"hud-panel-insert false {' ' * 101}A")
    control("hud-panel-edit 36 false false")  # Home
    frame(False)
    baseline = sample(0, 1190, 2, 40)
    control("hud-panel-edit 35 false false")  # End
    for _ in range(2):
        control("hud-panel-edit 37 false false")  # Left
    frame(False)
    fringe = sample(0, 1190, 2, 40)
    first_column = [fringe[0, y][0] - baseline[0, y][0] for y in range(1190, 1230)]
    assert sum(value > 8 for value in first_column) >= 8, first_column
    assert all(fringe[1, y] == baseline[1, y] for y in range(1190, 1230))
    control("hud-panel-edit 65 false true")
    control("hud-panel-edit 8 false false")

    # At scale 3 the badge extends above the panel's antialiased top edge at y=28.
    control("hud-unread 0 false true 3")
    assert command("gui-tick") == "ok"
    control("hud-panel-text-scale 1.25")
    control("hud-panel-count 1 0 1 true")
    frame(False)
    assert all(rgb == (0, 0, 0) for rgb in sample(170, 26, 30, 2).values())
    control("hud-panel-count 1 12 1 true")
    frame(True)
    backdrop = sample(170, 26, 30, 2)
    assert any(r == g == b > 0 for r, g, b in backdrop.values()), backdrop

    status = sample(65, 39, 225, 36)
    caption = [x for (x, _), (r, g, b) in status.items() if r == g == b > 96]
    marker = [(x, y) for (x, y), (r, g, b) in status.items() if g > max(r, b) + 24]
    assert caption and marker and max(caption) < min(x for x, _ in marker), marker
    assert all(258 <= x < 280 and 42 <= y < 64 for x, y in marker), marker

    # One body glyph and the status fit in the same compute group.
    control("hud-panel-record 42 0 10")
    frame(True)
    assert sample(65, 39, 225, 36) == status

    control("hud-panel-record -1 0 10")
    control("hud-unread 0 false false 1.25")
    assert present("panel-history-frame") == (0.5, 0, 0)
    time.sleep(0.5)
    assert not unread_marker_visible()
    cached_height_region = sample(10, 465, 130, 40)
    assert any(max(rgb) > min(rgb) + 24 for rgb in cached_height_region.values())
    assert command("gui-tick") == "ok"

    def unread():
        region = unread_region()
        marker = {point: rgb for point, rgb in region.items() if max(rgb) > min(rgb) + 24}
        caption = [x for (x, _), (r, g, b) in region.items() if r == g == b > 96]
        assert marker and caption and max(x for x, _ in marker) < min(caption), marker
        assert all(25 <= x < 37 and 1203 <= y < 1216 for x, y in marker), marker
        return marker

    cyan = unread()
    assert all(g == b > r for r, g, b in cyan.values()), cyan
    control("hud-unread 0 false false 1.25 ff4000")
    orange = unread()
    assert cyan.keys() == orange.keys(), (cyan, orange)
    assert all(r > g > b and abs(4 * (g - b) - (r - b)) <= 8 for r, g, b in orange.values()), orange

    control("stop")
    assert present("panel-history-frame") == (0.5, 0, 0)
    assert command("graphics-stop") == "ok"
    print(version, context, "empty-history status, shared glyph batch, backdrop, and unread state passed WGL checks")
    return True


def check_panel_inbox(version, version_id, command, control, present):
    def configure(ready, available, expected=0):
        control(f"hud-panel-inbox {ready} {str(available).lower()}", expected)

    def slot(tag, value=0):
        data = bytearray(0x408)
        data[0] = tag
        if tag == 3:
            struct.pack_into("<iB3xIB", data, 0x08, value, 0, 0xff18f0f0, 0)
            data[0x15:0x1b] = b"Latest"
            data[0x35:0x44] = b"A short message"
        elif tag == 6:
            data[0x08] = value
        elif tag == 7:
            struct.pack_into("<i", data, 0x08, value)
        return data

    def enqueue(data, expected=0):
        encoded = "-" if data is None else data.hex()
        status = int(command(f"hud-panel-slot {encoded}"))
        assert status == expected, (None if data is None else data[:16].hex(), status, expected)

    def start_panel():
        control(f"start {version_id} false")
        assert present("swap") == (0.5,)
        control("hud-theme 5")
        control("hud-panel-settings 3")
        control("hud-unread 0 false true")

    def panel_frame(mode, phase6):
        if phase6:
            time.sleep(0.06)
        assert present(f"panel-{mode}-frame") == (0.5, 0, 0)
        return json.loads(command(f"panel-{mode}-pixels"))

    def chrome(color=None, record=False, *, phase6=False, backdrop_only=False):
        pixels = panel_frame("chrome", phase6)
        if backdrop_only:
            assert pixels[:6] == [0] * 6 and pixels[6] > 0 and pixels[7:] == [0] * 3, pixels
        elif color is None:
            assert pixels == [0] * 10, pixels
        else:
            assert pixels[:3] == [color] * 3 and (pixels[3] > 0) == record and pixels[4] > 0, pixels
            assert (pixels[7] > 0, pixels[8] > 0) == (color == 4, color == 2), pixels

    configure(1, True, 3)
    enqueue(slot(4), 3)
    if command("panel-chrome-graphics") != "true":
        print(version, "panel inbox requires an OpenGL 3.3 WGL context")
        return False
    start_panel()
    # Consume the cold-start stage 16 marker before the first pixel probe.
    present("panel-chrome-frame")
    chrome(backdrop_only=True)
    enqueue(slot(4), 3)
    configure(-2, True, 1)
    configure(0, True)
    chrome(1)
    enqueue(None, 1)
    enqueue(b"\x04", 1)
    for start, end in ((0x15, 0x35), (0x35, 0x408)):
        unterminated = slot(3, 42)
        unterminated[start:end] = b"a" * (end - start)
        enqueue(unterminated, 1)

    # Hold the full ring over an eligible swap. The HUD is off for these frames.
    for _ in range(60):
        enqueue(slot(255))
    for event in (slot(3, 42), slot(5), slot(6, 2)):
        enqueue(event)
    enqueue(slot(6, 1), 6)
    chrome(1, phase6=True)
    enqueue(slot(6, 1), 6)
    configure(1, True)
    chrome(4, phase6=True)

    # The previous batch advanced both indices to 63. The clear precedes the new record.
    for event in (slot(6, 2), slot(5), slot(4), slot(3, 43), slot(6, 1)):
        enqueue(event)
    chrome(2, True, phase6=True)
    chrome(2, True, phase6=True)

    # Disable panel drawing during consumption. Close the gate before showing its new state.
    control("hud-panel-settings 0")
    enqueue(slot(6, 2))
    chrome(phase6=True)
    configure(0, True)
    control("hud-panel-settings 3")
    control("hud-unread 0 false true")
    chrome(4, True)

    # With no mounted list, all four supported tags still release their slots.
    control("hud-unread 9 true true")
    configure(1, False)
    for _ in range(59):
        enqueue(slot(255))
    for event in (slot(5), slot(3, 43), slot(6, 2), slot(7, 12)):
        enqueue(event)
    enqueue(slot(4), 6)
    chrome(phase6=True, backdrop_only=True)
    control("hud-unread 0 false true")
    enqueue(slot(4))
    configure(1, True)
    chrome(1, phase6=True)

    configure(0, True)
    enqueue(slot(6, 2))
    configure(-1, False)
    enqueue(slot(4), 3)
    chrome(phase6=True, backdrop_only=True)
    configure(1, True)
    chrome(1, phase6=True)
    configure(-1, False)
    control("hud-panel-border 2")
    control("hud-panel-record 44 0 2")
    chrome(4, True)
    control("stop")
    chrome()
    assert command("graphics-stop") == "ok"

    assert command("panel-count-graphics") == "true"
    start_panel()
    configure(0, True)
    control("hud-panel-count 1 12 1 true")
    assert panel_frame("count", False) == CLIPPED_STATUS_CAPTION
    enqueue(slot(7, 0))
    assert panel_frame("count", True) == CLIPPED_STATUS_CAPTION
    configure(1, True)
    assert panel_frame("count", True) == 0
    enqueue(slot(7, -(1 << 31)))
    enqueue(slot(7, 12))
    enqueue(slot(5))
    assert panel_frame("count", True) == CLIPPED_STATUS_CAPTION
    enqueue(slot(7, (1 << 31) - 1))
    enqueue(slot(7, -(1 << 31)))
    assert panel_frame("count", True) == 0
    control("stop")
    assert panel_frame("count", False) == 0
    assert command("graphics-stop") == "ok"

    assert command("panel-history-graphics") == "true"
    start_panel()
    control("hud-panel-record -1 0 2")
    assert read_history_pixels(command, present).caption_pixels > 0
    configure(1, False)
    assert read_history_pixels(command, present).caption_pixels == 0
    control("hud-panel-dismiss")
    configure(-1, False)
    control("hud-unread 0 false true")
    reopened = read_history_pixels(command, present)
    assert reopened.cyan > 0 and reopened.caption_pixels > 0, reopened
    control("hud-panel-dismiss")
    control("hud-unread 0 false true")
    acknowledged = read_history_pixels(command, present)
    assert acknowledged.cyan > 0 and acknowledged.caption_pixels == 0, acknowledged
    control("stop")
    assert present("panel-history-frame") == (0.5, 0, 0)
    assert command("graphics-stop") == "ok"
    print(version, "stage-6 panel inbox capacity, wrap, gates, records, border, and count passed")
    if not check_panel_badges(version, version_id, command, control, present):
        return False
    check_panel_badges(version, version_id, command, control, present, core=True)
    return True


def check_panel_outbound(version, version_id, command, control):
    slot_size = 0x408

    def start_panel():
        control(f"start {version_id} false")
        # A late host snapshot cannot reopen a panel whose effective switch
        # is off. No window hook or physical keyboard is involved here.
        control("hud-on")
        control("hud-panel-settings -1")
        control("hud-off")
        for settings in (-1, 0):
            control(f"hud-panel-settings {settings}")
            control("hud-unread 0 true true")
            control("hud-panel-insert false hidden")
            edit(65, ctrl=True)
            assert command("hud-panel-copy 128 false") == "0 0", settings
        control("hud-panel-settings 3")
        control("hud-unread 0 true true")

    def edit(key, ctrl=False, expected=0):
        control(f"hud-panel-edit {key} false {str(ctrl).lower()}", expected)

    def submit(text, expected=0):
        control(f"hud-panel-insert false {text}")
        edit(13, expected=expected)

    def take_slot(capacity=0, *, destination=False, required=True):
        return command(f"hud-panel-take-slot {capacity} {str(destination).lower()} {str(required).lower()}")

    def expect_slot(tag, payload, capacity=slot_size, previous_payload=b""):
        expected = struct.pack("<B3xI1024s", tag, len(payload), payload + previous_payload[len(payload):])
        result = take_slot(capacity, destination=True).split()
        assert result[:2] == ["0", str(slot_size)] and len(result) == 3, result[:2]
        actual = bytes.fromhex(result[2])
        assert len(actual) == slot_size, len(actual)
        assert actual == expected, (tag, payload[:16], next(
            index for index, (received, wanted) in enumerate(zip(actual, expected)) if received != wanted
        ))

    def submission_payload(sequence, text):
        return struct.pack("<I256s", sequence, text.encode("ascii"))

    def expect_submission(sequence, text, previous_payload=b""):
        expect_slot(4, submission_payload(sequence, text), previous_payload=previous_payload)

    def legacy_payload(index):
        return submission_payload(index + 1, f"legacy-{index:02}")

    assert take_slot() == "3 0"
    start_panel()
    control("radar-roster-name true LegacyOnly")
    assert command("hud-panel-take -1") == "0 0"
    for index in range(63):
        submit(f"legacy-{index:02}")
    submit("  retry  ", expected=6)
    assert command("hud-panel-take -1") == "0 10"
    assert command("hud-panel-take 9") == "1 10"
    assert command("hud-panel-take 10") == "0 10 legacy-00"
    edit(13)
    for index in range(1, 63):
        assert command("hud-panel-take 10") == f"0 10 legacy-{index:02}"
    assert command("hud-panel-take 6") == "0 6 retry"
    assert command("hud-panel-take -1") == "0 0"
    control("hud-panel-outbound 1")
    control("hud-panel-outbound 2", 1)
    assert take_slot() == "0 0"
    assert take_slot(slot_size, destination=True) == "0 0"

    control("hud-unread 0 false true")
    control("hud-panel-insert false no-list")
    edit(65, ctrl=True)
    edit(13)
    assert take_slot() == "0 0"
    assert command("hud-panel-copy -1 false") == "0 0"
    edit(65, ctrl=True)
    assert command("hud-panel-copy 8 true") == "0 8 no-list"
    control("hud-unread 0 true true")
    control("hud-panel-insert false no-list")
    control("hud-panel-inbox 1 true")
    control("hud-panel-inbox 1 false")
    edit(65, ctrl=True)
    edit(13)
    assert take_slot() == "0 0"
    assert command("hud-panel-copy -1 false") == "0 0"
    edit(65, ctrl=True)
    assert command("hud-panel-copy 8 true") == "0 8 no-list"
    control("hud-panel-inbox -1 false")

    control("hud-panel-insert false &c")
    edit(65, ctrl=True)
    edit(13)
    assert take_slot() == "0 0"
    assert command("hud-panel-copy -1 false") == "0 0"
    edit(65, ctrl=True)
    assert command("hud-panel-copy 3 true") == "0 3 &c"

    # Java passes U+0000 and the supplementary character in modified UTF-8.
    encoded_name = bytes.fromhex("50c080eda0bdedb880") + b"\0"
    long_name = "N" * 300
    long_payload = long_name.encode("ascii") + b"\0"
    control("radar-roster-name true encoded")
    submit("  first-outbound  ")
    control("radar-roster-name true encoded")
    control("radar-roster-name false encoded")
    control("radar-roster-name false encoded")
    control(f"radar-roster-name true {long_name}")
    submit("after-roster")

    assert take_slot(1) == "1 0"
    assert take_slot(slot_size, destination=True, required=False) == "1 0"
    assert take_slot() == f"0 {slot_size}"
    assert take_slot(0, destination=True) == f"1 {slot_size}"
    assert take_slot(slot_size - 1, destination=True) == f"1 {slot_size}"
    assert take_slot() == f"0 {slot_size}"
    assert command("hud-panel-take -1") == "6 0"
    assert command("hud-panel-take 128") == "6 0"
    expect_slot(1, encoded_name, capacity=slot_size + 1, previous_payload=legacy_payload(0))
    assert command("hud-panel-take -1") == "0 15"
    assert command("hud-panel-take 14") == "1 15"
    assert command("hud-panel-take 15") == "0 15 first-outbound"
    assert command("hud-panel-take -1") == "6 0"
    expect_slot(1, encoded_name, previous_payload=legacy_payload(2))
    expect_slot(2, encoded_name, previous_payload=legacy_payload(3))
    expect_slot(2, encoded_name, previous_payload=legacy_payload(4))
    expect_slot(1, long_payload)
    expect_submission(66, "after-roster")
    assert take_slot() == "0 0"

    # Fill the ring with both producers, then advance the sequence through 255
    # while the full ring drops new events.
    control("radar-roster-name false encoded")
    for sequence in range(67, 129):
        submit(f"native-{sequence:02}")
    edit(13)
    control("radar-roster-name true DroppedName")
    dropped_draft = "  dropped"
    for _ in range(129, 256):
        submit(dropped_draft)
    edit(65, ctrl=True)
    assert command("hud-panel-copy -1 false") == "0 0"
    edit(38)  # Up recalls the original untrimmed draft.
    edit(65, ctrl=True)
    draft_size = len(dropped_draft) + 1
    assert command(f"hud-panel-copy {draft_size} false") == f"0 {draft_size} {dropped_draft}"
    edit(40)  # Down restores an empty draft.

    expect_slot(2, encoded_name, previous_payload=legacy_payload(7))
    submit("sequence-256")
    expect_submission(67, "native-67")
    submit("sequence-257")
    for sequence in range(68, 128):
        expect_submission(sequence, f"native-{sequence:02}")
    expect_submission(128, "native-128", previous_payload=long_payload)
    expect_submission(256, "sequence-256")
    control("hud-panel-outbound 0")
    expect_submission(257, "sequence-257")
    assert take_slot() == "0 0"
    assert command("hud-panel-take -1") == "0 0"

    control("radar-roster-name false DroppedName")
    assert take_slot() == "0 0"

    control("hud-panel-insert false utf8-draft")
    control("hud-panel-input-bytes 2", 1)
    control("hud-panel-input-bytes 1")
    edit(65, ctrl=True)
    assert command("hud-panel-copy -1 false") == "0 0"
    control(f"hud-panel-insert true {'a' * 127}")
    edit(65, ctrl=True)
    control("hud-panel-insert false Z")
    assert command("hud-panel-copy -1 false") == "0 0"
    edit(65, ctrl=True)
    assert command("hud-panel-copy 128 false") == f"0 128 {'a' * 127}"
    control("hud-panel-insert true ")
    submit("byte-history")
    expect_submission(258, "byte-history")
    control("hud-panel-input-bytes 0")
    edit(65, ctrl=True)
    assert command("hud-panel-copy 11 false") == "0 11 utf8-draft"
    control("hud-panel-input-bytes 1")
    edit(38)
    edit(65, ctrl=True)
    assert command("hud-panel-copy 13 false") == "0 13 byte-history"
    control("stop")
    assert take_slot() == "6 0"
    print(version, "panel outbound FIFO, slot bytes, native drops, and legacy reads passed")
    return True


def check_panel_history_markers(command, control, present):
    control("hud-panel-text-scale 1.25")
    samples = []
    for kind in range(7):
        control("hud-panel-clear")
        control(f"hud-panel-record 42 {kind} 3")
        samples.append(read_history_pixels(command, present))

    plain, zigzag, ring, second_ring, chevron, diamond, unknown = samples
    assert plain == unknown and plain.cyan == 0 and plain.body_left > 0, samples
    assert ring == second_ring, samples
    # Type-1 advances at body size 20, each followed by the 1.5-unit gap.
    for pixels, advance in zip(samples[1:6], (13, 18, 18, 21, 21)):
        assert pixels.cyan > 0 and pixels.cyan_tint_pixels >= 0.9 * pixels.cyan, pixels
        assert 20 <= pixels.cyan_left < 30 and 140 <= pixels.cyan_top < 152, pixels
        assert pixels.cyan_left + pixels.cyan_width <= pixels.body_left, pixels
        assert abs(pixels.body_left - plain.body_left - advance) <= 1, pixels

    control("hud-panel-clear")
    control("hud-panel-text-scale 1")


def check_panel_history_text(command, control, present):
    batched = command("graphics-compute") == "true"
    dispatch_counts = []

    def compute_frame(admitted):
        pixels = read_history_pixels(command, present, "panel-history-frame-compute")
        invocations = int(command("panel-history-compute-invocations"))
        expected = ((admitted + 63) // 64) * 64 if batched else 0
        assert invocations in (-1, expected), (admitted, invocations, expected)
        dispatch_counts.append(invocations)
        return pixels

    encoding_samples = []
    for preset in (7, 8, 9):
        control("hud-panel-clear")
        control(f"hud-panel-record 42 0 {preset}")
        encoding_samples.append(read_history_pixels(command, present))
    ascii_title, utf8_title, transparent_title = encoding_samples
    # RGB stays visible at alpha 1/255. The batch discards unknown bytes and alpha-zero glyphs.
    assert ascii_title.red > 0 and all(pixels.gray_bands > 0 for pixels in encoding_samples), encoding_samples
    expected_red = 0 if batched else ascii_title.red
    assert utf8_title.red == transparent_title.red == expected_red, encoding_samples

    capacity_samples = []
    for padding, admitted in ((4, 9999), (5, 9995)):
        control("hud-panel-clear")
        control(f"hud-panel-record 42 0 {padding}")
        for record_id in range(43, 52):
            control(f"hud-panel-record {record_id} 0")
        control("hud-panel-record 52 1 3")
        control("hud-panel-record 53 0 6")
        capacity_samples.append(compute_frame(admitted))

    exact, overflow = capacity_samples
    assert exact.red > 0 and exact.cyan == overflow.cyan > 0, capacity_samples
    if batched:
        # The offscreen title leaves six or five byte slots. A refused title leaves room for its body.
        assert overflow.red == 0 and overflow.gray_bands == exact.gray_bands + 1, capacity_samples
    else:
        assert exact == overflow, capacity_samples

    control("hud-panel-clear")
    assert compute_frame(0) == EMPTY_HISTORY
    for preset, admitted in ((10, 1), (11, 64), (12, 65), (13, 0)):
        control(f"hud-panel-record 42 0 {preset}")
        pixels = compute_frame(admitted)
        if admitted > 0:
            assert pixels.gray_bands > 0, (preset, pixels)
        control("hud-panel-clear")

    print("Panel history compute invocations", dispatch_counts)


def check_panel_history_scissor(version, version_id, command, control, present):
    if command("panel-history-scissor-graphics") != "true":
        print(version, "panel history scissor check requires an OpenGL 3.3 WGL context")
        return False

    control(f"start {version_id} false")
    assert present("swap") == (0.5,)
    control("hud-theme 5")
    control("hud-on")
    control("hud-unread 0 true true 1.3")
    control("hud-panel-count 1 0 0 true")

    def fill_history():
        for record_id in range(1, 22):
            control(f"hud-panel-record {record_id} 2 3")

    def scissor_pixels(frame="panel-history-frame"):
        assert present(frame) == (0.5, 0, 0)
        pixels = json.loads(command("panel-history-scissor-pixels"))
        assert min(pixels) >= 0, pixels
        return pixels

    def samples_and_header():
        scissor_pixels("panel-history-frame-glyph-scissor")
        return int(command("hud-glyph-samples")), int(command("header-pixels"))

    def expect_clip(primary, secondary):
        scissor_pixels()
        scissor = json.loads(command("panel-history-scissor-state"))
        assert len(scissor) in (5, 10) and scissor[:5] == primary, (version, scissor, primary)
        if len(scissor) == 10:
            assert scissor[5:] == secondary, (version, scissor, secondary)

    control("hud-unread 0 true false 1.3")
    expect_clip([1, 0, 0, 800, 600], [0, 5, 6, 17, 23])
    control("hud-unread 0 true true 1.3")
    control("hud-panel-inbox 1 false")
    history_clip = [0, 20, 50, 759, 470]
    expect_clip(history_clip, history_clip)
    control("hud-panel-inbox 1 true")
    composer_clip = [0, 25, 20, 749, 29]
    expect_clip(composer_clip, composer_clip)
    control("hud-panel-inbox -1 false")

    control("hud-header 2")
    control("hud-unread 0 true false 1.3")
    scissor_pixels()
    assert int(command("header-pixels")) > 0
    closed = samples_and_header()
    control("hud-unread 0 true true 1.3")
    control("hud-panel-inbox 1 false")
    absent = samples_and_header()
    control("hud-panel-inbox 1 true")
    empty = samples_and_header()
    # The header lies outside the history box. Its visible pixels require the
    # final composite to draw after the open panel disables the slot-0 scissor.
    assert closed == (0, 0) and all(samples > 0 and header > 0 for samples, header in (absent, empty)), (
        version, closed, absent, empty,
    )
    control("hud-header 0")
    control("hud-panel-inbox -1 false")

    for empty_at_large_scale in (True, False):
        control("hud-panel-scroll -2147483648")
        control("hud-panel-clear")
        if not empty_at_large_scale:
            fill_history()

        # Layout updates the scroll limit even if the history clip has negative height.
        control("hud-panel-text-scale 30")
        assert present("panel-history-frame") == (0.5, 0, 0)
        control("hud-panel-scroll 8")
        if empty_at_large_scale:
            fill_history()

        control("hud-panel-text-scale 1")
        scrolled = scissor_pixels()
        rgb = [(pixel >> 16, (pixel >> 8) & 255, pixel & 255) for pixel in scrolled]
        # The native top edge at GL y=520 leaves the first ring visible on rows 518 and 519.
        for red, green, blue in rgb[:2]:
            assert green > red + 16 and blue > red + 16, (empty_at_large_scale, rgb)
        red, green, blue = rgb[2]
        assert red == green == blue, (empty_at_large_scale, rgb)

    control("hud-panel-scroll -2147483648")
    bottom = scissor_pixels()
    assert bottom != scrolled, bottom

    # A wheel event between clear and the next layout still uses the last laid-out limit.
    control("hud-panel-scroll 4")
    control("hud-panel-clear")
    control("hud-panel-scroll 4")
    fill_history()
    assert scissor_pixels() == scrolled

    # An empty frame at the normal scale clamps both scroll fields to zero.
    control("hud-panel-clear")
    scissor_pixels()
    control("hud-panel-scroll 8")
    fill_history()
    assert scissor_pixels() == bottom

    control("hud-panel-inbox 1 true")
    fill_history()
    assert scissor_pixels() == bottom
    control("hud-panel-scroll 8")
    control("hud-panel-inbox 1 false")
    scissor_pixels()  # The open panel has no list during this frame.
    control("hud-panel-inbox 1 true")
    fill_history()
    assert scissor_pixels() == scrolled

    control("hud-unread 0 true false 1.3")
    control("hud-unread 0 true true 1.3")
    assert scissor_pixels() == bottom

    control("stop")
    assert present("panel-history-frame") == (0.5, 0, 0)
    assert command("graphics-stop") == "ok"
    print(version, "fractional-scale history scissor and scroll ordering passed WGL checks")
    return True


def check_immediate_hud_rows(version, version_id, command, control, present):
    def start(graphics):
        if command(graphics) != "true":
            print(version, "immediate HUD text requires an OpenGL 4.2 core WGL context")
            return False
        graphics_version = command("graphics-version")
        assert graphics_version.startswith("4.2"), graphics_version
        assert command("graphics-compute") == "false"
        control(f"start {version_id} false")
        assert present("swap") == (0.5,)
        control("hud-theme 5")
        control("hud-on")
        return True

    def stop(frame):
        control("stop")
        present(frame)
        assert command("graphics-stop") == "ok"

    if not start("graphics-core"):
        return False
    present("hud-frame")  # Consume the cold-start stage 16 marker before staging text.
    control("hud-header 2")  # A later text fragment in the same submission, with no intervening icon.
    assert command("gui-tick") == "ok"
    present("hud-frame")  # Capture the header before measuring the module row.
    header = int(command("header-pixels"))
    assert header > 0, header

    def module_probe(preset):
        control(f"hud-list {preset}")
        present("hud-frame")
        assert int(command("header-pixels")) == header
        return int(command("module-pixels")), int(command("module-left"))

    short, boundary, wrapped = (module_probe(preset) for preset in (8, 9, 10))
    assert short[0] > 0 and boundary[0] > 0 and wrapped[0] == 0, (short, boundary, wrapped)
    assert 160 <= short[1] < 176 and abs(boundary[1] - short[1]) <= 2, (short, boundary)
    stop("hud-frame")
    print(version, "main HUD glyph index wrap and following header passed OpenGL 4.2 checks")

    if not start("panel-history-graphics-core"):
        return False
    control("hud-unread 0 true true")

    def history_probe(preset):
        control("hud-panel-clear")
        control(f"hud-panel-record 42 0 {preset}")
        control("hud-panel-record 43 0 2")  # A cyan title submitted after the long red title.
        pixels = read_history_pixels(command, present)
        return pixels, int(command("panel-history-red-intensity"))

    boundary, boundary_intensity = history_probe(14)
    wrapped, wrapped_intensity = history_probe(15)
    assert boundary.red > 0 and wrapped.red >= boundary.red, (boundary, wrapped)
    assert 0 < boundary_intensity < wrapped_intensity, (boundary_intensity, wrapped_intensity)
    assert boundary.cyan == wrapped.cyan > 0 and boundary.cyan_top == wrapped.cyan_top, (boundary, wrapped)
    stop("panel-history-frame")
    print(version, "chat history glyph index wrap and following title passed OpenGL 4.2 checks")
    return True


def check_hud_list_cache(command, control, present):
    def rightmost_pixel():
        present("hud-frame")
        return int(command("hud-rightmost"))

    control("hud-theme 5")
    control("hud-list 1")
    control("hud-on")
    assert command("gui-tick") == "ok"
    present("hud-frame")  # Start the HUD phase clock.
    baseline = rightmost_pixel()
    assert 170 <= baseline < 176, baseline
    assert int(command("module-pixels")) > 0

    control("hud-theme 10")  # Scale all HUD coordinates by 3/4 with the GUI tick held fixed.
    cached = rightmost_pixel()
    assert abs(cached - baseline * 0.75) <= 3, (baseline, cached)
    assert command("hud-depth-clear") == "ok"
    assert command("gui-tick") == "ok"
    assert rightmost_pixel() == cached  # The depth-clear sample belongs to the preceding GUI tick.
    refreshed = rightmost_pixel()
    assert abs(refreshed - baseline) <= 2, (baseline, refreshed)

    # This frame has no other HUD content to keep the compositor running.
    control("hud-list 0")
    assert rightmost_pixel() == -1  # No list text or backdrop anywhere in the buffer.
    control("hud-off")
    present("hud-frame")
    control("hud-theme 1")
    assert command("gui-tick") == "ok"


def check_hud_performance(version, version_id, command, control, swap, options):
    if version != "1.8.9":
        return False
    width, height = options.hud_size.split("x")
    profile = (f"graphics-timing {options.hud_core42} {width} {height} "
               f"{not options.hud_solid_scene} {not options.hud_partial_state}")
    if command(profile) != "true":
        print(version, "HUD timing context unavailable", profile)
        return False

    info = command("graphics-timing-info")
    assert info.endswith(" | " + options.hud_size), info
    print(version, "HUD timing WGL", info, "hz", options.hud_hz, "sync", options.hud_sync,
          "GPU timestamps", options.hud_gpu, "checked JNI", options.hud_check_jni, "binds", options.hud_texture_calls,
          "partial state", options.hud_partial_state, "scene", "1x1" if options.hud_solid_scene else options.hud_size,
          flush=True)
    control(f"start {version_id} false")
    assert swap() == 0.5
    control("hud-theme 15")
    control("hud-header 0")
    control("hud-list 0")
    control("hud-panel-settings 0")

    def timed_frames(frames, moves, notices=False):
        return command(f"time-frames {frames} {moves} {options.hud_hz} {options.hud_sync} "
                       f"{options.hud_texture_calls} {options.hud_gpu} {notices}")

    def measure(label, moves=0, notices=False):
        timed_frames(options.hud_warmup, moves)
        if notices:
            control("notice")
        # A separate, due row capture proves the work was submitted. Synchronous
        # GL queries and Python pipe I/O must never enter a timed frame.
        time.sleep(0.025)
        primitives, compute, forwarded = map(int, command("timing-draw-counts").split())
        assert primitives >= 0 and forwarded > 0, (label, primitives, forwarded)
        assert command("graphics-error-read") == "0", label
        result = timed_frames(options.hud_frames, moves, notices)
        assert command("graphics-error-read") == "0", label
        print(version, "HUD timing", label, f"primitives={primitives} compute={compute}", result, flush=True)
        return primitives

    control("hud-off")
    off = measure("off")
    control("hud-on")
    empty = measure("empty")
    assert empty > off, (off, empty)
    control("hud-header 2")
    assert measure("header") > empty
    control("hud-header 0")
    previous = empty
    for count in (1, 8, 16, 32):
        control(f"hud-list-count {count}")
        drawn = measure(f"rows-{count}")
        assert drawn > previous, (count, previous, drawn)
        previous = drawn

    # Change one feature at a time. Keep these controls separate from snapshots
    # of text: adding a row alone does not run the module it names.
    control("hud-list-count 16")
    control("hud-header 7")
    control("hud-theme 9")
    layered = measure("layered-16")
    assert command("scene-on") == "ok"
    scene = measure("scene-16")
    assert scene > layered, (scene, layered)
    control("hud-theme 17")
    assert measure("effects-16") > scene
    control("hud-theme 9")
    control("hud-radar 1 0 false 1 10")
    control("hud-inventory 1 3 2 1 1")
    control("hud-panel-settings 3")
    control("hud-unread 5 true false")
    assert measure("widgets-16") > scene
    measure("widgets-motion-16", 8)
    control("hud-list-live 0")
    measure("live-widgets", 8)
    control("hud-list-count 16")
    control("hud-theme 18")
    measure("default-widgets-16")
    control("hud-theme 19")
    fps = measure("fps-widgets-16")
    assert measure("notices-widgets-16", notices=True) > fps

    control("stop")
    timed_frames(2, 0)
    control("on", 3)
    assert command("graphics-stop") == "ok"
    return True


def check_hud_list_live(version, version_id, command, control, present):
    if command("graphics") != "true":
        print(version, "live HUD list requires an OpenGL 3.3 WGL context")
        return False

    def pixels():
        assert present("hud-frame")[0] == 0.5
        right = int(command("hud-rightmost"))
        green = max(json.loads(command("hud-green-runs")))
        red = int(command("module-pixels"))
        left = int(command("module-left"))
        return right, green, red, left

    def assert_blank():
        sample = pixels()
        assert sample[:3] == (-1, 0, 0), sample

    def assert_green():
        right, green, red, _ = sample = pixels()
        assert right >= 0 and green > 0 and red == 0, sample

    def enable_sprint():
        control("module35-config 1")
        present("hud-frame")  # Observe the enable transition before waiting for it to settle.
        time.sleep(0.26)
        assert_green()

    control(f"start {version_id} false")
    control("hud-theme 5")
    control("hud-on")
    control("hud-list-live 0")
    assert command("gui-tick") == "ok"
    present("hud-frame")  # Initialize the phase 4 boundary.
    control("hud-panel-settings 1")  # Chat has a real switch and its catalog flag excludes it.
    control("module-change")
    assert_blank()

    enable_sprint()
    assert command("camera-off") == "ok"
    assert command("gui-tick") == "ok"
    assert command("hud-depth-clear") == "ok"
    assert command("camera-on") == "ok"
    assert_blank()  # A live camera cannot fill the captured eye source.
    assert command("hud-depth-clear") == "ok"
    assert_blank()  # The same tick does not rebuild the camera reference.
    if version_id == 1:
        assert int(command("secondary-texture 3553")) > 0
        assert_green()  # Phase 1 supplies an initialized eye history while the snapshot camera is missing.
    assert command("gui-tick") == "ok"
    assert command("hud-depth-clear") == "ok"
    assert_green()

    control("hud-list-live 2")  # Metadata claims Visual. The real Movement category is hidden.
    assert_blank()
    control("hud-list-live 1")
    control("hud-list-live 3", 1)  # Unknown ID.
    control("hud-list-live 4", 1)  # Duplicate ID.
    right, green, red, metadata_left = sample = pixels()
    assert right >= 0 and green == 0 and red > 0, sample

    control("hud-list 1")  # The shorter, explicit red Status snapshot replaces the live list.
    right, green, red, snapshot_left = sample = pixels()
    assert right >= 0 and green == 0 and red > 0 and metadata_left + 2 < snapshot_left, sample
    control("hud-list 0")
    assert_blank()
    control("hud-list-live 0")
    assert_green()
    control("warning-list 20 true")  # The explicit catalog snapshot keeps its blue name and green key/detail.
    assert_green()

    control("module35-config -1")
    assert_green()  # The explicit snapshot remains visible and the real switch is still observed.
    time.sleep(0.26)
    control("hud-list-live 1")
    assert_blank()  # Neither metadata-only Ghost nor the expired disabled Sprint may appear.

    control("hud-list-live 0")
    enable_sprint()
    control("module35-config -1")
    assert_green()  # The falling edge still draws its row.
    control("module35-config 1")
    assert_green()  # Reversing early in the exit keeps the row visible.
    time.sleep(0.26)
    control("module35-config -1")
    assert_green()
    time.sleep(0.26)
    assert_blank()

    enable_sprint()
    control("hud-list-live -1")
    assert_blank()
    check_hud_list_live_details(command, control, present)
    control("hud-list-live -1")
    control("stop")
    assert_blank()
    assert command("graphics-stop") == "ok"
    print(version, "live HUD list switches, metadata, filters, transitions, keys and suffixes passed WGL checks")
    return True


def check_hud_list_live_details(command, control, present):
    def details(module_id, *, alternate=False, show_suffix=True, show_keys=True, key="-", suffix="-"):
        flags = int(alternate) | (int(show_suffix) << 1) | (int(show_keys) << 2)
        control(f"hud-list-details {module_id} {flags} {key} {suffix}")

    def coverage():
        assert present("hud-frame")[0] == 0.5
        sample = json.loads(command("hud-list-coverage"))
        assert 0 <= min(sample) < max(sample) <= 255, "expected visible HUD row coverage"
        return sample

    details(35)
    unbound = coverage()
    details(35, key="[A]")
    uppercase = coverage()
    assert uppercase != unbound, "the reference uppercase key should change the row"

    details(35)
    control("hud-module-key 35 65")  # VK_A
    control("hud-module-key 0 65", 1)
    control("hud-module-key 45 65", 1)
    control("hud-module-key 35 256", 1)
    assert coverage() == uppercase, "the binding should update the current live row"

    details(35, alternate=True, key="[a]")
    lowercase = coverage()
    details(35, alternate=True, key="[A]")
    assert coverage() != lowercase, "the reference key cases should have different glyphs"
    details(35, alternate=True)
    assert coverage() == lowercase, "alternate mode should render the lowercase binding"

    details(35, key="[W]")
    override = coverage()
    assert override != uppercase, "the explicit key should take priority"
    control("hud-module-key 35 66")  # A binding update must not replace the explicit key.
    assert coverage() == override, "the key update should preserve the override"
    control("hud-module-key 35 65")

    control("hud-list 1")
    coverage()
    control("warning-list 20 true")
    coverage()
    details(35, show_keys=False)
    assert coverage() == unbound, "show_keys should hide the binding"
    details(35)
    assert coverage() == uppercase, "the binding should survive both snapshot APIs"
    control("hud-module-key 35 0")
    assert coverage() == unbound, "VK 0 should clear the binding"

    control("module35-config -1")
    details(37)
    control("module37-config 1 0 0 2.25")
    present("hud-frame")
    time.sleep(0.26)  # Wait for Sprint's exit and Timer's entrance to settle.
    multiplier = coverage()
    details(37, suffix="2.25x")
    assert coverage() == multiplier, "the active Timer should render its multiplier"
    details(37, show_suffix=False)
    assert coverage() != multiplier, "show_suffix should hide the generated multiplier"
    details(37, suffix="manual")
    assert coverage() != multiplier, "the explicit suffix should take priority"

    details(37)
    control("module37-config 1 0 0 6")  # The native factor gate rejects values above 5.
    time.sleep(0.06)
    gated = coverage()
    assert gated != multiplier, "gating should change the multiplier label"
    details(37, suffix="1.00x")
    assert coverage() == gated, "the gated Timer should render 1.00x"

    control("module37-config -1 0 0 1")
    details(11)
    control("native-delay-backtrack 1 -175 0 7")
    present("hud-frame")
    time.sleep(0.26)
    delay = coverage()
    details(11, suffix="-175 ms")
    assert coverage() == delay, "Backtrack should render signed milliseconds"
    details(11, show_suffix=False)
    assert coverage() != delay, "the generated delay should add visible text"
    control("native-delay-backtrack -1 0 0 7")

    details(27)
    control("misplace-config 1 1.25 2.75")
    present("hud-frame")
    time.sleep(0.26)
    range_coverage = coverage()
    details(27, suffix="1.3-2.8")
    assert coverage() == range_coverage, "Misplace should render both decimal endpoints"
    details(27, show_suffix=False)
    assert coverage() != range_coverage, "show_suffix should hide the Misplace range"

    details(27)
    control("misplace-config 1 2.75 -1.25")
    signed_range = coverage()
    control("misplace-config 1 NaN 2.75", 1)
    control("misplace-config 1 1.25 Infinity", 1)
    control("misplace-config -2 1.25 2.75", 1)
    assert coverage() == signed_range, "invalid settings should preserve the active range"
    details(27, suffix="2.8--1.3")
    assert coverage() == signed_range, "Misplace should render signed endpoints in field order"
    details(27, suffix="-1.3-2.8")
    assert coverage() != signed_range, "reversing the endpoints should change the row"

    control("misplace-config -1 0 0")
    present("hud-frame")
    time.sleep(0.26)
    present("hud-frame")
    assert int(command("hud-rightmost")) == -1, "clearing Misplace should remove the row after its transition"

    for module_id, enable, disable, suffix in (
        (7, "module7-config 1 1 0 12.75", "module7-config -1 1 0 12.75", "12 CPS"),
        (34, "module34-config 1 0 8.75", "module34-config -1 0 8.75", "9 CPS"),
    ):
        details(module_id)
        control(enable)
        present("hud-frame")
        time.sleep(0.26)
        rate = coverage()
        details(module_id, suffix=suffix)
        assert coverage() == rate, (module_id, suffix)
        details(module_id, show_suffix=False)
        assert coverage() != rate, (module_id, "the generated click rate should add visible text")
        control(disable)


def check_hud_display_cache(command, control, present):
    def right_edge(expected_width=None):
        if expected_width is not None:
            assert command(f"hud-expect-viewport {expected_width} 64") == "ok"
        present("hud-frame")
        return int(command("hud-rightmost"))

    def gui_tick():
        assert command("gui-tick") == "ok"

    control("hud-theme 5")
    control("hud-list 1")
    control("hud-on")
    gui_tick()
    present("hud-frame")
    wide = right_edge()
    assert 170 <= wide < 176, wide

    assert command("hud-display 108 64") == "ok"
    assert command("hud-depth-clear") == "ok"
    gui_tick()
    assert right_edge() == wide
    narrow = right_edge(108)
    assert 102 <= narrow < 108, narrow

    # Hold the actual viewport at the last admitted size while testing the cached host fields.
    assert command("hud-viewport 108 64") == "ok"
    assert command("hud-display 176 4") == "ok"
    assert right_edge() == narrow
    gui_tick()
    assert right_edge() == -1
    assert command("hud-display 176 64") == "ok"
    assert right_edge() == -1  # A small height stays cached until stage 2.
    assert command("hud-viewport 0 0") == "ok"
    gui_tick()
    assert right_edge() == wide

    assert command("hud-display 176 -1") == "ok"
    gui_tick()
    assert right_edge() == -1
    assert command("hud-display 108 64") == "ok"
    assert right_edge() == wide  # Only the sentinel height is sampled again.
    gui_tick()
    assert right_edge(108) == narrow

    assert command("hud-display 176 64") == "ok"
    gui_tick()
    control("hud-list 0")
    control("hud-off")
    present("hud-frame")
    control("hud-theme 1")


def check_hud_notice_cache(command, control, present):
    def progress_bounds():
        present("hud-frame")
        return tuple(json.loads(command("hud-green-bounds")))

    # The progress bar's right and bottom edges stay fixed while its fill shrinks.
    baseline = progress_bounds()
    assert 157 <= baseline[0] <= 162 and 10 <= baseline[1] <= 15, baseline
    progress_sample = f"hud-progress-alpha {baseline[0]} {baseline[1]}"
    additive = json.loads(command(progress_sample))
    present("hud-frame-rows-blend")
    inherited = json.loads(command(progress_sample))
    pairs = tuple(zip(additive, inherited, strict=True))
    assert all(0 <= current <= reference for reference, current in pairs), pairs
    assert any(reference - current > 3 for reference, current in pairs), pairs

    control("hud-theme 11")
    cached = progress_bounds()
    assert abs(cached[0] - baseline[0] * 0.75) <= 2, (baseline, cached)
    # glReadPixels measures Y from the bottom of the 64-pixel framebuffer.
    assert abs(cached[1] - (64 - (64 - baseline[1]) * 0.75)) <= 2, (baseline, cached)
    assert command("hud-depth-clear") == "ok"
    assert command("gui-tick") == "ok"
    depth_sampled = progress_bounds()
    assert depth_sampled == cached, (cached, depth_sampled)

    refreshed = progress_bounds()
    assert 162 <= refreshed[0] <= 168 and 7 <= refreshed[1] <= 12, refreshed

    control("hud-theme 5")
    assert command("gui-tick") == "ok"
    assert progress_bounds() == (-1, -1)
    assert int(command("hud-rightmost")) == -1
    control("hud-theme 11")
    # Stage 4 has already sampled the width but only samples height once notices are enabled.
    reenabled = progress_bounds()
    assert reenabled == (cached[0], refreshed[1]), (cached, refreshed, reenabled)

    control("hud-theme 1")
    assert command("gui-tick") == "ok"


def check_yellow_hud_status_icon(command):
    pixels = json.loads(command("hud-notice-icon-pixels"))
    green, yellow, red, left, right, gray_message = pixels
    # Yellow glyph edges also satisfy the red hue test; only yellow is required.
    assert green == 0 and yellow > 0, pixels
    assert 105 <= left < right <= 119 and gray_message > 0, pixels


def expire_hud_notices(present):
    time.sleep(0.05)
    present("hud-frame")  # Flush the pending module changes before starting the countdown.
    time.sleep(3.5)


def check_module_notices(version, version_id, command, control, present):
    if command("graphics") != "true":
        print(version, "module notices require an OpenGL 3.3 WGL context")
        return False

    def progress_bars():
        assert present("hud-frame")[0] == 0.5
        green_runs = json.loads(command("hud-green-runs"))
        assert len(green_runs) == 64 and min(green_runs) >= 0, green_runs
        bars = []
        previous_run = 0
        for run in green_runs:
            # At this scale the green title glyphs have shorter runs than a progress bar.
            if run >= 12:
                if previous_run < 12:
                    bars.append(run)
                else:
                    bars[-1] = max(bars[-1], run)
            previous_run = run
        return bars

    def settled_bars():
        time.sleep(0.05)
        present("hud-frame")
        time.sleep(0.5)
        return progress_bars()

    control(f"start {version_id} false")
    control("hud-theme 11")  # Green progress bars with enough space for both groups.
    assert progress_bars() == []

    control("hud-on")
    control("module35-config 1")
    control("module35-config -1")
    control("module35-config -2", 1)
    hud_only = settled_bars()
    # The Sprint setters cancel before a swap. The implicit HUD panel adds no Chat change.
    assert len(hud_only) == 1 and 40 <= hud_only[0] < 100, hud_only

    control("hud-panel-settings 1")
    control("hud-panel-settings 1")
    chat = settled_bars()
    # The first explicit Chat configuration adds a single row. Repeating it adds none.
    assert len(chat) == 2 and abs(chat[0] - hud_only[0]) <= 2, (hud_only, chat)

    control("hud-off")
    assert progress_bars() == []
    control("module35-config 1")
    assert progress_bars() == []
    control("module35-config -1")
    control("hud-panel-settings 0")
    assert progress_bars() == []

    time.sleep(3.6)  # The old rows expire while the HUD is off. The pending changes still need flushing.
    assert progress_bars() == []
    control("hud-on")
    resumed = settled_bars()
    # Sprint appeared in both directions on separate swaps. The HUD and Chat changes
    # leave one plural row per direction, each wider than a single original message.
    assert len(resumed) == 2 and min(resumed) > hud_only[0], (hud_only, resumed)

    control("stop")
    assert progress_bars() == []
    assert command("graphics-stop") == "ok"
    print(version, "automatic module changes, swap coalescing and deferred grouped notices passed")
    return True


def check_nio_scope(version, version_id, command, control, present, snapshot):
    assert command("nio-open") == "1"
    control(f"start {version_id} false")
    state = snapshot("FIELDS 28\n")
    assert state[2] == "0" and state[-2:] == ["NIO", "2"], state[-2:]
    assert present("swap") == (0.5,)
    control("position-trail-config 4 0 400 0 true false false")
    control("position-trail-policy 0 0")
    control("position-trail-test-active true")
    assert command("nio-send") == "8"
    time.sleep(0.05)
    # The local routing policy forwards when the host has no filter.
    assert command("nio-poll") == "8"
    control("position-trail-test-active false")
    control("position-trail-config -1 0 0 0 false false false")
    control("position-trail-policy -1 0")
    assert command("nio-close") == "1"
    control("stop")
    print(version, "ineligible NIO thread forwarded read and write")
    return True


def check_nio_filter(version, version_id, command, control, present, snapshot):
    assert command("nio-open") == "1"
    control(f"start {version_id} false")
    state = snapshot("FIELDS 28\n")
    assert state[2] == "0" and state[-2:] == ["NIO", "3"], state[-2:]
    # The first frame establishes the exchange clock; the second publishes the
    # input gate the module queries read.
    assert present("swap") == (0.5,)
    assert present("swap") == (0.5,)
    # The process carries OPENDRIP_NIO_THREAD_FILTER. Set the real Windows
    # description of this fixture thread, then exercise the production gate.
    assert command("nio-thread opendrip-test-io") == "1"
    control("nio-delay-mode 1 0")
    assert command("nio-send") == "8"
    assert command("nio-poll") == "0"
    control("nio-delay-mode 2 0")
    assert command("nio-send") == "8"  # Pass drains the held prefix and forwards.
    time.sleep(0.05)
    assert int(command("nio-poll")) + int(command("nio-poll")) == 16
    # A nonmatching description forwards at the wrapper and bypasses hold.
    control("nio-delay-mode 1 0")
    assert command("nio-thread render") == "1"
    assert command("nio-send") == "8"
    time.sleep(0.05)
    assert command("nio-poll") == "8"
    # The local filter also forwards an empty description.
    assert command("nio-thread ") == "1"
    assert command("nio-send") == "8"
    time.sleep(0.05)
    assert command("nio-poll") == "8"
    # The read gate follows the same gate: eligible matches hold, empty forwards.
    control("nio-delay-mode -1 0")
    assert command("nio-thread opendrip-test-io") == "1"
    assert command("nio-send") == "8"
    time.sleep(0.05)
    control("position-trail-config 4 0 400 0 true false false")
    control("position-trail-policy 0 0")
    control("position-trail-test-active true")
    assert command("nio-poll") == "0"
    assert command("nio-thread ") == "1"
    assert command("nio-poll") == "8"
    control("position-trail-test-active false")
    control("position-trail-config -1 0 0 0 false false false")
    control("position-trail-policy -1 0")
    assert command("nio-close") == "1"
    control("stop")
    print(version, "NIO thread filter matched, mismatched and empty descriptions")
    return True


def check_nio_pump(version, version_id, command, control, present):
    assert command("nio-open") == "1"
    assert command("nio-block-open") == "1"
    control(f"start {version_id} false")
    assert present("swap") == (0.5,)
    assert present("swap") == (0.5,)
    assert command("nio-thread opendrip-test-io") == "1"
    # A second connection blocks inside the wrapper on a thread with no
    # description match. The render-thread pump must still run.
    assert command("nio-block-start") == "1"
    control("nio-delay-mode 0 120")
    assert command("nio-send") == "8"
    assert command("nio-poll") == "0"
    time.sleep(0.18)
    assert present("swap") == (0.5,)
    assert command("nio-poll") == "8"
    control("nio-delay-mode -1 0")
    assert command("nio-block-stop") == "1"
    assert command("nio-block-close") == "1"
    assert command("nio-close") == "1"
    control("stop")
    print(version, "frame pump continued while another socket read blocked")
    return True


def check_self_status_rows(version, version_id, command, control, present):
    if command("graphics") != "true":
        print(version, "self status rows require an OpenGL 3.3 WGL context")
        return False

    control(f"start {version_id} false")
    control("hud-theme 2")
    assert present("hud-frame") == (0.5, 0, 0)

    def settle():
        time.sleep(0.05)
        present("hud-frame")
        time.sleep(0.5)
        present("hud-frame")
        return json.loads(command("hud-notice-icon-pixels"))

    def expire():
        time.sleep(3.6)
        present("hud-frame")

    # State 1 is the startup producer; the debug path covers states 2-4.
    control("hud-on")
    pixels = settle()
    print(version, "state 1 pixels", pixels, "frame", present("hud-frame"))
    green, yellow, red, left, right, gray = pixels
    assert gray > 0, ("state 1", pixels)
    assert present("hud-frame")[2] not in (0, -1), ("state 1 frame", pixels)

    expire()
    control("debug status 2 Self two")
    pixels = settle()
    print(version, "state 2 pixels", pixels, "frame", present("hud-frame"))
    green, yellow, red, left, right, gray = pixels
    assert gray > 0 and red > 0, ("state 2", pixels)

    expire()
    control("debug status 3 Self three")
    pixels = settle()
    print(version, "state 3 pixels", pixels, "frame", present("hud-frame"))
    green, yellow, red, left, right, gray = pixels
    assert gray > 0 and yellow > 0, ("state 3", pixels)

    expire()
    control("debug status 4 Self four")
    pixels = settle()
    print(version, "state 4 pixels", pixels, "frame", present("hud-frame"))
    green, yellow, red, left, right, gray = pixels
    assert gray > 0, ("state 4", pixels)

    control("hud-off")
    control("stop")
    assert command("graphics-stop") == "ok"
    print(version, "client self status states 1-4 reached the HUD queue and pixels")
    return True


def check_inventory_hint_style(version_id, command, control, present):
    assert command("inventory-pixel-background") == "ok"
    control(f"start {version_id} false")
    control("hud-theme 5")
    control("hud-panel-settings 0")
    control("hud-on")
    show_hint = "hud-inventory 1 3 2 1 1"
    hide_hint = "hud-inventory 0 3 2 1 1"
    control(show_hint)

    def pixels(frame="inventory-frame"):
        assert present(frame) == (0.5, 0, 0)
        rgb = json.loads(command("inventory-pixels"))
        assert len(rgb) == 176 * 32 and min(rgb) >= 0
        return [(pixel >> 16, pixel >> 8 & 255, pixel & 255) for pixel in rgb]

    def bright_hint(min_red=128):
        # The hint's red pulse changes independently of its coverage.
        deadline = time.monotonic() + 1.5
        while time.monotonic() < deadline:
            rgb = pixels()
            if max(red for red, _, _ in rgb) >= min_red:
                return rgb
        raise AssertionError("The inventory hint did not reach the bright part of its red pulse")

    def green_channel(rgb):
        return [green for _, green, _ in rgb]

    def shadow_pixels(rgb):
        return sum(red == 0 and green < 247 for red, green, _ in rgb)

    initial = bright_hint()
    nonlinear = green_channel(initial)
    assert shadow_pixels(initial) == 0
    pixels("inventory-frame-glyph-samples")
    hint_samples = int(command("hud-glyph-samples"))
    clipped_hint = pixels("inventory-frame-glyph-scissor")
    clipped_samples = int(command("hud-glyph-samples"))
    assert hint_samples > 0 and clipped_samples == 0, (version_id, hint_samples, clipped_samples)
    assert all(rgb == (0, 255, 0) for rgb in clipped_hint), version_id
    # The brightest covered pixel uses the frame's Unix milliseconds.
    # Bracket the swap's sample with the system clock on the Python side.
    checked = 0
    deadline = time.monotonic() + 2
    while checked < 4 and time.monotonic() < deadline:
        before = time.time_ns() // 1_000_000
        rgb = pixels()
        after = time.time_ns() // 1_000_000
        if not 0 <= after - before <= 70:
            continue
        red = max(r for r, _, _ in rgb)
        expected = {((-(now % 500 // 2)) & 255) | 0x11 for now in range(before, after + 1)}
        assert red in expected, (version_id, before % 500, after % 500, red, sorted(expected))
        checked += 1
    assert checked == 4, checked
    control("hud-theme 9")
    assert green_channel(pixels()) == nonlinear  # Rounded settings alone leave empty ROWS unchanged.
    control("hud-theme 5")

    assert command("warning-scene approach") == "ok"
    assert command("gui-tick") == "ok"
    control("fireball-warning 2 true true 0 0")
    assert green_channel(pixels("warning-frame")) == nonlinear  # COMBINED draws after ROWS.
    control("fireball-warning 2 true false 0 0")
    inherited = shadow_pixels(bright_hint())
    assert inherited > 0, inherited

    control("hud-header 2")
    # A plain row clears the inherited style. The due merge pauses Alpha before compositing the cached ROWS.
    assert green_channel(pixels()) == nonlinear
    control("hud-theme 9")
    rounded = bright_hint()
    assert shadow_pixels(rounded) == 0
    control("hud-header 0")
    control("hud-theme 5")
    linear = green_channel(pixels())  # The following empty ROWS keeps linear coverage.
    assert green_channel(rounded) == linear
    assert sum(abs(a - b) >= 3 for a, b in zip(nonlinear, linear)) >= 20
    control("hud-header 2")
    control("hud-theme 12")
    assert green_channel(pixels()) == linear  # Square rows reach linear coverage at scale 1.25.
    control("hud-theme 5")
    assert green_channel(pixels()) == nonlinear
    control("hud-header 0")

    control("hud-off")
    control("bed-config 0")
    assert green_channel(pixels()) == nonlinear  # The empty bed callback follows ROWS in this frame.
    control("bed-config -1")
    assert shadow_pixels(bright_hint()) > 0
    control("hud-on")
    control("hud-header 1")
    assert green_channel(pixels()) == nonlinear  # A square badge has a row even without a text glyph.
    control("hud-header 0")

    control("hud-panel-settings -1")  # The HUD's default panel is subscribed even without a list.
    assert shadow_pixels(bright_hint()) > 0
    control("hud-unread 0 true false")  # A closed chat callback can leave a shadow without drawing its badge.
    assert shadow_pixels(bright_hint()) > 0
    control("hud-unread 1 true false 1.25")
    # The first frame sets the inherited coverage before the badge enters the sampled area.
    assert green_channel(pixels()) == linear
    # Keep the panel backdrop to the left of the inventory hint in both list states.
    for has_list in ("false", "true"):
        control(f"hud-unread 0 {has_list} true 0.065")
        with_panel = green_channel(pixels())
        assert all(with_panel[i] == nonlinear[i] for i in range(len(nonlinear)) if 55 <= i % 176 < 121), has_list
    control("hud-unread 0 false false")
    control("hud-header 1")
    assert green_channel(pixels()) == nonlinear
    control("hud-header 0")

    assert command("inventory-radar-overlap") == "ok"
    control(hide_hint)
    control("hud-radar 1 2 true 1.5 10")
    assert command("gui-tick") == "ok"
    assert command("hud-depth-clear") == "ok"
    radar = pixels()
    overlap = [index for index, ((red, _, _), (_, _, blue)) in enumerate(zip(initial, radar))
               if red >= 24 and blue >= 160]
    assert len(overlap) >= 3, len(overlap)
    control(show_hint)
    both = bright_hint(max(red for red, _, _ in radar) + 10)
    blue_changes = [(radar[index][2], both[index][2]) for index in overlap if both[index][2] != radar[index][2]]
    assert not blue_changes, blue_changes
    control("stop")
    assert all(pixel == (0, 255, 0) for pixel in pixels())


def check_panel_window(version, version_id, command, control, present, swap):
    if command("panel-history-graphics") != "true":
        print(version, "panel window test requires an OpenGL 3.3 context")
        return False
    assert command("panel-window-prepare") == "true"
    assert command("panel-window-hooked") == "false"
    foreground_available = command("panel-window-focus") == "true"
    control(f"start {version_id} false")
    control("hud-theme 5")
    control("hud-panel-settings 1")
    control("hud-unread 0 false false")
    control("hud-panel-hotkey 256", 1)
    control("hud-panel-hotkey -1", 1)
    hotkey = 0x77  # F8
    control(f"hud-panel-hotkey {hotkey}")
    control("hud-panel-record 42 0 1")
    control("hud-panel-record -1 0 2")

    keydown, keyup, char, wheel, other_message = 0x100, 0x101, 0x102, 0x20a, 0x8021

    def window_message(message, value, forwarded):
        control(f"panel-window-message {message} {value}", int(forwarded))

    def cursor_calls():
        return tuple(map(int, command("panel-cursor").split()))

    def next_gui_tick(*, clear=True):
        assert command("gui-tick") == "ok"
        if clear:
            assert command("hud-depth-clear") == "ok"
        return swap()

    def window_panel_hidden():
        pixels = read_history_pixels(command, present)
        assert pixels[:6] == EMPTY_HISTORY[:6], pixels

    def stop_panel_window():
        control("stop")
        window_panel_hidden()
        assert command("panel-window-hooked") == "false"
        window_message(other_message, 0, forwarded=True)
        window_message(keyup, hotkey, forwarded=True)
        assert command("graphics-stop") == "ok"

    def switch_focus(action):
        if command(f"panel-window-{action}") == "true":
            return True
        stop_panel_window()
        print(version, f"panel depth, ROWS and modal messages passed; Windows denied foreground change ({action})")
        return False

    assert swap() == 0.5
    assert command("panel-window-hooked") == "false"
    next_gui_tick(clear=False)
    assert command("panel-window-hooked") == "true"
    window_panel_hidden()
    initial_capture = int(foreground_available)
    assert cursor_calls() == (0, initial_capture)
    window_message(other_message, 0, forwarded=True)
    window_message(char, ord("z"), forwarded=True)
    window_message(0x201, 1, forwarded=True)

    # A programmatic open lets the fixture exercise stage 2 even if Windows denied foreground activation.
    control("hud-unread 0 false true")
    window_message(keydown, ord("Z"), forwarded=False)
    window_message(keyup, ord("Z"), forwarded=True)
    window_message(keydown, 0x5b, forwarded=True)  # Left Windows key.
    window_message(0x201, 1, forwarded=False)
    window_message(0x202, 0, forwarded=False)
    window_message(wheel, 0, forwarded=False)
    assert command("gui-tick") == "ok"
    assert cursor_calls() == (0, initial_capture)
    assert command("hud-combined-clear") == "ok"
    assert cursor_calls() == (0, initial_capture)
    assert command("hud-depth-clear") == "ok"
    assert cursor_calls() == (1, initial_capture)
    window_message(char, ord("g"), forwarded=False)
    control("hud-panel-edit 65 false true")
    assert command("chat-other") == "ok"
    assert command("gui-tick") == "ok"
    assert command("hud-depth-clear") == "ok"  # The second pure depth clear does not read the new tick.
    assert command("hud-panel-copy 2 false") == "0 2 g"
    swap()  # A swap publishes window gates without advancing the panel.
    assert command("hud-panel-copy 2 false") == "0 2 g"
    assert command("hud-depth-clear") == "ok"
    assert command("hud-panel-copy -1 false") == "0 0"
    window_message(char, ord("z"), forwarded=True)
    assert cursor_calls() == (1, initial_capture)
    assert command("chat-close") == "ok"
    next_gui_tick()

    control("hud-unread 0 false true")
    assert cursor_calls() == (1, initial_capture)
    assert read_history_pixels(command, present).cyan > 0
    assert cursor_calls() == (2, initial_capture)  # ROWS can apply the cursor before the next pure clear.
    next_gui_tick()
    assert cursor_calls() == (2, initial_capture)
    assert command("chat-other") == "ok"
    next_gui_tick()
    assert command("chat-close") == "ok"
    next_gui_tick()
    assert cursor_calls() == (2, initial_capture)
    if not foreground_available:
        window_message(keyup, hotkey, forwarded=True)
        window_panel_hidden()
        assert cursor_calls() == (2, 0)
        stop_panel_window()
        print(version, "panel depth, ROWS and modal messages passed; Windows denied foreground activation")
        return True

    if not switch_focus("away"):
        return True
    next_gui_tick()
    window_message(keyup, hotkey, forwarded=True)
    window_panel_hidden()
    if not switch_focus("focus"):
        return True
    assert command("chat-other") == "ok"
    next_gui_tick()
    window_message(keyup, hotkey, forwarded=True)
    window_panel_hidden()
    assert command("chat-close") == "ok"
    next_gui_tick()

    window_message(keydown, hotkey, forwarded=True)
    window_panel_hidden()
    window_message(keyup, hotkey, forwarded=True)
    assert command("camera-off") == "ok"  # Suppress ROWS while the stage-2 reference gates are exercised.
    assert cursor_calls() == (2, initial_capture)
    for missing, restore in (("inventory-world-off", "inventory-world-on"), ("leave", "enter"),
                             ("panel-settings-off", "panel-settings-on")):
        assert command(missing) == "ok"
        gamma = next_gui_tick()
        if missing == "panel-settings-off":
            assert math.isnan(gamma), gamma
        assert cursor_calls() == (2, initial_capture), missing
        assert command(restore) == "ok"
        assert command("hud-depth-clear") == "ok"
        assert cursor_calls() == (2, initial_capture), restore  # The missing-reference frame still consumed the tick.
        swap()
    if not switch_focus("away"):
        return True
    assert command("camera-on") == "ok"
    next_gui_tick()
    actual = cursor_calls()
    assert actual == (3, initial_capture), (version, actual, command("trajectory-foreground"))
    if not switch_focus("focus"):
        return True
    next_gui_tick()
    assert cursor_calls() == (3, initial_capture)
    opened = read_history_pixels(command, present)
    assert opened.cyan > 0 and opened.caption_pixels > 0, opened

    window_message(other_message, 0, forwarded=True)
    window_message(wheel, 120, forwarded=False)
    assert read_history_pixels(command, present).cyan == 0
    window_message(wheel, -120, forwarded=False)
    assert read_history_pixels(command, present) == opened
    control("hud-panel-clear")
    control("hud-panel-record -1 0 2")
    unread_panel = read_history_pixels(command, present)
    assert unread_panel.cyan > 0 and unread_panel.caption_pixels > 0, unread_panel
    for c in "  typed here  ":
        window_message(char, ord(c), forwarded=False)
    window_message(char, 13, forwarded=False)
    assert command("hud-panel-take -1") == "0 11"
    assert command("hud-panel-take 11") == "0 11 typed here"
    window_message(char, 0xd83d, forwarded=False)
    window_message(char, 0xde80, forwarded=False)
    window_message(char, 13, forwarded=False)
    assert command("hud-panel-take-hex 5") == "0 5 f09f9a80"
    assert command("hud-panel-take -1") == "0 0"

    control("hud-panel-input-bytes 1")
    window_message(char, 0x0141, forwarded=False)  # low byte A
    window_message(char, 0x0101, forwarded=False)  # filtered low byte
    window_message(char, 0x0142, forwarded=False)  # low byte B
    window_message(char, 0x0108, forwarded=False)  # low-byte backspace
    window_message(char, 0x010a, forwarded=False)  # low-byte Enter
    assert command("hud-panel-take 2") == "0 2 A"
    control("hud-panel-input-bytes 0")

    window_message(char, ord("g"), forwarded=False)
    assert command("leave") == "ok"
    assert command("chat-open") == "ok"
    next_gui_tick(clear=False)
    window_message(keydown, ord("Z"), forwarded=False)
    next_gui_tick()
    window_message(keydown, ord("Z"), forwarded=True)
    window_message(keyup, 27, forwarded=True)
    window_message(char, ord("z"), forwarded=False)
    window_message(wheel, 0, forwarded=False)
    assert command("enter") == "ok"
    assert command("chat-close") == "ok"
    next_gui_tick()
    control("hud-panel-edit 65 false true")
    assert command("hud-panel-copy 2 false") == "0 2 g"

    assert command("chat-other") == "ok"
    read_history_pixels(command, present)
    assert command("hud-panel-copy 2 false") == "0 2 g"
    next_gui_tick()
    assert command("hud-panel-copy -1 false") == "0 0"
    window_message(char, ord("z"), forwarded=True)
    window_panel_hidden()
    assert cursor_calls() == (3, initial_capture)
    assert command("chat-close") == "ok"
    # Reacquire foreground before the GUI tick that publishes the hotkey gate.
    if not (int(command("trajectory-foreground")) & 1) and not switch_focus("focus"):
        return True
    next_gui_tick()
    assert cursor_calls() == (3, initial_capture)

    window_message(keyup, hotkey, forwarded=True)
    window_message(keydown, ord("Z"), forwarded=False)
    reopened = read_history_pixels(command, present)
    assert reopened == unread_panel, (reopened, unread_panel)
    next_gui_tick()
    assert cursor_calls() == (4, initial_capture)
    window_message(keydown, 27, forwarded=False)
    assert read_history_pixels(command, present) == reopened
    window_message(keyup, 27, forwarded=False)
    assert cursor_calls() == (4, initial_capture)
    if not switch_focus("away"):
        return True
    next_gui_tick()
    window_panel_hidden()
    assert cursor_calls() == (4, initial_capture)
    if not switch_focus("focus"):
        return True
    next_gui_tick()
    assert cursor_calls() == (4, initial_capture)  # The out-of-focus close already consumed its mouse transition.
    window_message(keyup, hotkey, forwarded=True)
    read_panel = read_history_pixels(command, present)
    assert read_panel.cyan > 0 and read_panel.caption_pixels == 0, read_panel
    window_message(keyup, 27, forwarded=False)
    if not (int(command("trajectory-foreground")) & 1) and not switch_focus("focus"):
        return True
    control("hud-panel-hotkey 0")
    swap()
    actual = cursor_calls()
    assert actual == (5, initial_capture + 1), (version, actual, command("trajectory-foreground"))
    assert command("panel-window-hooked") == "false"
    window_message(keyup, hotkey, forwarded=True)
    window_panel_hidden()
    control("hud-unread 0 false true")
    next_gui_tick()
    assert cursor_calls() == (5, initial_capture + 1) and command("panel-window-hooked") == "false"
    assert read_history_pixels(command, present).cyan > 0
    # Returning the panel to HUD-follow mode and closing the HUD clears its open
    # state even without a hotkey hook. Explicitly enabled panels stay independent.
    control("hud-panel-settings -1")
    control("hud-off")
    swap()
    window_panel_hidden()
    assert command("hud-panel-insert false hidden") == "0"
    control("hud-on")
    next_gui_tick()
    window_panel_hidden()
    control("hud-unread 0 false false")
    control(f"hud-panel-hotkey {hotkey}")
    next_gui_tick()
    assert command("panel-window-hooked") == "true"
    released, captured = cursor_calls()
    window_message(keyup, hotkey, forwarded=True)
    next_gui_tick()
    assert cursor_calls() == (released + 1, captured)
    control("hud-panel-clear")
    control("hud-panel-record -1 0 2")
    control("hud-unread 0 false false")
    assert cursor_calls() == (released + 1, captured)
    if not switch_focus("focus"):
        return True
    next_gui_tick()
    released += 1
    captured += 1
    actual = cursor_calls()
    assert actual == (released, captured), (version, actual, released, captured)
    window_message(keyup, hotkey, forwarded=True)
    visible = read_history_pixels(command, present)
    assert visible.cyan > 0 and visible.caption_pixels > 0, (version, visible, cursor_calls())
    assert cursor_calls() == (released + 1, captured)
    if not (int(command("trajectory-foreground")) & 1) and not switch_focus("focus"):
        return True
    control("hud-panel-settings 0")
    next_gui_tick()
    actual = cursor_calls()
    assert actual == (released + 1, captured + 1), (version, actual, command("trajectory-foreground"))
    assert command("panel-window-hooked") == "false"
    window_panel_hidden()
    assert command("camera-off") == "ok"
    control("hud-panel-settings 1")
    swap()
    assert command("panel-window-hooked") == "true"
    assert cursor_calls() == (released + 1, captured + 1)
    if not (int(command("trajectory-foreground")) & 1) and not switch_focus("focus"):
        return True
    control("hud-panel-settings 0")
    swap()
    actual = cursor_calls()
    assert actual == (released + 1, captured + 2), (version, actual, command("trajectory-foreground"))
    assert command("camera-on") == "ok"
    stop_panel_window()
    print(version, "panel window messages, foreground, GUI ticks, cursor and WndProc restoration passed")
    return True


def check_tracked_association(version, version_id, command, control, present):
    control("tracked-activity 0", 3)
    control("tracked-turn 0", 3)
    if command("trajectory-graphics") != "true":
        print(version, "tracked association test requires an OpenGL 3.3 context")
        return False

    require_foreground = False

    def marker_frame():
        assert present("trajectory-frame")[0] == 0.5
        if require_foreground and (int(command("trajectory-foreground")) & 3) != 3:
            raise MovementFixtureFocusLost("the fixture window lost foreground activation")
        return json.loads(command("trajectory-pixels"))

    def after_phase6():
        time.sleep(0.06)
        marker_frame()
        return marker_frame()

    def activity_frame(relative_millis):
        time.sleep(0.06)
        millis = 0 if relative_millis is None else time.time_ns() // 1_000_000 + relative_millis
        control(f"tracked-activity {millis}")
        marker_frame()
        return marker_frame()

    control(f"start {version_id} false")
    control("tracked-turn -2", 1)
    assert command("trajectory-scene entity") == "ok"
    assert command("associated-close-view") == "ok"
    control("associated-marker 1")
    control("tracked-association 3", 1)
    empty = [0, 0]
    if command("trajectory-focus") != "true":
        assert (int(command("trajectory-foreground")) & 1) == 0
        control("hud-radar-policy 0 4242")
        control("tracked-association 6")
        control("secondary-config 75")
        assert activity_frame(0) == empty
        control("tracked-association 0")
        control("tracked-turn 0")
        initial = command("tracked-angles")
        assert after_phase6() == empty
        assert command("tracked-angles") == initial
        control("tracked-turn -1")
        control("stop")
        assert command("graphics-stop") == "ok"
        print(version, "tracked association background gate passed; foreground activation unavailable")
        return False

    require_foreground = True
    control("hud-radar-policy 0 41")
    marker_frame()  # Establish the swap context.
    peer = marker_frame()
    assert peer[0] > 0 and peer[1] == 0, peer
    assert command("radar-teams shared") == "ok"
    control("hud-radar-policy 18 41")
    assert marker_frame() == peer
    assert int(command("associated-cyan-pixels")) == 0
    assert command("gui-tick") == "ok"
    assert marker_frame() == empty
    assert int(command("associated-cyan-pixels")) > 0
    control("hud-radar-policy 0 41")
    assert command("radar-teams missing") == "ok"
    assert marker_frame() == peer
    normal_bottom = int(command("associated-bottom"))
    assert command("associated-crouch") == "ok"
    assert marker_frame() == peer and int(command("associated-bottom")) == normal_bottom
    assert command("gui-tick") == "ok"
    assert marker_frame()[0] > 0 and int(command("associated-bottom")) < normal_bottom
    assert command("associated-normal") == "ok"
    assert command("gui-tick") == "ok"
    assert marker_frame() == peer and int(command("associated-bottom")) == normal_bottom
    assert command("associated-eye-height 1.82") == "ok"
    assert marker_frame() == peer and int(command("associated-bottom")) == normal_bottom
    assert command("gui-tick") == "ok"
    assert marker_frame()[0] > 0 and int(command("associated-bottom")) > normal_bottom
    assert command("associated-eye-height 1.62") == "ok"
    assert command("gui-tick") == "ok"
    assert marker_frame() == peer and int(command("associated-bottom")) == normal_bottom
    assert command("trajectory-shift-target") == "ok"
    assert marker_frame() == peer  # The retained member keeps its previous position at this tick.
    assert command("gui-tick") == "ok"
    assert marker_frame() == empty
    assert command("trajectory-unshift-target") == "ok"
    assert marker_frame() == empty
    assert command("gui-tick") == "ok"
    assert marker_frame() == peer
    control("hud-radar-policy 0 42")
    other = marker_frame()
    assert other != peer
    control("hud-radar-policy 0 4242")
    assert marker_frame() == empty

    control("tracked-association 0")
    assert after_phase6() == peer
    control("tracked-association 4")
    assert after_phase6() == empty  # Snowball fails the held item gate.
    assert command("tracked-held SWORD") == "ok"
    assert after_phase6() == peer
    assert command("tracked-held AXE") == "ok"
    assert after_phase6() == empty
    control("tracked-association 5")
    assert after_phase6() == peer
    assert command("chat-open") == "ok"
    assert after_phase6() == empty
    assert command("chat-close") == "ok"
    assert marker_frame() == empty  # Chat cleared the previous publication.

    control("tracked-association 6")
    assert activity_frame(0) == empty  # The source module is disabled.
    control("secondary-config 75")
    assert activity_frame(0) == peer
    assert activity_frame(-1000) == empty
    assert activity_frame(10000) == empty
    assert activity_frame(0) == peer
    assert activity_frame(None) == empty
    control("tracked-association 7")
    assert command("tracked-block true") == "ok"
    assert activity_frame(0) == empty
    assert command("tracked-block false") == "ok"
    assert activity_frame(0) == peer
    control("secondary-config -1")

    control("tracked-association -1")
    assert command("tracked-held SNOWBALL") == "ok"
    control("trajectory-config 1")
    assert marker_frame() == empty
    assert command("gui-tick") == "ok"
    assert marker_frame() == peer
    control("tracked-association 1")
    assert after_phase6() == other
    control("tracked-association -1")
    assert marker_frame() == peer

    assert command("tracked-angles 15 40") == "ok"
    control("tracked-turn 1")
    initial = command("tracked-angles")
    after_phase6()
    assert command("tracked-angles") == initial  # Rotation requires the association selector.
    control("tracked-association 0")
    for _ in range(4):
        after_phase6()
        turned = command("tracked-angles")
        if turned != initial:
            break
    assert turned != initial
    control("tracked-turn -1")
    after_phase6()
    assert command("tracked-angles") == turned

    control("stop")
    assert marker_frame() == empty
    assert command("graphics-stop") == "ok"
    print(version, "tracked association publication, held item and activity gates, and priority passed WGL checks")
    return True


def check_view_override(version, version_id, command, control, swap):
    control(f"start {version_id} false")
    control("view-config 256 true", 1)
    control("view-distance 0 true true", 1)
    control("view-distance NaN true true", 1)
    if version_id:
        control("view-config 135 true", 4)
        control("view-distance 1.25 true true", 4)
        control("view-distance-off")
        control("view-config 0 false")
        control("stop")
        assert swap() == 0.5
        return True
    if command("trajectory-graphics") != "true" or command("trajectory-focus") != "true":
        print(version, "view override test requires a foreground WGL window")
        return False

    def state():
        return tuple(map(float, command("view-state").split()))

    def angles(frame="view-draw"):
        return tuple(map(float, command(frame).split()))

    def terrain():
        return tuple(int(bits, 16) for bits in command("view-terrain").split())

    def terrain_angles(yaw, pitch):
        yaw_low, pitch_low = struct.unpack("<2I", struct.pack("<2f", yaw, pitch))
        return (0xc024fedc00000000 | yaw_low, 0x4010123400000000 | pitch_low)

    def draw_distance(expected, rays):
        camera, unrelated, casts = command("view-distance-draw").split()
        assert math.isclose(float(camera), expected, abs_tol=0.0001), (camera, expected)
        assert float(unrelated) == -2 and int(casts) == rays, (unrelated, casts, rays)

    def check_distance(expected, rays):
        assert swap() == 0.5
        draw_distance(expected, rays)

    def check_transforms(distances, physical=None, display=None):
        def translate(x, y, z):
            return (0, 0, x, y, z)

        def rotate(angle, axis):
            return (1, angle, axis == "pitch", axis == "yaw", 0)

        expected = [translate(0, 0, -2)]
        if physical is not None:
            expected.extend((rotate(0, "pitch"), rotate(0, "yaw")))
        expected.extend(translate(0, 0, z) for z in distances)
        if physical is not None:
            expected.extend((rotate(0, "yaw"), rotate(0, "pitch")))
            for index, axis, offset in ((1, "pitch", 0), (0, "yaw", 180)):
                original = physical[index] + offset
                expected.append(rotate(original, axis))
                if display is not None:
                    expected.extend((rotate(-original, axis), rotate(display[index] + offset, axis)))
        expected.append(translate(0, -1.62, 0))
        actual = json.loads(command("view-transforms"))
        flattened = [value for transform in expected for value in transform]
        assert len(actual) == len(flattened), (actual, expected)
        assert all(math.isclose(a, b, abs_tol=0.0001) for a, b in zip(actual, flattened)), (actual, expected)

    def wheel(delta, forwarded):
        control(f"panel-window-message {0x20a} {delta}", int(forwarded))

    def check_marker(marker, before, after):
        actual = angles(f"view-marker {marker}")
        expected = (*before, *after)
        assert all(math.isclose(a, b, abs_tol=0.0001) for a, b in zip(actual, expected)), (actual, expected)
        assert json.loads(command("view-transforms")) == [0, 0, marker, marker, marker]

    def activate():
        for _ in range(5):
            assert swap() == 0.5
            if state()[0] == 1:
                return
        raise AssertionError(state())

    assert command("view-prepare") == "ok"
    assert command("panel-window-prepare") == "true"
    control("view-config 135 true")
    physical = (35, -10, 35, -10)
    assert state() == (2, 50, -5, 20, -15)
    initial_terrain = (0xc024fedcba987654, 0x4010123456789abc)
    assert terrain() == initial_terrain
    try:
        if command("view-key down") != "true":
            print(version, "view override fixture could not submit its test key")
            return False
        activate()
        assert terrain() == initial_terrain
        assert command("view-motion 40 80") == "true"
        display = angles()
        assert all(math.isclose(actual, wanted, abs_tol=0.0001)
                   for actual, wanted in zip(display, (41, 2))), display
        assert state() == (1, *physical)
        check_transforms((-4,), physical[:2], (41, 2))
        assert all(math.isclose(actual, wanted, abs_tol=0.0001)
                   for actual, wanted in zip(angles("view-camera-cache"), (41, 2)))
        check_marker(8, physical[:2], (41, 2))
        assert terrain() == terrain_angles(41, 2)
        check_distance(-4, 8)
        check_marker(-8, physical[:2], physical[:2])
        wheel(120, forwarded=True)
        control("view-distance 1.25 true true")
        check_distance(-5, 8)
        check_transforms((-4, 4, -5), physical[:2], (41, 2))
        control("view-distance 1.5 true true")
        assert command("view-ray-unavailable true") == "ok"
        check_distance(-5, 1)
        draw_distance(-5, 0)
        assert command("view-ray-unavailable false") == "ok"
        check_distance(-6, 8)
        control("view-distance 1.25 true true")
        assert command("view-native-z -3.9") == "ok"
        check_distance(-3.9, 8)
        check_transforms((-3.9,), physical[:2])
        assert terrain() == terrain_angles(41, 2)
        assert command("view-native-z -3.97") == "ok"
        check_distance(-5, 8)
        check_transforms((-3.97, 3.97, -5), physical[:2], (41, 2))
        assert command("view-native-z -4") == "ok"
        assert command("view-debug true") == "ok"
        check_distance(-5, 8)
        check_transforms((-4, 4, -5))
        assert command("view-debug false") == "ok"
        wheel(60, forwarded=True)
        wheel(60, forwarded=True)
        wheel(-119, forwarded=True)
        check_distance(-5, 8)
        wheel(120, forwarded=False)
        check_distance(-4.5, 8)
        wheel(-240, forwarded=False)
        check_distance(-5.5, 8)

        assert command("view-blocked true") == "ok"
        assert command("view-native-z -2.33836") == "ok"
        control("view-distance 1.25 true false")
        check_distance(-2.50354, 16)
        control("view-distance 1.25 false true")
        wheel(120, forwarded=True)
        check_distance(-5.5, 8)
        assert command("view-blocked false") == "ok"
        assert command("view-native-z -4") == "ok"
        control("view-distance-off")
        check_distance(-4, 8)
        control("view-distance 1.25 true true")
        check_distance(-5, 8)

        assert command("view-sensitivity 0.25") == "ok"
        assert swap() == 0.5
        assert command("view-motion 40 0") == "true"
        retained_yaw, retained_pitch = angles()
        assert math.isclose(retained_yaw, 47, abs_tol=0.0001) and retained_pitch == 2, (retained_yaw, retained_pitch)
        assert command("gui-tick") == "ok"
        assert swap() == 0.5
        assert angles() == (retained_yaw, retained_pitch)
        assert command("view-sensitivity 0") == "ok"
        assert command("view-motion 40 0") == "true"
        refreshed_yaw, refreshed_pitch = angles()
        assert math.isclose(refreshed_yaw, 47.384, abs_tol=0.0001) and refreshed_pitch == 2, (refreshed_yaw, refreshed_pitch)
        assert command("view-sensitivity 0.5") == "ok"
        assert command("gui-tick") == "ok"
        assert swap() == 0.5
        assert angles() == (refreshed_yaw, refreshed_pitch)

        assert command("view-motion 0 2000") == "true"
        display = angles("view-draw-without-end")
        assert display[1] == 90
        assert state() == (1, *physical)
        assert swap() == 0.5
        assert state() == (1, *physical)

        assert command("chat-open") == "ok"
        assert swap() == 0.5
        assert state() == (2, *physical)
        assert tuple(map(float, command("view-cache").split())) == physical[:2]
        assert terrain() == terrain_angles(*physical[:2])
        assert command("chat-close") == "ok"
        activate()
        wheel(-120, forwarded=False)
        check_distance(-5.5, 8)
        assert command("view-key up") == "true"
        assert swap() == 0.5
        assert state() == (2, *physical)
        check_distance(-4, 0)

        assert command("view-key down") == "true"
        activate()
        check_distance(-5, 8)
        angles("view-draw-without-end")
        assert command("view-replace") == "ok"
        assert swap() == 0.5
        assert tuple(map(float, command("view-old-state").split())) == (2, *physical)
        assert state() == (1, 70, 10, 60, 0)
        assert angles() == (65, 5)
        physical = (65, 5, 65, 5)
        assert command("view-motion 40 80") == "true"
        display = angles()
        assert display != physical[:2] and terrain() == terrain_angles(*display)
        control("view-config 0 false")
        assert swap() == 0.5
        assert state() == (0, *physical)
        assert terrain() == terrain_angles(*display)
        check_distance(-4, 0)
        control("view-config 135 true")
        activate()
        check_distance(-5, 8)
        control("stop")
        assert swap() == 0.5
        assert state() == (0, *physical)
        check_distance(-4, 0)
        check_marker(8, physical[:2], physical[:2])
    finally:
        command("view-key up")
    assert command("graphics-stop") == "ok"
    print(version, "view activation, terrain cache bits, camera distance, wheel and release passed WGL checks")
    return True


def check_secondary_association(version, version_id, command, control, present):
    if command("trajectory-graphics") != "true":
        print(version, "Secondary association requires an OpenGL 3.3 WGL context.")
        return False
    calls = 0

    def texture(target=0x0DE1):
        nonlocal calls
        calls += 1
        assert int(command(f"secondary-texture {target}")) == calls

    def tick():
        assert command("gui-tick") == "ok"

    def marker():
        assert present("trajectory-frame") == (0.5, 0, 0)
        return json.loads(command("trajectory-pixels"))

    def events(pump=False):
        fields = json.loads(command("secondary-window-events pump" if pump else "secondary-window-events"))
        assert len(fields) % 5 == 0, fields
        return [fields[index:index + 5] for index in range(0, len(fields), 5)]

    def check_message(event, message, signed_payload=None):
        actual_message, buttons, lparam, cursor, _ = event
        assert (actual_message, buttons) == (message, 1), event
        if signed_payload is None:
            assert lparam & 0xffffffff == cursor, event
        else:
            expected = cursor - (1 << 32) if signed_payload and cursor >= (1 << 31) else cursor
            assert lparam == expected, event

    def begin_press(delay=0):
        control("secondary-config -1")
        assert marker() == empty
        previous = events(pump=True)
        assert not previous or len(previous) == 2 and previous[-1][0] == 0x202, previous
        assert command(f"secondary-window-reset {delay}") == "ok"
        control("secondary-window-actions 1")
        control("secondary-config 75")
        # The press is produced by the module's texture callback. Under a
        # loaded suite the callback can be scheduled a few frames late, so
        # keep pumping ticks and textures until the bounded deadline.
        deadline = time.monotonic() + 3.0
        while True:
            tick()
            texture()
            recorded = events()
            if recorded:
                assert len(recorded) == 1, recorded
                check_message(recorded[0], 0x201, signed_payload=True)
                return recorded[0]
            assert events(pump=True) == []
            marker()
            assert events() == []
            if time.monotonic() >= deadline:
                raise AssertionError((
                    version, "No synchronous left button press arrived during the texture callback",
                    command("trajectory-foreground"), marker(), events(pump=True)))

    def check_release(down, scheduled=False):
        received = events(pump=True)
        assert len(received) == 2 and received[0] == down, received
        check_message(received[1], 0x202, signed_payload=False if scheduled else None)
        if scheduled:
            assert received[1][4] - down[4] >= 58_000, received
        return received

    control("secondary-window-actions 1", 3)
    control(f"start {version_id} false")
    control("secondary-window-actions 2", 1)
    assert command("panel-window-prepare") == "true"
    assert command("secondary-window-reset 0") == "ok"
    assert command("trajectory-scene entity") == "ok"
    assert command("associated-close-view") == "ok"
    if version_id:
        assert command("secondary-steady-eye") == "ok"
    assert command("secondary-crosshair true") == "ok"
    control("associated-marker 1")
    control("secondary-config 101", 1)
    control("secondary-config 75")
    control("hud-radar-policy 0 4242")
    control("secondary-window-actions 1")
    empty = [0, 0]
    marker()
    assert (int(command("trajectory-foreground")) & 1) == 0
    for _ in range(3):
        tick()
        texture()
        assert marker() == empty
    assert events(pump=True) == []
    control("stop")
    assert marker() == empty
    assert events(pump=True) == []
    if command("trajectory-focus") != "true":
        assert command("graphics-stop") == "ok"
        print(version, "Background interaction gate passed. Windows did not grant foreground for the click lifecycle.")
        return True

    control(f"start {version_id} false")
    control("associated-marker 1")
    control("secondary-config 75")
    control("hud-radar-policy 0 41")
    marker()
    peer = marker()
    assert peer[0] > 0 and peer[1] == 0, peer
    control("hud-radar-policy 0 4242")

    tick()
    texture(0x8513)
    texture()
    assert marker() == empty  # First qualifying phase updates the warm-up counter.
    tick()
    assert command("secondary-cooldown 20") == "ok"
    texture()
    tick()
    assert command("secondary-look -1") == "ok"
    texture()  # Duplicate bind in this frame cannot invalidate the publication.
    assert marker() == peer
    texture()
    assert marker() == peer  # The first new phase after accepting a target preserves the slot.
    tick()
    assert command("secondary-cooldown 100") == "ok"
    texture()
    assert marker() == empty

    assert command("secondary-look 1") == "ok"
    texture()
    assert marker() == empty  # The unchanged GUI tick cannot publish again.
    tick()
    assert command("secondary-cooldown 20") == "ok"
    texture()
    assert marker() == empty
    tick()
    assert command("secondary-cooldown 100") == "ok"
    texture()
    assert marker() == peer

    if version_id:
        assert command("secondary-crosshair false") == "ok"
        tick()
        texture()
        assert marker() == peer
        tick()
        texture()
        assert marker() == empty
        assert command("secondary-crosshair true") == "ok"
    tick()
    texture()
    assert marker() == peer
    assert events(pump=True) == []

    down = begin_press(delay=180)
    assert marker() == peer
    early = events()
    if len(early) > 1:
        check_release(down, scheduled=True)
    time.sleep(0.17)
    marker()
    check_release(down, scheduled=True)

    down = begin_press()
    control("secondary-window-actions 0")
    assert events() == [down]
    assert marker() == peer
    released = check_release(down)
    time.sleep(0.17)
    marker()
    assert events(pump=True) == released

    down = begin_press()
    control("secondary-config -1")
    assert marker() == empty
    released = check_release(down)
    time.sleep(0.17)
    marker()
    assert events(pump=True) == released

    down = begin_press()
    if command("panel-window-away") == "true":
        marker()
        released = check_release(down)
        for _ in range(2):
            tick()
            texture()
            marker()
        time.sleep(0.17)
        assert marker() == empty
        assert events(pump=True) == released
        regained = command("panel-window-focus") == "true"
    else:
        control("secondary-window-actions 0")
        marker()
        check_release(down)
        regained = int(command("trajectory-foreground")) & 1

    down = begin_press() if regained else None
    control("stop")
    assert marker() == empty
    if down is not None:
        check_release(down)
    texture()
    assert command("graphics-stop") == "ok"
    print(version, "Background input, read-only association, click ordering and release cleanup passed WGL checks.")
    return True


def check_blocking_axe(version, version_id, command, control, present):
    control("blocking-axe-config 1", 3)
    control(f"start {version_id} false")
    control("blocking-axe-config -2", 1)
    control("blocking-axe-config 1")
    if command("trajectory-graphics") != "true" or command("trajectory-focus") != "true":
        print(version, "blocking axe test requires a foreground OpenGL 3.3 context")
        control("stop")
        assert command("graphics-stop") == "ok"
        return False

    assert command("trajectory-scene entity") == "ok"
    assert command("radar-view -90 -90 0.5") == "ok"
    assert command("blocking-axe-slot 7") == "ok"
    assert command("inventory-slot 2 AXE") == "ok"
    assert command("inventory-slot 5 AXE") == "ok"
    assert command("inventory-slot 7 SWORD") == "ok"
    assert command("inventory-slot 9 AXE") == "ok"
    calls = 0

    def frame():
        assert present("trajectory-frame-no-clear") == (0.5, 0, 0)

    def target(blocking):
        assert command(f"blocking-axe-target {str(blocking).lower()}") == "ok"

    def texture(target=0x0DE1):
        nonlocal calls
        calls += 1
        assert int(command(f"secondary-texture {target}")) == calls

    def advance():
        assert command("gui-tick") == "ok"

    def slot(expected):
        actual = int(command("blocking-axe-slot"))
        assert actual == expected, (version, actual, expected)

    def phase(expected):
        frame()
        advance()
        assert command("hud-depth-clear") == "ok"
        texture()
        slot(expected)

    target(True)
    frame()
    texture()  # No new GUI tick.
    slot(7)
    frame()
    advance()
    texture(0x8513)
    slot(7)
    texture()
    slot(2)  # First usable axe in the hotbar.
    target(False)
    advance()
    texture()
    slot(2)  # Only the first matching texture bind per swap runs phase 1.
    frame()
    texture()
    slot(7)
    target(True)
    frame()
    texture()
    slot(7)  # A new swap with the same GUI tick cannot apply the change.
    phase(2)

    assert command("inventory-slot 2 EMPTY") == "ok"
    assert command("inventory-slot 5 EMPTY") == "ok"
    assert command("blocking-axe-slot 6") == "ok"
    phase(6)  # An axe outside the hotbar has no effect.
    assert command("inventory-slot 5 AXE") == "ok"
    phase(5)
    target(False)
    phase(7)  # The empty-hotbar pass retained the originally saved slot.

    target(True)
    phase(5)
    assert command("chat-other") == "ok"
    target(False)
    phase(5)
    assert command("chat-close") == "ok"
    phase(7)

    target(True)
    phase(5)
    control("blocking-axe-config 0")
    target(False)
    phase(5)  # Disabling discards the saved slot without writing it.
    control("blocking-axe-config 1")
    phase(5)
    target(True)
    assert command("blocking-axe-slot 7") == "ok"
    phase(5)
    assert command("panel-settings-off") == "ok"
    texture()  # The previous phase consumed this frame's binding.
    slot(5)
    # A swap reports NaN while the synthetic host settings object is absent.
    assert math.isnan(present("trajectory-frame-no-clear")[0])
    advance()
    assert command("hud-depth-clear") == "ok"
    texture()
    slot(5)
    assert command("panel-settings-on") == "ok"
    target(False)
    phase(5)

    control("blocking-axe-config -1")
    control("stop")
    frame()
    assert command("graphics-stop") == "ok"
    print(version, "blocking axe selected and restored hotbar slots through phase 1")
    return True


def check_module39(version, version_id, command, control, present):
    hotkey = 0x77
    forward = ord("W")
    control(f"module39-config {hotkey}", 3)
    control(f"start {version_id} false")
    control("module39-config 256", 1)
    control(f"module39-config {hotkey} 10")
    control("blocking-axe-config 1")
    if command("trajectory-graphics") != "true":
        control("stop")
        assert command("graphics-stop") == "ok"
        print(version, "module #39 requires an OpenGL 3.3 context")
        return False
    assert command("panel-window-prepare") == "true"
    focused = command("trajectory-focus") == "true"
    assert command("module39-scene") == "ok"
    calls = 0

    def key(vk, down=True, forwarded=True, repeated=False):
        control(f"panel-window-message {0x100 if down else 0x101} {vk} {str(repeated).lower()}",
                int(forwarded))

    def frame():
        assert present("trajectory-frame-no-clear") == (0.5, 0, 0)

    def phase():
        nonlocal calls
        frame()
        assert command("gui-tick") == "ok"
        calls += 1
        assert int(command("secondary-texture 3553")) == calls

    def finish():
        control("module39-config -1")
        control("blocking-axe-config -1")
        control("stop")
        frame()
        assert command("panel-window-hooked") == "false"
        assert command("graphics-stop") == "ok"

    frame()
    phase()
    assert command("panel-window-hooked") == "true"
    if not focused:
        key(hotkey)
        phase()
        phase()
        key(forward)
        assert command("module39-use") == "0 0"
        assert command("blocking-axe-slot") == "7"
        finish()
        print(version, "module #39 inactive-window checks passed. Windows denied foreground activation")
        return False

    key(hotkey, repeated=True)
    phase()
    phase()
    key(forward)
    assert command("module39-use") == "0 0"

    assert command("chat-other") == "ok"
    key(hotkey)
    phase()
    assert command("chat-close") == "ok"
    phase()
    phase()
    key(forward)
    assert command("module39-use") == "0 0"

    if command("panel-window-away") == "true":
        key(hotkey)
        phase()
        if command("trajectory-focus") != "true":
            finish()
            print(version, "module #39 window checks skipped because Windows denied foreground reacquisition")
            return False
        phase()
        phase()
        key(forward)
        assert command("module39-use") == "0 0"

    key(hotkey)
    phase()
    assert command("blocking-axe-target true") == "ok"
    phase()
    assert command("blocking-axe-slot") == "7"
    key(forward, forwarded=False)
    key(forward, down=False)
    phase()
    assert command("blocking-axe-slot") == "7"
    assert command("module39-use") == "1 1"
    time.sleep(0.06)
    frame()
    assert command("module39-use") == "0 1"
    key(forward, forwarded=False)

    key(hotkey)
    phase()
    assert command("blocking-axe-slot") == "7"
    key(forward)
    assert command("radar-view -90 -90 0.25") == "ok"
    phase()
    slot = command("blocking-axe-slot")
    assert slot == "2", (version, slot)

    finish()
    print(version, "module #39 activation, movement, use release and axe interlock passed WGL checks")
    return True


def check_blocking_axe_buckets(version, version_id, command, control, present):
    control("blocking-axe-buckets-config 1 11", 3)
    control(f"start {version_id} false")
    control("blocking-axe-buckets-config -2 11", 1)
    control("blocking-axe-buckets-config 1 11")
    control("blocking-axe-config 1")
    if command("trajectory-graphics") != "true":
        control("stop")
        assert command("graphics-stop") == "ok"
        print(version, "bucket test requires an OpenGL 3.3 context")
        return False
    assert command("panel-window-prepare") == "true"
    focused = command("trajectory-focus") == "true"
    texture_count = 0

    def frame():
        assert present("trajectory-frame-no-clear") == (0.5, 0, 0)

    def phase():
        nonlocal texture_count
        frame()
        assert command("gui-tick") == "ok"
        assert command("hud-depth-clear") == "ok"
        texture_count += 1
        assert int(command("secondary-texture 3553")) == texture_count

    def counts():
        return tuple(map(int, command("blocking-axe-buckets-mouse").split()))

    def finish():
        control("blocking-axe-buckets-config -1 0")
        control("blocking-axe-config -1")
        control("stop")
        frame()
        assert command("graphics-stop") == "ok"

    assert command("blocking-axe-buckets-scene water") == "ok"
    assert command("blocking-axe-target true") == "ok"
    before = counts()
    frame()
    phase()
    if not focused:
        assert command("blocking-axe-slot") == "7"
        frame()
        assert counts() == before
        finish()
        print(version, "bucket inactive-window checks passed. Windows denied foreground activation")
        return False

    assert command("blocking-axe-slot") == "5"
    time.sleep(0.35)
    if not (int(command("trajectory-foreground")) & 1) and command("trajectory-focus") != "true":
        finish()
        print(version, "water slot was selected; Windows denied foreground before the queued click")
        return False
    frame()
    actual = counts()
    assert actual == tuple(value + 2 for value in before), (version, before, actual, command("trajectory-foreground"))
    assert command("blocking-axe-slot") == "7"
    phase()
    assert command("blocking-axe-slot") == "7"

    control("blocking-axe-buckets-config 2 11")
    assert command("blocking-axe-buckets-scene lava") == "ok"
    assert command("blocking-axe-target true") == "ok"
    before = counts()
    phase()
    assert command("blocking-axe-slot") == "7"
    time.sleep(0.3)
    if not (int(command("trajectory-foreground")) & 1) and command("trajectory-focus") != "true":
        finish()
        print(version, "the lava plan reached dispatch; Windows denied foreground before the queued click")
        return False
    frame()
    actual = counts()
    assert actual == tuple(value + 2 for value in before), (version, before, actual, command("trajectory-foreground"))
    phase()
    assert command("blocking-axe-slot") == "7"

    control("blocking-axe-buckets-config -1 0")
    phase()
    assert command("blocking-axe-slot") == "2"
    finish()
    print(version, "water slot restore, lava click pair and axe priority passed WGL checks")
    return True


def check_blocking_axe_selection(version, version_id, command, control, present):
    control("blocking-axe-selection-config 1 2", 3)
    control(f"start {version_id} false")
    control("blocking-axe-selection-config -2 2", 1)
    control("blocking-axe-selection-config 1 2")
    if command("trajectory-graphics") != "true":
        control("stop")
        assert command("graphics-stop") == "ok"
        print(version, "weapon and tool selection requires an OpenGL 3.3 context")
        return False
    assert command("panel-window-prepare") == "true"
    focused = command("trajectory-focus") == "true"
    textures = 0

    def frame():
        assert present("trajectory-frame-no-clear") == (0.5, 0, 0)

    def phase(slot):
        nonlocal textures
        frame()
        assert command("gui-tick") == "ok"
        assert command("hud-depth-clear") == "ok"
        textures += 1
        assert int(command("secondary-texture 3553")) == textures
        actual = command("blocking-axe-slot")
        assert actual == str(slot), (version, textures, actual, slot)

    def attack(pressed):
        control(f"panel-window-message {0x201 if pressed else 0x202} {int(pressed)}", 1)

    def finish():
        control("blocking-axe-selection-config -1 0")
        control("stop")
        frame()
        assert command("panel-window-hooked") == "false"
        assert command("graphics-stop") == "ok"

    assert command("blocking-axe-selection-scene weapon") == "ok"
    frame()
    phase(7)
    attack(True)
    phase(2 if focused else 7)
    if not focused:
        finish()
        print(version, "selection inactive-window checks passed. Windows denied foreground activation")
        return False
    assert command("blocking-axe-slot 7") == "ok"
    phase(7)
    attack(True)
    attack(False)
    phase(7)

    control("blocking-axe-selection-config 6 2")
    assert command("blocking-axe-selection-scene tool") == "ok"
    assert command("blocking-axe-selection-mining true false") == "ok"
    phase(7)
    phase(7)
    assert command("blocking-axe-selection-mining true true") == "ok"
    phase(7)
    phase(3)
    assert command("blocking-axe-selection-mining false true") == "ok"
    phase(3)
    assert command("blocking-axe-slot 7") == "ok"
    assert command("blocking-axe-selection-mining true true") == "ok"
    phase(7)
    phase(3)

    finish()
    print(version, "weapon press latch, first-slot tie and tool mining threshold passed WGL checks")
    return True


def check_blocking_axe_hold(version, version_id, command, control, present):
    control("blocking-axe-hold-config 1 150", 3)
    control(f"start {version_id} false")
    control("blocking-axe-hold-config -2 150", 1)
    control("blocking-axe-hold-config 1 150")
    if command("trajectory-graphics") != "true":
        control("stop")
        assert command("graphics-stop") == "ok"
        print(version, "right-button hold requires an OpenGL 3.3 context")
        return False
    assert command("panel-window-prepare") == "true"
    focused = command("trajectory-focus") == "true"
    textures = 0

    def frame():
        assert present("trajectory-frame-no-clear") == (0.5, 0, 0)

    def counts():
        return tuple(map(int, command("blocking-axe-buckets-mouse").split()))

    def check_post(action, expected=(0, 0)):
        before = counts()
        action()
        assert counts() == before, (version, textures, "received right-button messages before pumping")
        queued = int(command("blocking-axe-hold-pump"))
        assert queued == sum(expected), (version, textures, queued, expected)
        received = tuple(after - previous for after, previous in zip(counts(), before))
        assert received == expected, (version, textures, received, expected)

    def tick():
        nonlocal textures
        frame()
        assert command("gui-tick") == "ok"
        textures += 1
        assert int(command("secondary-texture 3553")) == textures

    def phase(expected=(0, 0)):
        check_post(tick, expected)

    def state(age, last_attack, yaw=15, held=True):
        assert command(f"blocking-axe-hold-state {age} {last_attack} {yaw} {str(held).lower()}") == "ok"

    def finish(held=False):
        control("module39-config -1")
        if held:
            check_post(lambda: control("stop"), (0, 1))
        else:
            control("blocking-axe-hold-config -1 0")
            control("stop")
        frame()
        assert command("panel-window-hooked") == "false"
        assert command("graphics-stop") == "ok"

    assert command("blocking-axe-hold-scene") == "ok"
    state(42, 41, held=False)
    phase()
    state(42, 41, yaw=14.75)
    phase()
    state(42, 41)
    phase((1, 0) if focused else (0, 0))
    if not focused:
        finish()
        print(version, "right-button hold inactive-window checks passed. Windows denied foreground activation")
        return False

    for age in (43, 44):
        state(age, 41)
        phase()
    state(45, 41)
    phase((0, 1))
    phase()

    state(50, 49)
    phase((1, 0))
    assert command("chat-other") == "ok"
    phase((0, 1))
    phase()
    assert command("chat-close") == "ok"
    state(52, 49)
    phase((1, 0))
    state(55, 49)
    phase((0, 1))

    state(60, 59)
    phase((1, 0))
    check_post(lambda: control("blocking-axe-hold-config -1 0"), (0, 1))
    control("blocking-axe-hold-config 1 150")

    state(70, 69)
    phase((1, 0))
    hotkey = 0x77
    control(f"module39-config {hotkey}")
    control(f"panel-window-message {0x100} {hotkey}", 1)
    phase()
    assert command("blocking-axe-slot") == "5"
    # Preserve the sword gate before testing the interlock at the next stage-one entry.
    assert command("blocking-axe-slot 7") == "ok"
    phase((0, 1))
    control("module39-config -1")
    state(80, 79)
    phase((1, 0))
    finish(held=True)
    print(version, "async right-button hold, timeout, screen, disable, #39 interlock and stop passed WGL checks")
    return True


def check_mushroom_stew(version, version_id, command, control, present):
    hotkey = 0x78
    config = f"1 {hotkey} 20 0"
    control(f"mushroom-stew-config 3 {config}", 3)
    control(f"start {version_id} false")
    control(f"mushroom-stew-config -2 {config}", 1)
    control(f"mushroom-stew-config 3 {config}")
    if command("trajectory-graphics") != "true":
        control("stop")
        assert command("graphics-stop") == "ok"
        print(version, "mushroom stew requires an OpenGL 3.3 context")
        return False

    def frame():
        assert present("trajectory-frame-no-clear") == (0.5, 0, 0)

    def mouse():
        return tuple(map(int, command("blocking-axe-buckets-mouse").split()))

    def drop():
        return tuple(map(int, command("mushroom-stew-drop").split()))

    def slot():
        return int(command("blocking-axe-slot"))

    def phase(expected_texture_count):
        frame()
        assert command("gui-tick") == "ok"
        assert int(command("secondary-texture 3553")) == expected_texture_count

    def wait_for_restore(before, expected_drop_count):
        # Each step is frame-driven; a loaded full-suite run can keep a single
        # frame busy for hundreds of milliseconds, so allow more than the
        # nominal 25-75 ms native intervals.
        deadline = time.monotonic() + 5.0
        while True:
            frame()
            right = tuple(now - old for now, old in zip(mouse(), before))
            drop_state = drop()
            selected = slot()
            state = (version, right, drop_state, selected)
            assert right in ((0, 0), (1, 0), (1, 1)), state
            assert drop_state in ((0, 5), (0, expected_drop_count)), state
            assert selected in (3, 4), state
            if drop_state[1] > 5:
                assert right == (1, 1), state
            if selected == 4:
                assert right == (1, 1) and drop_state == (0, expected_drop_count), state
                return
            assert time.monotonic() < deadline, state

    try:
        assert command("panel-window-prepare") == "true"
        if command("trajectory-focus") != "true":
            print(version, "Windows denied foreground activation for the mushroom stew fixture")
            return False

        assert command("mushroom-stew-scene") == "ok"
        frame()
        phase(1)
        assert command("panel-window-hooked") == "true"
        before = mouse()
        assert slot() == 7 and drop() == (0, 5)
        assert int(command(f"panel-window-message {0x100} {hotkey}")) in (0, 1)
        phase(2)
        assert slot() == 3, (version, "first valid stew slot")
        assert mouse() == before and drop() == (0, 5)
        assert int(command(f"panel-window-message {0x101} {hotkey}")) in (0, 1)

        wait_for_restore(before, 6)
        phase(3)
        frame()
        assert mouse() == tuple(count + 1 for count in before)
        assert slot() == 4 and drop() == (0, 6)

        control("mushroom-stew-config -1 0 0 0 0")
        assert command("mushroom-stew-scene") == "ok"
        control("mushroom-stew-config 1 0 0 10 0")
        before = mouse()
        assert command("mushroom-stew-health 10 20") == "ok"
        phase(4)
        assert slot() == 7, (version, "health equals the configured threshold")
        assert command("mushroom-stew-health 9 9") == "ok"
        phase(5)
        assert slot() == 7, (version, "health equals maximum health")
        assert command("mushroom-stew-health 9 20") == "ok"
        assert command("blocking-axe-slot 9") == "ok"
        phase(6)
        assert slot() == 9 and mouse() == before, (version, "selected slot is outside the hotbar")

        assert command("blocking-axe-slot 7") == "ok"
        phase(7)
        assert slot() == 3 and mouse() == before, (version, "health below both limits")
        wait_for_restore(before, 5)
        phase(8)
        frame()
        assert slot() == 4 and drop() == (0, 5)
        assert mouse() == tuple(count + 1 for count in before), (version, "same health fired again")
    finally:
        control("mushroom-stew-config -1 0 0 0 0")
        control("stop")
        frame()
        assert command("panel-window-hooked") == "false"
        assert command("graphics-stop") == "ok"
    print(version, "mushroom stew manual and automatic gates, window use, drop and weapon restore passed WGL checks")
    return True


def check_offhand_totem(version, version_id, command, control, present):
    settings = "3 10 0"
    control(f"offhand-totem-config {settings}", 3)
    control(f"start {version_id} false")
    control("offhand-totem-config -2 10 0", 1)
    control(f"offhand-totem-config {settings}")
    if command("trajectory-graphics") != "true":
        control("stop")
        assert command("graphics-stop") == "ok"
        print(version, "offhand totem requires an OpenGL 3.3 context")
        return False

    def state():
        return tuple(map(int, command("offhand-totem-state").split()))

    def frame(settings_available=True):
        gamma, pixels, notices = present("trajectory-frame-no-clear")
        assert gamma == 0.5 if settings_available else math.isnan(gamma)
        assert (pixels, notices) == (0, 0)

    def phase(advance=True, mask=0x100, settings_available=True):
        if advance:
            assert command("gui-tick") == "ok"
        assert command(f"offhand-totem-clear {mask}") == "ok"
        frame(settings_available)

    try:
        assert command("offhand-totem-scene") == "ok"
        assert command("offhand-totem-health 10 20") == "ok"
        assert command("offhand-totem-effects true true") == "ok"
        frame()
        initial = (0, -1, 836, 0, 0)
        assert state() == initial
        if version == "1.8.9":
            phase()
            assert state() == initial
            print(version, "offhand totem API and legacy phase gate passed WGL checks")
            return True

        assert command("gui-tick") == "ok"
        assert int(command("secondary-texture 3553")) == 1
        assert state() == initial
        phase(advance=False, mask=0x4100)
        assert state() == initial

        phase(advance=False)
        assert state() == (0, -1, 836, 1, 1)
        phase(advance=False)
        assert state() == (0, -1, 836, 1, 1), "same GUI tick was sampled twice"
        for tick in range(2, 20):
            phase()
            assert state() == (0, -1, 836, tick, tick), (version, tick, state())
        phase()
        assert state() == (1, 4, 1215, 20, 20), "first menu totem was not swapped into the offhand"

        for reference in ("player", "world", "settings"):
            assert command(f"offhand-totem-reference {reference} false") == "ok"
            try:
                phase(settings_available=reference != "settings")
                assert state() == (1, 4, 1215, 20, 20), reference
            finally:
                assert command(f"offhand-totem-reference {reference} true") == "ok"
            phase(advance=False)
            assert state() == (1, 4, 1215, 20, 20), (reference, "same GUI count")

        assert command("offhand-totem-effects false true") == "ok"
        assert command("position-trail-timers 300 0 0") == "ok"
        phase()
        assert state() == (1, 4, 1215, 21, 20), "already equipped totem or effect short-circuit"
        assert command("offhand-totem-health 11 11.5") == "ok"
        phase()
        assert state() == (1, 4, 1215, 21, 20), "restored below the recovery threshold"
        assert command("offhand-totem-health 11.5 11.5") == "ok"
        assert command("position-trail-timers 1 0 0") == "ok"
        phase()
        assert state() == (2, 4, 836, 21, 20), "restore slot or maximum-health cap"

        control("offhand-totem-config -1 0 0")
        assert command("offhand-totem-health 10 20") == "ok"
        assert command("offhand-totem-effects true true") == "ok"
        phase()
        assert state() == (2, 4, 836, 21, 20), "disabled module sampled the scene"
        control(f"offhand-totem-config {settings}")
        phase(advance=False)
        assert state() == (2, 4, 836, 21, 20), "disabled interval did not consume the GUI tick"

        assert command("offhand-totem-empty-after-swap") == "ok"
        phase()
        assert state() == (3, 4, 1215, 22, 21), "effect count lost on disable"
        assert command("offhand-totem-health 20 20") == "ok"
        phase()
        assert state() == (3, 4, 1215, 22, 21), "saved a stack emptied by the swap"
    finally:
        control("stop")
        frame()
        assert command("graphics-stop") == "ok"
    print(version, "offhand totem depth phase, reference gates, effect count and menu SWAP passed WGL checks")
    return True


def check_trail_outline_resolution(version, command, frame, next_tick):
    small = "18.25 32.5" if version == "1.8.9" else "18 32"
    assert command(f"world-outline-size {small}") == "ok"
    next_tick()
    wide = frame("trajectory-frame")
    if wide is not None:
        assert wide[0] == 0 and wide[1] > 0, wide
    clipped = frame("trajectory-frame-subviewport")
    if clipped is not None:
        assert clipped[0] == 0 and clipped[1] < wide[1], (wide, clipped)
        assert int(command("trajectory-viewport-pixels")) == 0
    # The new offset is below half a physical texel on both axes with nearest filtering.
    assert command("world-outline-size 512 512") == "ok"
    cached = frame("trajectory-frame")
    assert cached is None or cached == wide, (wide, cached)
    next_tick()
    narrow = frame("trajectory-frame")
    assert narrow is None or narrow == [0, 0], (wide, narrow)
    assert command("world-outline-size 0 0") == "ok"
    next_tick()
    fallback = frame("trajectory-frame")
    if fallback is not None:
        assert fallback[1] > 0, fallback
    assert command("world-outline-size 512 512") == "ok"
    cached_fallback = frame("trajectory-frame")
    assert cached_fallback is None or cached_fallback == fallback, (fallback, cached_fallback)
    defaults = "319.25 239.5" if version == "1.8.9" else "0 0"
    assert command(f"world-outline-size {defaults}") == "ok"
    next_tick()


def check_reach_history(version, command, control, present, texture, next_tick):
    focused = command("trajectory-focus") == "true"
    check_glyph_depth = focused and command("graphics-compute") == "true"

    def frame(kind="trajectory-frame"):
        nonlocal focused
        assert present(kind) == (0.5, 0, 0)
        focused = focused and int(command("trajectory-foreground")) == 3
        if not focused:
            return None
        pixels = json.loads(command("trajectory-pixels"))
        assert min(pixels) >= 0, pixels
        return pixels

    def expect_empty(kind="trajectory-frame"):
        pixels = frame(kind)
        assert pixels is None or pixels == [0, 0], pixels

    def expect_name_reads(expected):
        count = int(command("reach-history-name-reads"))
        assert count == expected, (count, expected)

    def label_pixels():
        return json.loads(command("player-tags-pixels"))[1]

    def label_with_depth_never():
        return None if frame("trajectory-frame-depth-never") is None else label_pixels()

    control("reach-config true 6 6")
    control("reach-history-config 4 1 false")
    assert command("position-trail-scene") == "ok"
    assert command("position-trail-peer") == "ok"
    if check_glyph_depth:
        assert command("drops-add-depth-sample") == "ok"
    next_tick()
    expect_empty()  # The world pass collects the peer for the first texture phase.
    expect_name_reads(0)
    texture()
    expect_name_reads(1)
    expect_empty()

    assert command("reach-history-move 1.1 -3.25") == "ok"
    texture()
    expect_name_reads(1)  # A repeated texture bind on the same tick adds no sample.
    expect_empty()
    next_tick()
    expect_empty()
    texture(0x8513)
    expect_name_reads(1)  # A cube-map bind leaves the texture phase pending.
    expect_empty()
    if check_glyph_depth:
        control("drops-config 1 0 0 false 1 1 2")
    texture()
    expect_name_reads(2)
    direct = frame()
    assert direct is None or (direct[0] > 0 and direct[1] == 0), direct
    if check_glyph_depth:
        control("drops-config 0 0 0 false 1 1 2")  # Keep the published glyph and remove the box.
    expect_empty("trajectory-frame-reverse-blend")
    expect_empty("trajectory-frame-no-clear")

    assert command("chat-other") == "ok"
    expect_empty()
    normal_label = None
    if check_glyph_depth and focused:
        normal_label = label_pixels()
        assert normal_label > 0, (version, normal_label)
        blocked = label_with_depth_never()
        assert blocked is None or blocked == 0, (version, blocked)
    assert command("chat-close") == "ok"
    resumed = frame()
    assert resumed is None or resumed == direct, (resumed, direct)
    if normal_label is not None and resumed is not None:
        assert label_pixels() == normal_label
        visible = label_with_depth_never()
        assert visible is None or visible == normal_label, (version, "plain Reach", visible, normal_label)

    control("reach-history-config 4 0 true")
    outline = frame()
    assert outline is None or (outline[0] == 0 and outline[1] > 0), outline
    if normal_label is not None and outline is not None:
        assert label_pixels() == normal_label
        visible = label_with_depth_never()
        assert visible is None or visible == normal_label, (version, "outlined Reach", visible, normal_label)
        if visible is not None:
            print(version, "world labels inherited plain and outlined Reach depth comparison")
    expect_empty("trajectory-frame-reverse-blend")
    check_trail_outline_resolution(version, command, frame, next_tick)

    control("reach-config false 0 0")
    if check_glyph_depth:
        control("trajectory-config 1")  # Keep stage 14 active while publishing an empty glyph batch.
    next_tick()
    texture()
    expect_name_reads(2)
    expect_empty()
    if check_glyph_depth:
        if focused:
            assert label_pixels() == 0
        control("trajectory-config -1")
    control("reach-config true 6 6")
    expect_empty()  # Re-enabling range leaves the cleared history empty.
    print(version, "reach history JNI candidate reads honored texture, GUI tick and disable gates")
    if focused:
        print(version, "reach history direct/outline rendering, GUI gate and disable passed WGL checks")
    else:
        print(version, "reach history pixel checks require foreground activation")


def check_reach_hit(version, command, control, present, texture, next_tick):
    enabled, sprint_only, combo_only, expand_bounds = 1, 2, 4, 8

    def config(flags=enabled, limit=0, expansion=0):
        control(f"reach-hit-config {flags} {limit} {expansion}")

    def fixture(action):
        assert command(f"reach-hit-{action}") == "ok", action

    def frame():
        present("trajectory-frame-no-clear")

    def phase():
        next_tick()
        present("trajectory-frame")
        texture()

    def ray():
        count, distance = command("reach-hit-ray").split()
        return int(count), float(distance)

    def expect_previous():
        result = command("reach-hit-result")
        assert result == "previous", result

    def expect_entity(z=200):
        result = command("reach-hit-result")
        kind, *coordinates = result.split()
        assert kind == "entity" and len(coordinates) == 3, result
        assert all(abs(float(value) - expected) < 1e-5
                   for value, expected in zip(coordinates, (104.5, 65.62, z))), result

    control("reach-history-config 0 0 false")
    fixture("scene 37")
    phase()
    expect_previous()  # Range publication alone leaves both host fields intact.
    config()
    frame()
    texture()
    expect_previous()  # A new frame on the same GUI tick does not run selection.
    next_tick()
    texture()
    expect_previous()  # A second bind in the same frame skips the new tick.
    frame()
    texture(0x8513)  # Cube-map bind leaves phase 1 pending.
    expect_previous()
    assert ray() == (0, 0)
    texture()
    expect_entity()
    assert ray() == (1, 7.5)

    fixture("restore")
    fixture("blocked true")
    phase()
    expect_previous()
    assert ray() == (2, 7.5)
    fixture("blocked false")
    fixture("target 200 4")
    phase()
    expect_previous()

    fixture("target 200 0")
    config(enabled | sprint_only)
    phase()
    expect_previous()
    assert ray()[1] == 4.5
    fixture("sprint true")
    phase()
    expect_entity()
    assert ray()[1] == 7.5

    fixture("restore")
    fixture("target 200.7 0")
    config()
    phase()
    expect_previous()
    config(enabled | expand_bounds, expansion=0.4)
    phase()
    expect_entity(200.2)

    fixture("scene 38")
    assert command("position-trail-timers 100 90 0") == "ok"
    config(enabled | combo_only, limit=2)
    phase()
    expect_previous()
    fixture("target 200 1")
    phase()
    expect_entity()
    fixture("restore")
    fixture("target 200 2")
    phase()
    expect_previous()  # The second increase reaches the exclusive combo limit.

    config()
    control("reach-history-config 2 1 false")
    fixture("target 200 0")
    phase()
    expect_entity()
    fixture("restore")
    fixture("target 201 0")
    phase()
    expect_entity(200.5)  # The stored box intersects the ray. The point clamps to the current box.
    fixture("restore")
    control("reach-history-config 0 0 false")
    phase()
    expect_previous()

    fixture("target 200 0")
    config(-1)
    picks = ray()[0]
    phase()
    expect_previous()
    assert ray()[0] == picks
    config()
    control("reach-config false 0 0")
    phase()
    expect_previous()
    assert ray()[0] == picks
    config(-1)
    print(version, "reach writes, vanilla obstruction, tick, sprint, bounds, combo and history passed")


def check_reach_range(version, version_id, command, control, present):
    def range_value():
        return float(command("reach-range"))

    def texture(target=0x0DE1):
        assert int(command(f"secondary-texture {target}")) > 0

    def next_tick():
        assert command("gui-tick") == "ok"

    control("reach-config true 4 4", 3)
    control("reach-history-config 4 1 false", 3)
    control("reach-hit-config 1 2 0", 3)
    control(f"start {version_id} false")
    assert range_value() == 3
    control("reach-config true NaN 4", 1)
    control("reach-config true 4 4")
    if command("trajectory-graphics") != "true":
        print(version, "reach range test requires an OpenGL 3.3 context")
        return False
    assert command("bed-scene PAIRED") == "ok"
    present("trajectory-frame-no-clear")
    next_tick()
    texture(0x8513)
    assert range_value() == 3
    texture()
    assert range_value() == 4

    control("reach-config true 6 6")
    assert command("panel-settings-off") == "ok"
    next_tick()
    texture()
    assert range_value() == 4  # The first eligible texture bind already ran this frame.
    present("trajectory-frame-no-clear")
    texture()
    assert range_value() == 3
    assert command("panel-settings-on") == "ok"
    time.sleep(1.05)
    present("trajectory-frame-no-clear")
    texture()
    assert range_value() == 3  # Same GUI tick after the settings object returns.
    present("trajectory-frame-no-clear")
    next_tick()
    texture()
    assert range_value() == 6
    control("reach-config false 0 0")
    assert range_value() == 3
    print(version, "reach publication honored texture, GUI tick, host and disable gates")
    check_reach_history(version, command, control, present, texture, next_tick)
    check_reach_hit(version, command, control, present, texture, next_tick)
    # Enabling inside a GUI tick whose phase-1 broadcast already ran must wait
    # for the next tick (shared 0x2e1b5 / 0x49eaec comparison).
    control("reach-config false 0 0")
    assert range_value() == 3
    next_tick()
    present("trajectory-frame-no-clear")
    texture()
    assert range_value() == 3
    time.sleep(1.05)
    control("reach-config true 7 7")
    present("trajectory-frame-no-clear")
    texture()
    assert range_value() == 3  # Same GUI tick enable adds no second phase-1 broadcast.
    next_tick()
    present("trajectory-frame-no-clear")
    texture()
    assert range_value() == 7
    control("reach-config false 0 0")
    assert range_value() == 3
    print(version, "same-tick reach enable waited for the next phase-1 broadcast")
    control("stop")
    present("trajectory-frame-no-clear")
    assert range_value() == -1
    assert command("graphics-stop") == "ok"
    return True


class MovementFixtureFocusLost(Exception):
    pass


def check_module1(version, version_id, command, control, present):
    forward = 0x78  # VK_F9, bound only inside the fixture.
    back = ord("S")
    sneak = 0xA0   # VK_LSHIFT.
    logical_sneak = version_id == 0
    binds = 0
    hurt = 0

    def settings(mode, flags=1, expected=0):
        control(f"module1-config {flags} {mode} 0 0", expected)

    def require_foreground(operation, after_swap=False):
        state = int(command("trajectory-foreground"))
        if not state & 1 or (after_swap and not state & 2):
            raise MovementFixtureFocusLost(operation)

    def frame():
        assert present("trajectory-frame-no-clear") == (0.5, 0, 0)

    def key_events(*expected):
        actual = tuple(json.loads(command("module1-window-keys")))
        assert actual == expected, (version, actual, expected)

    def phase(*events, advance=True, target=0x0DE1, swap=True):
        nonlocal binds
        if swap:
            require_foreground("before swap")
            frame()
            require_foreground("after swap", after_swap=True)
        if advance:
            assert command("gui-tick") == "ok"
        require_foreground("before texture bind")
        binds += 1
        assert int(command(f"secondary-texture {target}")) == binds
        require_foreground("after texture bind")
        key_events(*events)

    def hit(elapsed=1):
        nonlocal hurt
        hurt += 1
        assert command(f"module1-hit {hurt}") == "ok"
        assert command(f"position-trail-timers 100 {100 - elapsed} 0") == "ok"

    def observe():
        collision, sneak_down, clicks = command("module1-observe").split()
        return collision == "true", sneak_down == "true", int(clicks)

    def sprint():
        key, clicks, sprinting, *_ = command("module35-observe").split()
        return key == "true", int(clicks), sprinting == "true"

    settings(0, expected=3)
    control(f"start {version_id} false")
    settings(0, flags=-2, expected=1)
    settings(4, expected=1)
    if command("trajectory-graphics") != "true":
        control("stop")
        print(version, "module #1 WGL checks skipped because OpenGL 3.3 is unavailable")
        return False
    try:
        assert command("module1-scene") == "ok"
        assert command("panel-window-prepare") == "true"
        if command("trajectory-focus") != "true" and command("panel-window-focus") != "true":
            raise MovementFixtureFocusLost("Windows denied foreground activation")
        if command("module1-window-key true") != "true":
            raise MovementFixtureFocusLost("the fixture could not hold its physical forward key")
        key_events()

        settings(0)
        hit(elapsed=3)
        phase()
        phase()
        hit()
        phase()
        phase(advance=False)  # A new swap with the same GUI tick leaves key-up pending.
        phase(target=0x8513)
        phase(-forward, advance=False, swap=False)  # The cube-map bind leaves the 2D binding eligible.
        phase(swap=False)  # A second 2D bind in the same frame ignores a new GUI tick.
        phase(forward, advance=False)
        phase()  # The same hit cannot arm the next cycle.
        phase()

        hit()
        phase()
        phase(-forward)
        assert command("module1-window-key false") == "true"
        phase()  # Releasing the physical key prevents the synthetic restore.
        if command("module1-window-key true") != "true":
            raise MovementFixtureFocusLost("the fixture could not hold its physical forward key again")

        settings(1)
        hit()
        phase()
        settings(1, flags=0)
        phase()
        settings(1)
        settings(4, expected=1)
        phase(back)
        phase(-back)

        settings(2)
        hit()
        phase()
        phase(*(() if logical_sneak else (sneak,)))
        assert observe() == (False, logical_sneak, int(logical_sneak)), (version, observe())
        phase(*(() if logical_sneak else (-sneak,)))
        assert observe() == (False, False, int(logical_sneak)), (version, observe())

        settings(3)
        control("module35-config 1")
        assert command("module35-key 11") == "ok"
        hit()
        phase()
        assert sprint() == (True, 12, True), (version, sprint())
        phase(advance=False)
        assert not observe()[0]
        phase()
        assert observe()[0], (version, observe())
        assert sprint() == (False, 12, True), (version, sprint())
        phase()
        assert sprint() == (True, 13, True), (version, sprint())
        settings(0, flags=-1)
    except MovementFixtureFocusLost as reason:
        print(version, "module #1 WGL checks skipped", reason)
        return False
    finally:
        try:
            assert command("module1-window-key false") == "true"
            control("stop")
            frame()
            assert command("panel-window-hooked") == "false"
        finally:
            assert command("graphics-stop") == "ok"
    print(version, "module #1 WGL checks passed all four modes, same-tick gating and sprint pause")
    return True


def check_module36(version, version_id, command, control, present):
    forward, back = 0x78, ord("S")
    texture_count = 0

    def settings(flags=1, expected=0):
        control(f"module36-config {flags} 3 0 0", expected)

    def frame():
        assert present("trajectory-frame-no-clear") == (0.5, 0, 0)

    def require_foreground(operation, after_swap=False):
        state = int(command("trajectory-foreground"))
        if not state & 1 or (after_swap and not state & 2):
            raise MovementFixtureFocusLost(operation)

    def key_events(*expected):
        actual = tuple(json.loads(command("module1-window-keys")))
        assert actual == expected, (version, actual, expected)

    def swap_and_expect(*events):
        require_foreground("before swap")
        frame()
        require_foreground("after swap", after_swap=True)
        key_events(*events)

    def bind(target=0x0DE1, advance=True):
        nonlocal texture_count
        if advance:
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
        require_foreground("before texture bind")
        texture_count += 1
        assert int(command(f"secondary-texture {target}")) == texture_count
        key_events()

    def set_bindings(forward_down, back_down):
        assert command(f"module36-bindings {str(forward_down).lower()} {str(back_down).lower()}") == "ok"

    def repeat(forwarded):
        control(f"panel-window-message 256 {forward} true", int(forwarded))

    settings(expected=3)
    control(f"start {version_id} false")
    settings(flags=-2, expected=1)
    if command("trajectory-graphics") != "true":
        control("stop")
        print(version, "module #36 WGL checks skipped because OpenGL 3.3 is unavailable")
        return False
    try:
        assert command("module36-scene") == "ok"
        assert command("panel-window-prepare") == "true"
        if command("trajectory-focus") != "true" and command("panel-window-focus") != "true":
            raise MovementFixtureFocusLost("Windows denied foreground activation")
        if command("module1-window-key true") != "true":
            raise MovementFixtureFocusLost("the fixture could not hold its physical forward key")

        settings()
        set_bindings(True, False)
        present("swap")  # Construct the clocks before checking the window route.
        swap_and_expect()
        assert command("panel-window-hooked") == "true"

        assert command("chat-other") == "ok"
        bind()
        swap_and_expect()
        assert command("chat-close") == "ok"

        bind(target=0x8513)  # Only a 2D texture consumes the stage entry.
        bind(advance=False)
        repeat(forwarded=True)
        swap_and_expect(-forward, back)
        repeat(forwarded=False)
        control(f"panel-window-message 256 {forward} false", 1)
        control(f"panel-window-message 257 {forward}", 1)
        assert command("module36-bindings") == "true false"

        assert command("module36-target 20") == "ok"
        set_bindings(False, True)
        bind(advance=False)
        swap_and_expect()  # The same GUI tick cannot reconcile the changed target.
        repeat(forwarded=False)
        bind()
        swap_and_expect(forward, -back)
        repeat(forwarded=True)

        assert command("module36-target 1.5") == "ok"
        set_bindings(True, False)
        bind()
        bind()  # Advance the GUI tick within the same frame to exercise the texture gate.
        swap_and_expect(-forward, back)
        repeat(forwarded=False)
        set_bindings(False, True)
        settings(flags=-1)
        swap_and_expect(forward, -back)
        repeat(forwarded=True)
        bind()
        swap_and_expect()
    except MovementFixtureFocusLost as reason:
        print(version, "module #36 WGL checks skipped", reason)
        return False
    finally:
        try:
            assert command("module1-window-key false") == "true"
            control("stop")
            frame()
            assert command("panel-window-hooked") == "false"
        finally:
            assert command("graphics-stop") == "ok"
    print(version, "module #36 WGL phase, queued movement, repeat filtering and deactivation passed")
    return True


def check_module35(version, version_id, command, control, present):
    def frame():
        present("trajectory-frame-no-clear")

    def texture(target=0x0DE1):
        assert int(command(f"secondary-texture {target}")) > 0

    def phase():
        frame()
        assert command("gui-tick") == "ok"
        texture()

    def state(sprint, ground=False, mounted=False, y=64):
        values = [str(value).lower() for value in (sprint, ground, mounted, y)]
        assert command("module35-state " + " ".join(values)) == "ok"

    def observed():
        key, clicks, sprint, reads, writes, key_at_write = command("module35-observe").split()
        return key == "true", int(clicks), sprint == "true", int(reads), int(writes), key_at_write == "true"

    def expect(*expected):
        actual = observed()
        assert actual == expected, (version, actual, expected)

    def expect_eventually(*expected):
        # The module writes its click counter from the window input path.
        # A heavily loaded fixture can observe the state one frame late.
        deadline = time.monotonic() + 3.0
        while True:
            actual = observed()
            if actual == expected:
                return
            assert time.monotonic() < deadline, (version, actual, expected)
            time.sleep(0.01)
            # Re-run the same frame/tick/texture sequence as the test body.
            # If the previous phase was skipped by tick equality, this one
            # gives the module exactly one more sampling opportunity.
            phase()

    control("module35-config 1", 3)
    control(f"start {version_id} false")
    control("module35-config -2", 1)
    control("module35-config 1")
    assert command("trajectory-graphics") == "true"
    assert command("trajectory-scene entity") == "ok"
    assert command("module35-scene") == "ok"
    assert command("panel-window-prepare") == "true"
    focused = command("trajectory-focus") == "true" or command("panel-window-focus") == "true"
    state(False)
    frame()
    assert command("gui-tick") == "ok"
    texture(0x8513)
    expect(False, 0, False, 0, 0, False)
    texture()
    if not focused:
        expect(False, 0, False, 0, 0, False)
        assert command("module35-key 11") == "ok"
        control("module35-config -1")
        frame()
        expect(False, 11, False, 0, 0, False)
        control("module35-config 1")
        assert command("module35-key 12") == "ok"
        control("stop")
        frame()
        expect(False, 12, False, 0, 0, False)
        assert command("graphics-stop") == "ok"
        print(version, "inactive-window gate and binding cleanup passed. Windows denied foreground activation")
        return False
    expect_eventually(True, 1, False, 1, 0, False)
    texture()
    frame()
    texture()
    expect(True, 1, False, 1, 0, False)
    state(True)
    phase()
    expect_eventually(True, 2, True, 2, 1, True)
    assert command("chat-other") == "ok"
    phase()
    expect(True, 2, True, 2, 1, True)
    assert command("chat-close") == "ok"

    control("module35-config -1")
    frame()
    expect(False, 2, True, 2, 1, True)
    control("module35-config 1")
    phase()
    expect_eventually(True, 3, True, 3, 2, True)

    if version_id:
        assert command("secondary-steady-eye") == "ok"
    assert command("secondary-crosshair true") == "ok"
    assert command("secondary-cooldown 100") == "ok"
    control("secondary-config 75 true")
    for ground, mounted in ((False, True), (True, False), (False, False)):
        state(True, ground, mounted)
        before = observed()
        phase()
        phase()
        expect_eventually(True, before[1] + 2, True, before[3] + 2, before[4] + 2, True)

    before = observed()
    state(True, y=63.95)
    phase()
    expect(False, before[1], False, before[3] + 1, before[4] + 1, False)
    texture()
    frame()
    texture()
    expect(False, before[1], False, before[3] + 1, before[4] + 1, False)
    phase()
    expect_eventually(True, before[1] + 1, False, before[3] + 2, before[4] + 1, False)

    state(False, y=63.9)
    phase()
    expect_eventually(True, before[1] + 2, False, before[3] + 3, before[4] + 1, False)

    control("stop")
    frame()
    expect(False, before[1] + 2, False, before[3] + 3, before[4] + 1, False)
    assert command("graphics-stop") == "ok"
    print(version, "sprint binding, one-tick secondary pause, and disable cleanup passed")
    return True


def check_module37(version, version_id, command, control, present):
    def settings(flags, factor=2, interval=0, key=0, expected=0):
        control(f"module37-config {flags} {key} {interval} {factor}", expected)

    def timer():
        return tuple(map(float, command("module37-timer").split()))

    def frame():
        present("trajectory-frame-no-clear")
        return timer()

    def expect(factor):
        until = time.monotonic() + 2
        while True:
            current = frame()
            target = 50.0 / factor if version_id else factor
            if abs(current[0] - target) < 0.0001:
                if version_id:
                    assert current[1] == 20.0 * factor, current
                return current
            assert time.monotonic() < until, (version, factor, current)
            time.sleep(0.01)

    settings(1, expected=3)
    control(f"start {version_id} false")
    settings(-2, expected=1)
    settings(1, factor=0, expected=1)
    settings(1, key=256, expected=1)
    assert command("trajectory-graphics") == "true"
    try:
        assert command("module7-scene 4") == "ok"
        assert command("module37-motion 0 0 0 false 0") == "ok"
        settings(1)
        active = expect(2)
        for _ in range(8):
            time.sleep(0.02)
            assert frame() == active
        settings(3)
        expect(1)
        assert command("module37-motion 0 0 0.25 false 0") == "ok"
        expect(2)
        settings(7)
        expect(1)
        assert command("module37-motion 0 -0.25 0.25 false 0") == "ok"
        expect(2)
        settings(15)
        expect(1)
        assert command("module37-motion 0 -0.25 0.25 false 3") == "ok"
        expect(2)
        settings(31)
        expect(1)
        settings(1, factor=1.5, interval=4)
        expect(1.5)
        expect(1)
        settings(1)
        expect(2)
        settings(-1)
        expect(1)
        settings(1)
        expect(2)
    finally:
        control("stop")
        stopped = frame()
        assert command("graphics-stop") == "ok"
    expected = (50.0, 20.0) if version_id else (1.0,)
    assert stopped[:len(expected)] == expected, stopped
    print(version, "module #37 phase-6 gates, timer bridge, cache, alternation and restore passed")
    return True


def check_module34(version, version_id, command, control, present):
    def configure(flags, delay=0, rate=18, expected=0):
        control(f"module34-config {flags} {delay} {rate}", expected)

    def frame():
        present("trajectory-frame-no-clear")
        return json.loads(command("module7-messages"))

    def expect(code):
        until = time.monotonic() + 2
        while time.monotonic() < until:
            inputs = frame()
            if int(command("trajectory-foreground")) != 3:
                raise MovementFixtureFocusLost("the fixture window lost foreground activation")
            if code in inputs:
                return
            time.sleep(0.01)
        raise AssertionError((version, code))

    configure(1, expected=3)
    control(f"start {version_id} false")
    configure(-2, expected=1)
    configure(1, rate=0, expected=1)
    if command("trajectory-graphics") != "true":
        control("stop")
        return False
    try:
        assert command("panel-window-prepare") == "true"
        assert command("module7-scene 7.5") == "ok"
        configure(1, delay=250)
        for _ in range(3):
            assert frame() == []
        if command("trajectory-focus") != "true" and command("panel-window-focus") != "true":
            raise MovementFixtureFocusLost("Windows denied foreground activation")
        if command("module34-mouse true") != "true":
            raise MovementFixtureFocusLost("the fixture could not hold its physical right button")
        command("module7-messages")
        until = time.monotonic() + 0.10
        while time.monotonic() < until:
            assert frame() == []
            time.sleep(0.01)
        expect(0x205)
        configure(5)
        expect(0x204)
        for _ in range(3):
            assert frame() == []
        configure(-1)
        assert frame() == []
    except MovementFixtureFocusLost as error:
        print(version, f"module #34 window checks skipped because {error}")
        return False
    finally:
        command("module34-mouse false")
        control("stop")
        frame()
        assert command("graphics-stop") == "ok"
    print(version, "module #34 stage-5 right click, startup delay, and item-gate restore passed")
    return True


def check_module15(version, version_id, command, control, present):
    focused = False

    def configure(flags, expected=0):
        control(f"module15-config {flags} 0 1 4 Primary Backup", expected)

    def frame(check_focus=True):
        present("trajectory-frame-no-clear")
        if check_focus and focused and command("trajectory-foreground") != "3":
            raise MovementFixtureFocusLost("the container fixture lost foreground activation")

    def phase2(mask="0x100", new_tick=True):
        if new_tick:
            assert command("gui-tick") == "ok"
        assert command(f"module15-clear {mask}") == "ok"

    def window_inputs(reset=False):
        return json.loads(command("module15-inputs reset" if reset else "module15-inputs"))

    def state():
        selected, slots = command("module15-state").split(" ", 1)
        return int(selected), json.loads(slots)

    def key(virtual_key, pressed):
        return int(command(f"panel-window-message {256 if pressed else 257} {virtual_key} false"))

    def wait_for(read, predicate):
        until = time.monotonic() + 3
        while True:
            frame()
            actual = read()
            if predicate(actual):
                return actual
            assert time.monotonic() < until, (version, actual, command("trajectory-foreground"))

    def assert_idle():
        for _ in range(3):
            frame()
        assert state() == (7, [])
        assert window_inputs()[:8] == [0] * 8

    def check_depth_admission():
        assert command("module15-scene container primary-vault") == "ok"

        def reads(expected):
            assert int(command("module15-title-reads")) == expected

        phase2(new_tick=False)
        reads(0)
        frame()
        control("hud-watch-inventory 2")
        assert command("inventory-slot-reads-start") == "ok"
        phase2()
        reads(1)
        slot_reads = json.loads(command("inventory-slot-reads"))
        phase2_reads = [0, 1, 2, 0, 3, 4, 0, 5, 0, *range(6, 36)]
        hint_reads = [*range(9, 36), 0, 1, 3, 6, 7, 8]
        assert slot_reads == phase2_reads + hint_reads, slot_reads
        control("hud-watch-inventory -1")
        phase2()
        reads(1)
        frame()
        phase2(new_tick=False)
        reads(2)
        frame()

        configure(-1)
        phase2()
        reads(2)
        frame()
        configure(5)
        phase2(new_tick=False)
        reads(2)
        frame()

        assert command("panel-settings-off") == "ok"
        phase2()
        reads(2)
        frame()
        assert command("panel-settings-on") == "ok"
        phase2(new_tick=False)
        reads(2)
        frame()

        assert command("gui-tick") == "ok"
        frame()
        reads(2)
        phase2(mask="0x4100", new_tick=False)
        reads(2)
        phase2(new_tick=False)
        reads(3)
        frame()

    def finish_direct():
        assert wait_for(state, lambda value: len(value[1]) >= 2) == (7, [0, 2])
        pair = slice(6, 8) if version_id == 0 else slice(4, 6)

        def input_after_frame():
            # The modern key travels through the Windows input queue. Give the fixture time
            # to handle it before advancing another render-frame restore attempt.
            deadline = time.monotonic() + 0.25
            inputs = window_inputs()
            while version_id == 1 and inputs[pair.start] == 0 and time.monotonic() < deadline:
                time.sleep(0.005)
                inputs = window_inputs()
            return inputs

        wait_for(input_after_frame, lambda value: value[pair.start] == 1)
        # Model the host closing the container on keydown before the delayed slot restore.
        assert command("module15-close") == "ok"
        phase2()
        close = wait_for(window_inputs, lambda value: value[pair] == [1, 1])
        assert close[:4] == [0] * 4
        assert wait_for(state, lambda value: value[0] == 2) == (2, [0, 2])

    configure(1, expected=3)
    control(f"start {version_id} false")
    configure(-2, expected=1)
    configure(5)
    assert command("trajectory-graphics") == "true"
    assert command("panel-window-prepare") == "true"
    frame()
    try:
        check_depth_admission()
        focused = command("trajectory-focus") == "true"
        window_inputs(reset=True)
        if not focused:
            assert command("module15-scene container Primary-vault") == "ok"
            phase2()
            assert_idle()
            print(version, "container transfer depth admission and inactive-window gate passed. Windows denied foreground activation")
            return False

        for screen in ("unsupported", "player"):
            assert command(f"module15-scene {screen} Primary-vault") == "ok"
            phase2()
            assert_idle()

        # A valid container with no case-sensitive title match stays idle.
        assert command("module15-scene container primary-vault") == "ok"
        phase2()
        assert_idle()
        assert command("module15-title vault-Primary-items") == "ok"
        phase2(new_tick=False)
        assert_idle()
        phase2(mask="0x4100")
        assert_idle()
        phase2()
        finish_direct()

        # A missing title follows the original allow path.
        window_inputs(reset=True)
        assert command("module15-scene container missing") == "ok"
        phase2()
        finish_direct()

        # The alternative match opens the Shift path and the shared modal filters.
        configure(7)
        assert command("module15-scene container vault-Backup-items") == "ok"
        assert window_inputs(reset=True)[8] == 0, "left Shift is in use"
        phase2()
        # One swap can land before the next 100 Hz phase 5. Wait until the
        # fixture sees the Shift press from the phase that installs the filters.
        wait_for(window_inputs, lambda value: value[8] == 1)
        assert key(ord("1"), True) == 0
        assert key(ord("1"), False) == 0
        assert key(ord("Z"), True) == 1
        assert key(ord("Z"), False) == 1
        mouse = window_inputs()
        if mouse[2] == 0:
            mouse = wait_for(window_inputs, lambda value: value[2] != 0)
        packed = ((13 + 5 + 7) * 607 // 240) << 16 | ((11 + 7 + 8) * 641 // 320)
        assert mouse[:4] == [1, 1, 1, packed] and mouse[8] == 1, mouse
        assert int(command("panel-window-message 512 0 false")) == 0
        configure(-1)
        after = wait_for(window_inputs, lambda value: value[8] == 0)
        assert after[:4] == mouse[:4] and after[4:8] == [0] * 4, after
        assert key(ord("1"), True) == 1
        assert key(ord("1"), False) == 1
        assert int(command("panel-window-message 512 0 false")) == 1
        assert state() == (7, [])
    except MovementFixtureFocusLost as error:
        print(version, f"container input checks interrupted because {error}")
        return False
    finally:
        control("stop")
        frame(check_focus=False)
        assert command("graphics-stop") == "ok"
    print(version, "container depth admission, title gates, quota-aware QUICK_MOVE, close/restore and Shift cleanup passed")
    return True


def check_module33(version, version_id, command, control, present):
    trigger = ord("K")
    watch_foreground = False

    def require_foreground(mask, operation):
        if watch_foreground and int(command("trajectory-foreground")) & mask != mask:
            raise MovementFixtureFocusLost(operation)

    def configure(flags, item_mode=1, speed=0, expected=0, effect="healing"):
        control(f"module33-config {flags} {trigger} {item_mode} {speed} {effect}", expected)

    def frame():
        require_foreground(1, "before the swap")
        present("trajectory-frame-no-clear")
        require_foreground(3, "during or after the swap")

    def phase2():
        assert command("gui-tick") == "ok"
        assert command("module33-clear") == "ok"

    def window_inputs(reset=False):
        return json.loads(command("module33-inputs reset" if reset else "module33-inputs"))

    def state():
        return tuple(map(int, command("module33-state").split()))

    def key(virtual_key, pressed):
        return int(command(f"panel-window-message {256 if pressed else 257} {virtual_key} false"))

    def activate():
        assert key(trigger, True) == 1
        assert key(trigger, False) == 1

    def activate_in_chat():
        assert command("camera-off") == "ok"
        assert command("chat-open") == "ok"
        frame()
        activate()
        assert command("chat-close") == "ok"
        assert command("camera-on") == "ok"

    def wait_for(read, predicate):
        until = time.monotonic() + 2
        while True:
            frame()
            actual = read()
            if predicate(actual):
                return actual
            assert time.monotonic() < until, (version, actual)

    def start_inventory_reads():
        assert command("inventory-slot-reads-start") == "ok"

    def inventory_reads():
        return json.loads(command("inventory-slot-reads"))

    def check_shared_effect_matches():
        configure(1, item_mode=0)
        control("hud-watch-inventory 1")
        assert command("module33-supply splash") == "ok"
        assert command("module33-screen true") == "ok"
        assert command("module33-effect-reads reset") == "0"
        phase2()
        assert command("module33-effect-reads") == "2", (version, "shared positive and negative results")
        frame()

        configure(1, item_mode=0, effect="invisibility")
        assert command("module33-effect-reads reset") == "0"
        phase2()
        assert command("module33-effect-reads") == "3", (version, "different substrings")
        frame()

        configure(1, item_mode=0)
        assert command("module33-effect-reads fail-once") == "0"
        phase2()
        assert command("module33-effect-reads") == "3", (version, "failed read is retried")
        frame()
        control("hud-watch-inventory -1")
        assert command("module33-supply empty") == "ok"
        assert command("module33-screen false") == "ok"

    configure(1, expected=3)
    control(f"start {version_id} false")
    configure(-2, expected=1)
    configure(1, item_mode=3, expected=1)
    configure(1, item_mode=0)
    assert command("trajectory-graphics") == "true"
    assert command("panel-window-prepare") == "true"
    assert command("module33-scene") == "ok"
    focused = command("trajectory-focus") == "true"
    try:
        watch_foreground = focused
        frame()
        if not focused:
            phase2()
            activate_in_chat()
            activate()
            frame()
            assert state() == (0, -1, 0, 7)
            check_shared_effect_matches()
            print(version, "refill inactive-window gate passed. Windows denied foreground activation")
            return False

        # Empty local inventory keeps both the real menu and the input stream idle.
        assert window_inputs(reset=True)[:8] == [0] * 8
        phase2()
        activate()
        for _ in range(3):
            frame()
        assert state() == (0, -1, 0, 7)
        assert window_inputs()[:8] == [0] * 8

        # The first inventory item has the wrong potion effect.
        assert command("module33-supply splash") == "ok"
        assert command("module33-clear") == "ok"
        activate()
        frame()
        assert window_inputs()[4:8] == [0] * 4
        assert command("gui-tick") == "ok"
        assert command("module33-clear 0x4100") == "ok"
        activate()
        frame()
        assert window_inputs()[4:8] == [0] * 4
        phase2()

        # Chat blocks refill keys even without a HUD camera. Do not consume a new GUI tick.
        activate_in_chat()
        time.sleep(0.02)
        frame()
        assert window_inputs()[4:8] == [0] * 4

        activate()
        assert wait_for(window_inputs, lambda value: value[4:6] == [1, 1])[:4] == [0] * 4
        assert command("module33-open-until-close-press") == "ok"
        phase2()
        direct = wait_for(state, lambda value: value[0] != 0)
        assert direct[:3] == (1, 10, 373 if version_id == 0 else 900), direct
        start_inventory_reads()
        if version_id == 0:
            wait_for(window_inputs, lambda value: value[6:8] == [1, 1])
        else:
            wait_for(window_inputs, lambda value: value[4:6] == [2, 2])
        reads = inventory_reads()
        assert reads == [0, 1, 0, 1, 2], (version, "phase 5 close and weapon restore", reads)
        assert wait_for(state, lambda value: value[3] == 2)[:3] == direct[:3]

        # A single no-clear phase 5 pass tries stew first, then reuses valid slots for the potion pass.
        configure(9, item_mode=2)
        assert command("module33-supply splash") == "ok"
        assert command("module33-target 0 -3") == "ok"
        phase2()

        def inventory_reads_on_due_frame():
            reads = inventory_reads()
            if not reads:
                start_inventory_reads()
            return reads

        start_inventory_reads()
        reads = wait_for(inventory_reads_on_due_frame, bool)
        empty_slots = [slot for slot in range(36) if slot not in (2, 9, 10)]
        assert reads == [*range(36), *empty_slots], (version, "phase 5 mixed eligibility", reads)

        # Auto refill requires a nearby player in addition to stock.
        configure(9)
        assert command("module33-supply stew") == "ok"
        assert command("module33-target 9") == "ok"
        window_inputs(reset=True)
        phase2()
        for _ in range(4):
            frame()
        assert window_inputs()[4:8] == [0] * 4
        assert command("module33-target 0 -3") == "ok"
        phase2()
        start_inventory_reads()
        wait_for(window_inputs, lambda value: value[4:6] == [1, 1])
        reads = inventory_reads()
        assert reads == list(range(36)), (version, "phase 5 stew eligibility", reads)
        assert command("module33-open-until-close-press") == "ok"
        phase2()
        moved = wait_for(state, lambda value: value[0] == 2)
        assert moved[:3] == (2, 9, 282 if version_id == 0 else 880), moved
        if version_id == 0:
            wait_for(window_inputs, lambda value: value[6:8] == [1, 1])
        else:
            wait_for(window_inputs, lambda value: value[4:6] == [2, 2])
        assert wait_for(state, lambda value: value[3] == 2)[:3] == moved[:3]

        # An already-open inventory uses Shift with three consistently positioned mouse messages.
        configure(3, speed=-100)
        assert command("module33-supply shift") == "ok"
        assert command("module33-screen true") == "ok"
        assert window_inputs(reset=True)[8] == 0, "left Shift is in use"
        phase2()
        activate()
        frame()
        assert key(ord("1"), True) == 0
        assert key(ord("1"), False) == 0
        assert key(ord("Z"), True) == 1
        assert key(ord("Z"), False) == 1
        mouse = window_inputs()
        if mouse[2] == 0:
            mouse = wait_for(window_inputs, lambda value: value[2] != 0)
        packed = ((13 + 23 + 7) * 607 // 240) << 16 | ((11 + 7 + 8) * 641 // 320)
        assert mouse[:4] == [1, 1, 1, packed] and mouse[8] == 1, mouse
        assert int(command("panel-window-message 512 0 false")) == 0
        configure(1, speed=-100)
        frame()
        assert key(ord("1"), True) == 0
        assert key(ord("1"), False) == 0
        # Disabling and re-enabling within the same main-frame interval must
        # keep the original enabled byte unchanged and skip deactivation.
        configure(-1)
        configure(1, speed=-100)
        frame()
        assert window_inputs()[8] == 1
        assert key(ord("1"), True) == 0
        assert key(ord("1"), False) == 0
        configure(-1)
        after = wait_for(window_inputs, lambda value: value[8] == 0)
        assert after[:4] == mouse[:4] and after[4:8] == [0] * 4, after
        assert key(ord("1"), True) == 1
        assert key(ord("1"), False) == 1
        assert int(command("panel-window-message 512 0 false")) == 1
        assert state()[:3] == moved[:3]
        check_shared_effect_matches()
    except MovementFixtureFocusLost as reason:
        print(version, "refill window checks skipped because the fixture lost foreground activation", reason)
        return False
    finally:
        watch_foreground = False
        control("stop")
        frame()
        assert command("graphics-stop") == "ok"
    print(version, "refill qualification, QUICK_MOVE, auto open/close, Shift coordinates and filter cleanup passed")
    return True


def check_module26(version, version_id, command, control, present):
    def frame():
        present("trajectory-frame-no-clear")

    def phase():
        assert command("gui-tick") == "ok"
        assert int(command("secondary-texture 3553")) > 0

    def key(letter, pressed, repeat=False):
        return int(command(f"panel-window-message {256 if pressed else 257} {ord(letter)} {str(repeat).lower()}"))

    def slot():
        return int(command("blocking-axe-slot"))

    def clicks():
        return tuple(map(int, command("blocking-axe-buckets-mouse").split()))

    def expect_clicks(before, downs, ups, wait=True):
        expected = (before[0] + downs, before[1] + ups)
        if not wait:
            assert clicks() == expected, (version, clicks(), expected)
            return
        # Mouse counters are updated by the fixture when the asynchronous
        # SendInput packets are dispatched. A loaded run can deliver the
        # final button a frame after the action, so wait for the exact pair
        # instead of sampling one frame.
        deadline = time.monotonic() + 3.0
        while True:
            actual = clicks()
            if actual == expected:
                return
            assert time.monotonic() < deadline, (version, actual, expected)
            time.sleep(0.01)
            # Advance one GUI tick and render. The module consumes one
            # pending action per tick, so this does not queue a new pulse.
            assert command("gui-tick") == "ok"
            frame()

    def settle(delay=0.28):
        time.sleep(delay)
        frame()

    control("module26-config 1 8 healing", 3)
    control(f"start {version_id} false")
    control("module26-config -2 8 healing", 1)
    control("module26-config 1 8 healing")
    assert command("trajectory-graphics") == "true"
    assert command("panel-window-prepare") == "true"
    assert command("module26-scene") == "ok"
    focused = command("trajectory-focus") == "true"
    frame()  # Construct the clocks before checking window input.
    frame()

    before = clicks()
    assert key("B", True) == 1
    assert key("B", True, repeat=True) == 1
    phase()
    assert slot() == 7
    assert key("B", False) == 0
    frame()
    expect_clicks(before, 0, 0, wait=False)

    if not focused:
        assert key("A", True) == 1
        phase()
        frame()
        assert slot() == 7 and clicks() == before
        control("stop")
        frame()
        assert command("graphics-stop") == "ok"
        print(version, "inactive-window gate passed. Windows denied foreground activation")
        return False

    for letter, expected_slot in (("A", 2), ("C", 4), ("E", 6)):
        before = clicks()
        assert key(letter, True) == 1
        phase()
        assert slot() == expected_slot
        assert key(letter, False) == 0
        settle()
        expect_clicks(before, 1, 1)
        assert slot() == 7

    control("module26-config 3 8 healing")
    before = clicks()
    assert key("A", True) == 1
    phase()
    assert slot() == 3  # Action 2 precedes action 1 when they use the same key.
    assert key("A", False) == 0
    settle()
    expect_clicks(before, 1, 1)
    assert slot() == 7
    control("module26-config 1 8 healing")

    before = clicks()
    assert command("module26-selected 2") == "ok"
    assert key("A", True) == 1
    phase()
    assert key("A", False) == 0
    settle(0.36)
    expect_clicks(before, 2, 2)
    assert slot() == 2
    assert command("module26-selected 7") == "ok"

    before = clicks()
    assert command("module26-health 8") == "ok"
    assert key("F", True) == 1
    phase()
    assert slot() == 7
    frame()
    assert command("module26-health 7") == "ok"
    phase()
    assert slot() == 1
    assert key("F", False) == 0
    settle()
    expect_clicks(before, 1, 1)
    assert slot() == 7

    before = clicks()
    assert key("D", True) == 1
    phase()
    assert slot() == 5
    assert key("D", False) == 0
    frame()
    expect_clicks(before, 1, 0, wait=False)
    control("module26-config -1 0")
    settle(1.8)
    expect_clicks(before, 1, 1)
    assert slot() == 7

    control("stop")
    frame()
    assert command("graphics-stop") == "ok"
    print(version, "six hotbar actions, key priority, queued pulses and held release passed")
    return True


def check_module3(version, version_id, command, control, swap):
    empty = [0, 176, 288, -1, -1]

    def settings(mode=1, distance=0, hide_onscreen=False, show_invisible=False, expected=0):
        flags = int(hide_onscreen) | (int(show_invisible) << 1)
        control(f"module3-config {mode} {distance} {flags}", expected)

    def pixels():
        return json.loads(command("module3-pixels"))

    def prepare(mode=""):
        assert command("gui-tick") == "ok"
        assert command(f"module3-clear {mode}".rstrip()) == "ok"

    def frame():
        prepare()
        swap()
        return pixels()

    def swap_without_depth():
        assert swap("trajectory-frame-no-clear") == 0.5
        return pixels()

    def arrow(bounds):
        count, left, top, right, bottom = bounds
        assert count >= 5 and 0 <= left <= right < 176 and 0 <= top <= bottom < 288, (version, bounds)
        assert right - left <= 28 and bottom - top <= 28, (version, bounds)
        return (left + right) / 2, (top + bottom) / 2

    def check_arrow_composition():
        target_x, target_z = 8, -25
        alpha = 1 - 0.85 * (target_x ** 2 + target_z ** 2 - 100) / 1500
        assert command(f"module3-target {target_x} false {target_z}") == "ok"
        control("hud-off")
        control("hud-theme 2")
        settings(mode=2)
        mode1_center = arrow(frame())
        x, y, red, green, blue = json.loads(command("module3-color -1 -1"))
        assert abs(red - 255 * alpha) <= 1 and green == blue == 0, (version, x, y, red, green, blue)

        def sample():
            return json.loads(command(f"module3-color {x} {y}"))[2:]

        control("hud-theme 5")
        mode0_center = arrow(swap_without_depth())
        assert all(abs(a - b) <= 1 for a, b in zip(mode1_center, mode0_center)), (mode1_center, mode0_center)
        # The arrow writes alpha squared to ELEMENTS. Mode 0 uses that alpha again during composition.
        mode0_red, green, blue = sample()
        assert abs(mode0_red - red * alpha ** 2) <= 2 and green == blue == 0, (version, x, y, mode0_red)
        assert swap("trajectory-frame-arrow-blend") == 0.5
        assert pixels() == empty and sample() == [0, 0, 0]
        assert arrow(swap_without_depth()) == mode0_center and sample() == [mode0_red, 0, 0]

        control("hud-theme 2")
        blue_box = 1 | (1 << 7) | (1 << 8)
        control(f"player-screen-overlay-v2 {blue_box} 0 1 0 7 0 0 1")
        settings(mode=-1)
        swap_without_depth()
        box = sample()
        assert box[0] == box[1] == 0 and box[2] >= 64, (version, x, y, box)
        settings(mode=2)
        swap_without_depth()
        combined = sample()
        assert abs(combined[0] - red) <= 1 and combined[1] == 0 and abs(combined[2] - box[2] * (1 - alpha)) <= 2, (
            version, x, y, box, combined,
        )
        control("player-screen-overlay-v2 -1 0 0 0 0 0 0 0")
        assert arrow(swap_without_depth()) == mode1_center
        assert sample() == [red, 0, 0]
        control("hud-theme 5")
        control("hud-on")
        assert command("module3-target 2 false") == "ok"
        print(version, f"projected arrow red={mode0_red}/{red} in HUD modes 0/1 and RGB {combined} over {box}")

    def check_camera_switch(expected):
        assert command("module3-clear") == "ok"
        assert command("camera-on") == "ok"
        swap()
        actual = pixels()
        assert actual == expected, (version, expected, actual)
        assert command("module3-bob false") == "ok"

    def view_state():
        return tuple(map(float, command("view-state").split()))

    def recomputed_camera():
        return tuple(map(float, command("module3-recompute").split()))

    def expect_pose(actual, expected):
        assert len(actual) == len(expected) and all(math.isclose(a, b, abs_tol=0.0001)
                                                      for a, b in zip(actual, expected)), (actual, expected)

    def check_foreground_recompute():
        if command("trajectory-focus") != "true":
            print(version, "Foreground unavailable. Matrix regeneration checks passed.")
            return
        assert command("panel-window-prepare") == "true"
        physical = (180, -10, 180, -10)
        key_down = False
        try:
            assert command("module3-probe-pitch -10") == "ok"
            assert command("view-native-z -4") == "ok"
            control("view-config 135 true")
            control("view-distance 1.25 true true")
            key_down = command("view-key down") == "true"
            if not key_down:
                print(version, "F24 input unavailable. Matrix regeneration checks passed.")
                return
            for _ in range(5):
                swap()
                if view_state()[0] == 1:
                    break
            if not int(command("trajectory-foreground")) & 1:
                print(version, "Foreground lost. Matrix regeneration checks passed.")
                return
            assert view_state() == (1, *physical)
            assert command("module3-bob true") == "ok"
            prepare("world")
            initial = pixels()
            assert initial[0] > 0, (version, initial)
            assert command("module3-bob-state") == "1 true false"
            expect_pose(recomputed_camera(), (0.5, 0, 180, -10, -5, 180, -10, -5))
            assert command("module3-line-state") == "true"
            swap()

            if command("view-motion 40 80") != "true":
                print(version, "Foreground lost. Matrix regeneration checks passed.")
                return
            assert command("module3-bob true") == "ok"
            prepare("world")
            moved = pixels()
            assert moved[0] > 0 and moved != initial, (version, initial, moved)
            assert command("module3-bob-state") == "1 true false"
            expect_pose(recomputed_camera(), (0.5, 0, -174, 2, -5, -174, 2, -5))
            assert view_state() == (1, *physical)
            assert command("module3-line-state") == "true"
            swap()

            assert command("view-key up") == "true"
            key_down = False
            swap()
            assert view_state() == (0, *physical)
            print(version, "camera recomputation kept free-view angles and distance without changing physical angles")
        finally:
            released = not key_down or command("view-key up") == "true"
            control("view-config 0 false")
            control("view-distance-off")
            swap()
            assert command("module3-probe-pitch 0") == "ok"
            assert command("view-native-z -0.15") == "ok"
            assert released

    settings(expected=3)
    control(f"start {version_id} false")
    if command("trajectory-graphics") != "true":
        print(version, "player arrows and lines require an OpenGL 3.3 context")
        return False
    assert command("module3-scene") == "ok"
    control("hud-theme 5")
    control("hud-on")
    frame()  # Consume the cold-start stage 16 marker before initializing the renderer.
    assert frame() == empty
    control("player-skeleton-config 1 0 false true")
    prepare()
    control("player-skeleton-config -1 0 false true")
    settings()
    swap()
    center_x, center_y = arrow(pixels())  # The skeleton published these matrices before #3 was enabled.
    assert center_x > 88 and 60 < math.hypot(center_x - 88, center_y - 144) < 80, (version, center_x, center_y)

    settings(mode=2)
    projected = frame()
    projected_x, projected_y = arrow(projected)
    assert 116 < projected_x < 131 and projected_y < center_y, (version, projected_x, projected_y, center_y)

    assert command("render-partial 1") == "ok"
    full_tick = swap_without_depth()
    arrow(full_tick)
    assert command("render-timer false") == "ok"
    assert swap_without_depth() == full_tick  # Stage 16 uses the swap frame's full-tick fallback.
    assert command("render-timer true") == "ok"
    check_camera_switch(projected)
    if version_id:
        assert command("warning-camera 1") == "ok"
        third_person = frame()
        arrow(third_person)
        assert third_person != projected
        check_camera_switch(third_person)
        assert command("warning-camera 0") == "ok"
    projected = frame()
    settings(mode=-1)
    assert swap_without_depth() == empty
    settings(mode=2)
    assert swap_without_depth() == projected
    settings(mode=1)
    arrow(swap_without_depth())

    settings(mode=2, hide_onscreen=True)
    assert frame() == empty
    assert command("module3-target 10 false") == "ok"
    edge_x, _ = arrow(frame())
    assert 150 <= edge_x <= 170, (version, edge_x)
    assert command("module3-target 2 false") == "ok"
    settings(mode=2, distance=1)
    assert frame() == empty
    settings(mode=2)
    assert command("module3-target 2 true") == "ok"
    assert frame() == empty
    settings(mode=2, show_invisible=True)
    arrow(frame())
    assert command("module3-target 2 false") == "ok"
    check_arrow_composition()

    settings(mode=0)
    assert command("module3-bob false") == "ok"
    prepare("line")
    line = pixels()
    count, left, top, right, bottom = line
    assert count >= 10 and left <= 90 and right >= 110 and top <= bottom, (version, line)
    assert command("module3-line-state") == "true"
    assert command("module3-bob-state") == ("1 false true" if version_id else "0 false true")
    swap()
    prepare("line-reverse")
    assert pixels() == empty
    assert command("module3-line-state") == "true"
    swap()
    assert command("module3-bob true") == "ok"
    prepare("line")
    bobbed_line = pixels()
    if version_id:
        assert bobbed_line[0] >= 10 and bobbed_line != line, (version, line, bobbed_line)
        assert command("module3-bob-state") == "1 true true"
    else:
        assert bobbed_line == line, (version, line, bobbed_line)
        assert command("module3-bob-state") == "1 true false"
        expect_pose(recomputed_camera()[:5], (0.5, 0, 180, 0, -0.15))
        assert command("module3-depth-again") == "ok"
        assert command("module3-bob-state") == "1 true false"
        assert pixels() == line
    assert command("module3-line-state") == "true"
    swap()
    if not version_id:
        assert command("module3-bob true") == "ok"
        assert command("module3-camera-throws true") == "ok"
        prepare("line")
        assert pixels() == empty
        assert command("module3-bob-state") == "1 true false"
        assert command("module3-line-state") == "true"
        assert command("module3-camera-throws false") == "ok"
        swap()
        assert command("module3-probe-angle 12") == "ok"
        assert command("module3-bob true") == "ok"
        prepare("line")
        rotated = pixels()
        assert rotated[0] > 0 and rotated[1] <= 90 and 99 <= rotated[3] <= 105, (version, rotated)
        assert command("module3-bob-state") == "1 true false"
        assert view_state() == (0, 180, 0, 180, 0)
        assert command("module3-line-state") == "true"
        swap()
        assert command("module3-probe-angle 0") == "ok"
        check_foreground_recompute()
    assert command("module3-bob false") == "ok"
    settings(mode=-1)
    assert frame() == empty
    settings()
    arrow(frame())

    control("stop")
    assert frame() == empty
    control(f"start {version_id} false")
    control("hud-theme 5")
    assert frame() == empty
    settings(mode=2)
    prepare("hud-depth")
    assert command("module3-depth-state") == "3"
    swap()
    arrow(pixels())
    assert command("module3-depth-state") == "3"
    control("stop")
    assert frame() == empty
    assert command("graphics-stop") == "ok"
    print(version, "player lines, centered and projected arrows, filters and restart passed WGL checks")
    return True


def check_module14(version, version_id, command, control, swap):
    def event(action):
        assert command(f"module14-{action}") == "ok", action

    def state():
        return tuple(map(float, command("module14-state")[1:-1].split(", ")))

    def select(translation):
        event(f"translate {translation}")
        event("scale 0.9375")

    def expect_color(red, green, blue, alpha=1):
        actual = state()[4:]
        assert actual == (red, green, blue, alpha), (version, actual)

    def expect_model(red, green, blue):
        actual = state()
        assert actual == (1, 0, 1, -1100000, red, green, blue, 1), (version, actual)

    def expect_finished():
        actual = state()
        assert actual == (0, 1, 1, 1100000, 1, 1, 1, 1), (version, actual)

    control("module14-config 3", 3)
    control(f"start {version_id} false")
    if command("module14-graphics") != "true":
        print(version, "player model effects require a WGL context")
        return False
    event("scene")
    control("module14-config 3")
    swap()

    visible = "5 2.375 -12"
    if version_id:
        event("enable 0xb60")
        select(visible)
        select("5 0.754999995 -12")
        assert state()[0] == 0
        event("color4")
        expect_color(0, 1, 0, 0.25)
        event("enable 0xb44")
        expect_color(0, 1, 0, 0.25)
    else:
        event("color3")
        select(visible)
        expect_color(0, 1, 0)
        event("enable 0xb60")
        for noncandidate in ("-6 -3 -2", "4 0 -4", "5 2.5 -12"):
            select(noncandidate)
            assert state()[0] == 0
            expect_color(0, 1, 0)
        select(visible)
        expect_model(1, 0, 0)
        event("color4")
        expect_model(1, 0, 0)
        event("color3")
        expect_model(1, 0, 0)
        event("scale 0.33333334")
        event("disable 0xbe2")
        expect_model(1, 0, 0)
        event("disable 0xbe2")
        expect_finished()

        select("3 -5 4")
        expect_model(0, 0, 1)
        event("enable 0xb44")
        expect_finished()
        event("partial 0.75")
        event("enable 0xb60")
        select("7 3.375 -12")
        expect_finished()
        select(visible)
        expect_model(1, 0, 0)
        swap()
        expect_finished()
        event("enable 0xb60")
        select(visible)
        expect_finished()
        select("7 3.375 -12")
        expect_model(1, 0, 0)
        control("module14-config -1")
        swap()
        expect_finished()
        event("enable 0xb60")
        select("7 3.375 -12")
        expect_finished()

    control("stop")
    swap()
    assert command("graphics-stop") == "ok"
    outcome = "legacy render callbacks left untouched" if version_id else "interpolation, tint and GL cleanup passed"
    print(version, "player model effects", outcome)
    return True


def check_module13(version, version_id, command, control, present):
    def frame():
        present("trajectory-frame-no-clear")

    def texture(target=0x0DE1):
        assert int(command(f"secondary-texture {target}")) > 0

    def phase():
        frame()
        assert command("gui-tick") == "ok"
        texture()

    def state(x, z=0.5, pitch=70, ground=True, hand="main"):
        assert command(f"module13-state {x} {z} {pitch} {str(ground).lower()} {hand}") == "ok"

    def keys():
        return tuple(map(int, command("module13-keys").split()))

    def expect(down, presses, releases):
        actual = keys()
        if version_id:
            expected = (before[0] + presses, before[1] + releases, 0,
                        (0x002A0001 if down else 0xC02A0001))
        else:
            expected = (int(down), before[1] + presses)
        if actual != expected and not int(command("trajectory-foreground")) & 1:
            raise MovementFixtureFocusLost("the fixture window lost foreground activation")
        assert actual == expected, (version, actual, expected)

    control("module13-config 5 1 0 0.025", 3)
    control(f"start {version_id} false")
    control("module13-config -2 1 0 0.025", 1)
    control("module13-config 5 1 0 NaN", 1)
    control("module13-config 5 1 0 0.025")
    assert command("trajectory-graphics") == "true"
    assert command("panel-window-prepare") == "true"
    assert command("module13-scene") == "ok"
    command("trajectory-focus")
    before = keys()
    state(2.5, pitch=69)
    phase()
    assert keys() == before
    state(2.5, ground=False)
    phase()
    assert keys() == before
    state(2.5, hand="empty")
    phase()
    assert keys() == before
    if version_id:
        state(2.5, hand="excluded")
        phase()
        assert keys() == before
    state(1.5)
    phase()
    assert keys() == before

    state(2.5)
    assert command("chat-other") == "ok"
    phase()
    assert keys() == before
    assert command("chat-close") == "ok"
    assert command("camera-off") == "ok"
    frame()
    assert command("gui-tick") == "ok"
    texture(0x8513)
    assert keys() == before
    focused = command("trajectory-focus") == "true"
    texture()
    if not focused:
        assert keys() == before
        control("stop")
        frame()
        assert command("graphics-stop") == "ok"
        print(version, "inactive-window gate passed. Windows denied foreground activation")
        return False

    try:
        expect(True, 1, 0)
        assert command("camera-on") == "ok"
        state(1.5)
        texture()
        frame()
        texture()
        expect(True, 1, 0)  # A new swap with the same GUI tick does not release the binding.
        phase()
        expect(False, 1, 1)
        if version_id:
            assert command("panel-window-message 256 160 true") == "0"
            assert command("panel-window-message 256 160 false") == "1"

        state(1.5, z=0.9)
        phase()
        expect(False, 1, 1)
        assert command("module13-forward true") == "ok"
        phase()
        expect(True, 2, 1)

        assert command("chat-other") == "ok"
        control("module13-config -1 1 0 0.025")
        frame()
        expect(not version_id, 2, 2 if version_id else 1)
        blocked = keys()
        frame()
        assert keys() == blocked
        assert command("chat-close") == "ok"

        control("module13-config 5 1 0 0.025")
        if version_id:
            phase()
            expect(True, 3, 2)  # The fallback release cleared the old automatic press.
        control("module13-config -1 1 0 0.025")
        frame()
        presses = 3 if version_id else 2
        releases = 3 if version_id else 2
        expect(False, presses, releases)

        control("module13-config 5 1 0 0.025")
        assert command("module13-forward false") == "ok"
        state(2.5, hand="offhand" if version_id else "main")
        phase()
        expect(True, presses + 1, releases)
        control("stop")
        frame()
        expect(False, presses + 1, releases + 1)
    except MovementFixtureFocusLost as error:
        print(version, f"module #13 window checks skipped because {error}")
        control("stop")
        frame()
        return False
    finally:
        assert command("graphics-stop") == "ok"
    print(version, "edge prediction, sneak binding and disable cleanup passed")
    return True


def check_module7(version, version_id, command, control, present):
    left_press, left_release, right_press = 0x201, 0x202, 0x204

    def settings(flags, right_mode=0, mode=1, rate=18, expected=0):
        control(f"module7-config {flags} {mode} {right_mode} {rate}", expected)

    def frame():
        present("trajectory-frame-no-clear")
        if int(command("trajectory-foreground")) != 3:
            raise MovementFixtureFocusLost("the fixture window lost foreground activation")
        return json.loads(command("module7-messages"))

    def tick(advance=True):
        frame()
        if advance:
            assert command("gui-tick") == "ok"
        assert int(command("secondary-texture 3553")) > 0

    def mouse(down):
        if command(f"module7-mouse {str(down).lower()}") != "true":
            raise MovementFixtureFocusLost("the fixture could not hold its physical left button")
        command("module7-messages")

    def preclude(code, duration=0.18):
        stop = time.monotonic() + duration
        while time.monotonic() < stop:
            assert code not in frame(), (version, code)
            time.sleep(0.01)

    def expect(code):
        stop = time.monotonic() + 2.0
        observed = []
        while time.monotonic() < stop:
            observed.extend(frame())
            if code in observed:
                return
            time.sleep(0.01)
        assert False, (version, code, observed)

    settings(1, expected=3)
    control(f"start {version_id} false")
    settings(-2, expected=1)
    settings(1, rate=0, expected=1)
    if command("trajectory-graphics") != "true":
        control("stop")
        print(version, "module #7 WGL checks skipped because OpenGL 3.3 is unavailable")
        return False
    try:
        assert command("panel-window-prepare") == "true"
        if command("trajectory-focus") != "true" and command("panel-window-focus") != "true":
            raise MovementFixtureFocusLost("Windows denied foreground activation")
        assert command("module7-scene 7.5") == "ok"
        settings(1)
        preclude(left_press)
        mouse(True)
        expect(left_press)
        expect(left_release)
        settings(0)
        assert frame() == [left_press], (version, "restore the physically held left button")
        preclude(left_press)
        mouse(False)

        settings(7)
        tick()
        mouse(True)
        preclude(left_press)
        assert command("module7-hurt 5 0.25 8") == "ok"
        tick()
        preclude(left_press)
        assert command("module7-hurt 5 -0.25 8") == "ok"
        tick(advance=False)
        preclude(left_press)
        tick()
        expect(left_press)
        mouse(False)

        settings(3, right_mode=2)
        assert command("module7-scene 8.1") == "ok"
        assert command("module7-hurt 0 0 8") == "ok"
        assert command("gui-tick") == "ok"
        assert command("hud-depth-clear") == "ok"
        mouse(True)
        preclude(right_press)
        assert command("module7-scene 7.5") == "ok"
        assert command("module7-hurt 0 0 8") == "ok"
        assert command("gui-tick") == "ok"
        assert command("hud-depth-clear") == "ok"
        expect(right_press)
        preclude(right_press)
        mouse(False)
    except MovementFixtureFocusLost as error:
        print(version, f"module #7 window checks skipped because {error}")
        return False
    finally:
        command("module7-mouse false")
        control("stop")
        present("trajectory-frame-no-clear")
        assert command("graphics-stop") == "ok"
    print(version, "module #7 click cadence, fall state, target selection and button restore passed")
    return True


def check_module44(version, version_id, command, control, present):
    def settings(flags, expected=0):
        control(f"module44-config {flags} 5", expected)

    def frame():
        present("trajectory-frame-no-clear")

    def phase(advance=True):
        frame()
        if not int(command("trajectory-foreground")) & 1:
            raise MovementFixtureFocusLost("the fixture window lost foreground activation")
        if advance:
            assert command("gui-tick") == "ok"
        assert int(command("secondary-texture 3553")) > 0

    def mouse(pressed, forwarded):
        message = 0x201 if pressed else 0x202
        control(f"panel-window-message {message} {int(pressed)}", int(forwarded))

    def swing(active, progress, duration=7):
        assert command(f"module44-swing {str(active).lower()} {progress} {duration}") == "ok"

    def expect_swing(active, progress):
        actual = command("module44-swing")
        assert actual == f"{str(active).lower()} {progress}", (version, actual, active, progress)

    def build_hit_count():
        assert command("module44-scene") == "ok"
        assert command("gui-tick") == "ok"
        assert command("hud-depth-clear") == "ok"
        phase()
        assert command("panel-window-hooked") == "true"
        mouse(True, True)
        assert command("module1-hit 1") == "ok"
        phase()
        mouse(True, True)
        assert command("module1-hit 8") == "ok"
        phase()

    settings(3, expected=3)
    control(f"start {version_id} false")
    settings(-2, expected=1)
    if command("trajectory-graphics") != "true":
        control("stop")
        print(version, "module #44 WGL checks skipped because OpenGL 3.3 is unavailable")
        return False
    try:
        assert command("panel-window-prepare") == "true"
        if command("trajectory-focus") != "true" and command("panel-window-focus") != "true":
            raise MovementFixtureFocusLost("Windows denied foreground activation")
        settings(3)
        frame()
        build_hit_count()

        swing(False, 9)
        mouse(True, False)
        expect_swing(False, 9)
        phase(advance=False)
        expect_swing(False, 9)
        phase()
        expect_swing(True, -1)
        mouse(False, False)
        mouse(False, True)

        swing(True, 3, duration=9)
        mouse(True, False)
        phase()
        expect_swing(True, 3)
        swing(True, 3)
        mouse(True, False)
        phase()
        expect_swing(True, -1)

        assert command("module44-crosshair living 5") == "ok"
        phase()
        mouse(True, True)
        assert command("module44-crosshair living 6") == "ok"
        phase()
        mouse(True, False)
        assert command("module44-crosshair nonliving 0") == "ok"
        phase()
        mouse(True, True)

        assert command("module44-crosshair living 6") == "ok"
        phase()
        swing(False, 9)
        mouse(True, False)
        settings(0)
        phase()
        expect_swing(False, 9)
        mouse(True, True)
        mouse(False, True)

        settings(1)
        build_hit_count()
        swing(False, 9)
        mouse(True, False)
        phase()
        expect_swing(False, 9)
        settings(-1)
        phase()
        mouse(True, True)
        mouse(False, True)
    except MovementFixtureFocusLost as error:
        print(version, f"module #44 window checks skipped because {error}")
        return False
    finally:
        control("stop")
        frame()
        assert command("graphics-stop") == "ok"
    print(version, "module #44 input forwarding, swing timing, and crosshair checks passed")
    return True


def check_module38(version, version_id, command, control, present):
    def frame():
        present("trajectory-frame-no-clear")

    def texture(target=0x0DE1):
        assert int(command(f"secondary-texture {target}")) > 0

    def phase():
        frame()
        assert command("gui-tick") == "ok"
        texture()

    def state(hurt, sprint=True, ground=True):
        assert command(f"module38-state {hurt} {str(sprint).lower()} {str(ground).lower()}") == "ok"

    def velocity(x, z):
        actual = command("module38-velocity").split()
        assert tuple(map(float, actual[:3])) == (x, 0.25, z) and actual[3] == "true", actual

    def keys():
        return tuple(map(int, command("module38-keys").split()))

    control("module38-config 1 0 50", 3)
    control(f"start {version_id} false")
    control("module38-config -2 0 50", 1)
    control("module38-config 1 2 50", 1)
    control("module38-config 1 0 NaN", 1)
    control("module38-config 1 0 50")
    assert command("trajectory-graphics") == "true"
    assert command("panel-window-prepare") == "true"
    assert command("module38-scene") == "ok"

    trigger = 9 if version_id else 10
    state(trigger)
    frame()
    assert command("gui-tick") == "ok"
    texture(0x8513)
    velocity(0.5, -0.75)
    texture()
    velocity(0.25, -0.375)
    state(trigger)
    texture()
    velocity(0.5, -0.75)
    phase()
    velocity(0.5, -0.75)  # Held hurt time stays latched on later GUI ticks.
    state(trigger - 1)
    phase()
    control("module38-config 3 0 50")
    state(trigger, sprint=False)
    phase()
    velocity(0.5, -0.75)
    state(trigger)
    phase()
    velocity(0.25, -0.375)

    control("module38-config 5 0 50")
    state(trigger - 1)
    phase()
    state(trigger)
    phase()
    velocity(0.5, -0.75)
    assert command("module38-player") == "ok"
    assert command("gui-tick") == "ok"
    assert command("hud-depth-clear") == "ok"
    state(trigger - 1)
    phase()
    state(trigger)
    phase()
    velocity(0.25, -0.375)

    def attack_gate(flags, age, x, z):
        # Reset the hurt latch with a valid, non-triggering stage before each observation.
        control("module38-config 1 0 50")
        state(trigger - 1)
        phase()
        control(f"module38-config {flags} 0 50")
        state(trigger)
        frame()
        assert command("gui-tick") == "ok"
        timestamp = 0 if age is None else time.time_ns() // 1_000_000 - age
        control(f"tracked-activity {timestamp}")
        texture()
        velocity(x, z)

    attack_gate(25, 0, 0.5, -0.75)  # V1's former switch cannot substitute for module 2.
    control("secondary-config 75")
    attack_gate(9, 1000, 0.5, -0.75)
    attack_gate(9, -1000, 0.5, -0.75)
    attack_gate(9, None, 0.5, -0.75)
    attack_gate(9, 0, 0.25, -0.375)
    attack_gate(25, 0, 0.25, -0.375)
    control("secondary-config -1")
    attack_gate(25, 0, 0.5, -0.75)
    control("tracked-activity 0")

    focused = command("trajectory-focus") == "true"
    control("module38-config 1 1 50")
    before = keys()[:2]
    state(0, ground=False)
    phase()
    assert keys()[:2] == before
    state(0)
    phase()
    if focused:
        wparam = 0 if version_id else 32
        down = 0x00390001 if version_id else 0x001F0001
        assert keys() == (before[0] + 1, before[1], wparam, down), keys()
        texture()
        assert keys()[:2] == (before[0] + 1, before[1])
        state(0, ground=False)
        phase()
        assert keys() == (before[0] + 1, before[1] + 1, wparam, down | 0xC0000000), keys()
        assert command("panel-window-message 256 32 true") == "0"
        assert command("panel-window-message 256 32 false") == "1"
        state(0)
        phase()
        before = keys()[:2]
        control("module38-config -1 1 50")
        frame()
        assert keys() == (before[0], before[1] + 1, wparam, down | 0xC0000000), keys()
        assert command("panel-window-message 256 32 true") == "1"
    else:
        assert keys()[:2] == before

    control("stop")
    frame()
    assert command("graphics-stop") == "ok"
    if focused:
        print(version, "hurt latch, horizontal writes, and jump window routing passed")
    else:
        print(version, "horizontal writes passed. Windows denied foreground activation for the jump checks")
    return focused


def check_interaction_delays(version, version_id, command, control, present):
    def texture(target=0x0DE1):
        assert int(command(f"secondary-texture {target}")) > 0

    def frame():
        present("trajectory-frame-no-clear")

    def next_tick():
        assert command("gui-tick") == "ok"

    def phase():
        depth_tick()
        texture()

    def depth_tick():
        frame()
        next_tick()
        assert command("hud-depth-clear") == "ok"

    def state(hit, progress, use, remaining=0):
        assert command(f"interaction-state {hit} {progress} {use} {remaining}") == "ok"

    def expect(hit, progress, use):
        actual_hit, actual_progress, actual_use = command("interaction-values").split()
        assert (int(actual_hit), float(actual_progress), int(actual_use)) == (hit, progress, use)

    def reset_options_delays():
        assert command("interaction-module28-state") == "ok"

    def expect_options(jump, miss):
        values = command("interaction-module28-values")
        assert values == f"{jump} {miss}", values

    control("interaction-break 1 2 2", 3)
    control("interaction-place 1 1", 3)
    control("interaction-module28 11", 3)
    control(f"start {version_id} false")
    control("interaction-break -2 2 2", 1)
    control("interaction-place -2 1", 1)
    control("interaction-break 1 2 NaN", 1)
    control("interaction-break 1 2 2")
    control("interaction-place 1 1")
    assert command("trajectory-graphics") == "true"
    assert command("tracked-held SNOWBALL") == "ok"
    state(4, 0.125, 4)
    frame()
    next_tick()
    texture(0x8513)
    expect(4, 0.125, 4)
    texture()
    expect(2, 0.25, 1)

    state(4, 0.375, 4)
    next_tick()
    texture()
    expect(4, 0.375, 4)
    frame()
    texture()
    expect(2, 0.625, 1)  # Delta is relative to the sampled 0.125, before writeback.
    state(4, 0.25, 4)
    frame()
    texture()
    expect(4, 0.25, 4)

    control("interaction-break 3 2 2")
    state(4, 0.375, 4, remaining=2)
    phase()
    expect(2, 0.375, 4)  # The break cap precedes the tool gate. Using an item blocks #19.

    state(4, 0.375, 4)
    frame()
    next_tick()
    texture()
    expect(2, 0.375, 4)  # Phase 1 still sees the saved use ticks until the player is captured again.

    assert command("interaction-tool") == "ok"
    state(4, 0.5, 4)
    phase()
    expect(2, 0.625, 4)
    if version_id:
        assert command("interaction-offhand SNOWBALL") == "ok"
        phase()
        expect(2, 0.75, 1)

    control("interaction-break 13 5 2")
    assert command("interaction-bed true") == "ok"
    state(9, 0.75, 0)
    phase()
    expect(9, 0.75, 0)
    assert command("interaction-bed false") == "ok"
    state(9, 0.75, 0)
    phase()
    expect(9, 1, 0)

    control("interaction-break 1 2 2")
    assert command("panel-settings-off") == "ok"
    state(4, 0.125, 0)
    phase()
    expect(4, 0.125, 0)
    assert command("panel-settings-on") == "ok"
    phase()
    expect(2, 0.25, 0)
    control("interaction-break -1 0 0")
    control("interaction-place -1 0")
    state(6, 0.25, 4)
    phase()
    expect(6, 0.25, 4)
    control("interaction-break 1 2 2")
    phase()
    expect(2, 0.375, 4)  # Unsubscribing did not clear the sampled progress.

    control("interaction-module28 -2", 1)
    foreground = command("trajectory-focus") == "true"
    reset_options_delays()
    depth_tick()
    texture()  # Phase 1 records the tick while Options is disabled.
    control("interaction-module28 11")
    frame()
    texture()
    expect_options(9, 11)  # Enabling Options does not replay the tick.

    frame()
    assert command("gui-tick-set 0") == "ok"
    texture(0x8513)
    expect_options(9, 11)
    texture()

    if foreground:
        expect_options(0, 0)
        reset_options_delays()
        frame()
        texture()
        expect_options(9, 11)  # The second observed zero is the same tick.

        for missing, restore in (("inventory-world-off", "inventory-world-on"), ("leave", "enter"),
                                 ("panel-settings-off", "panel-settings-on")):
            assert command(missing) == "ok"
            depth_tick()
            assert command(restore) == "ok"
            reset_options_delays()
            texture()
            expect_options(9, 11)  # The depth snapshot was missing a required reference.

        depth_tick()
        assert command("panel-settings-off") == "ok"
        texture()
        expect_options(0, 0)  # The retained settings still admit Options.
        assert command("panel-settings-on") == "ok"

        reset_options_delays()
        depth_tick()
        assert command("interaction-module28-replace-player") == "ok"
        reset_options_delays()
        texture()
        expect_options(9, 0)
        assert command("interaction-module28-previous-jump") == "0"
        depth_tick()
        texture()
        expect_options(0, 0)  # A changed depth tick retains the replacement player.

        for missing, restore, missing_jump, restored_jump in (
            ("inventory-world-off", "inventory-world-on", 9, 0),
            ("leave", "enter", "null", 9),
        ):
            reset_options_delays()
            frame()
            assert command(missing) == "ok"
            texture()
            expect_options(missing_jump, 11)  # Phase 1 needs a live world and player.
            assert command(restore) == "ok"
            reset_options_delays()
            frame()
            texture()
            expect_options(restored_jump, 0)  # The missing host reset the phase-1 tick to zero.

        depth_tick()
        reset_options_delays()
        assert command("chat-other") == "ok"
        texture()
        expect_options(0, 0)  # The depth snapshot still grants interaction.
        depth_tick()
        reset_options_delays()
        assert command("chat-close") == "ok"
        texture()
        expect_options(9, 11)
        frame()
        assert command("hud-depth-clear") == "ok"
        next_tick()
        texture()
        expect_options(9, 11)  # A depth clear at the same GUI tick keeps the cached permission.
        depth_tick()
        texture()
        expect_options(0, 0)  # The next depth tick observes the closed screen.
    else:
        expect_options(9, 11)

    reset_options_delays()
    control("interaction-module28 -1")
    phase()
    expect_options(9, 11)
    if foreground:
        print(version, "module 28 phase 1, depth snapshot, and disable passed")
    else:
        print(version, "module 28 background gate and disable passed. Foreground activation unavailable.")

    control("stop")
    frame()
    assert command("graphics-stop") == "ok"
    print(version, "break/place JNI writes, texture and GUI ticks, bed/tool/item gates passed")
    return True


def check_bed_labels(version, version_id, command, control, present, *, core=False):
    control("bed-config 0", 3)
    control(f"start {version_id} false")
    control("bed-config 2", 1)
    control("hud-theme 5")
    control("hud-on")
    if core:
        if command("bed-graphics-core") != "true":
            print(version, "the bed-caption test requires an OpenGL 4.2 core WGL context")
            control("stop")
            return False
    else:
        assert command("bed-graphics") == "true"
    materials_supported = command("graphics-compute") == "true"
    graphics_version = command("graphics-version")
    if core:
        assert graphics_version.startswith("4.2") and not materials_supported, graphics_version

    def frame(kind="bed-frame"):
        assert present(kind) == (0.5, 0, 0)
        pixels = json.loads(command("bed-pixels"))
        assert len(pixels) == 10 and min(pixels) >= 0, pixels
        return pixels[:4]

    def check_caption_compute(expected, kind="bed-frame-compute"):
        pixels = frame(kind)
        invocations = int(command("hud-compute-invocations"))
        assert invocations in (-1, expected if materials_supported else 0), (version, expected, invocations)
        return pixels

    def chunks():
        return int(command("bed-chunks"))

    def gui_tick():
        assert command("gui-tick") == "ok"

    def clear(kind="bed-clear"):
        assert command(kind) == "ok"

    def scan(ticks):
        for _ in range(ticks):
            gui_tick()
            assert present("bed-frame") == (0.5, 0, 0)

    def wait_for_pixels(matches, ticks, kind="bed-frame"):
        for _ in range(ticks):
            gui_tick()
            pixels = frame(kind)
            if matches(pixels):
                return pixels
        raise AssertionError((kind, ticks, pixels))

    empty = [0, 0, 0, 0]

    def glyph_scissor_samples(label, expected):
        assert frame("bed-frame-glyph-samples") == expected
        samples = int(command("hud-glyph-samples"))
        # A zero-area scissor also clips final presentation. Count samples so a draw
        # into a cached layer cannot go unnoticed merely because the back buffer is empty.
        assert frame("bed-frame-glyph-scissor") == empty
        return label, samples, int(command("hud-glyph-samples"))

    assert command("bed-scene SINGLE") == "ok"
    assert check_caption_compute(0) == empty
    initial_chunks = chunks()
    assert initial_chunks == 0  # GUI tick zero starts committed.
    assert frame() == empty and chunks() == initial_chunks

    gui_tick()
    clear()
    gui_tick()
    control("bed-config 0")
    assert frame("bed-frame-no-clear") == empty
    assert chunks() == initial_chunks, "first enable resampled an already observed frame"

    gui_tick()
    clear("bed-combined-clear")
    assert chunks() == initial_chunks, "combined clear advanced the bed scan"
    clear()
    sampled_chunks = chunks()
    assert sampled_chunks > initial_chunks, "first pure depth clear did not advance the bed scan"
    gui_tick()
    clear()
    assert chunks() == sampled_chunks, "second pure depth clear advanced the bed scan"
    assert frame("bed-frame-no-clear") == empty
    assert chunks() == sampled_chunks, "swap sampled the newer GUI tick after accepting the depth clear"
    clear()
    assert chunks() > sampled_chunks, "next frame did not sample the newer GUI tick"
    assert frame("bed-frame-no-clear") == empty
    scan(75)
    assert frame() == empty

    assert command("bed-scene PAIRED") == "ok"
    for _ in range(3):
        gui_tick()
        assert frame("bed-frame-no-clear") == empty and chunks() == 0
    bare = wait_for_pixels(lambda pixels: pixels[0] > 0, 2 * 76)
    assert bare[0] > 0 and bare[2] > 0 and bare[3] == 0, bare
    bare_scissor = glyph_scissor_samples("caption", bare)
    if materials_supported:
        assert frame("bed-frame-material-blend") == empty
        assert frame() == bare
    if not core:
        # The final back buffer can be empty even if a glyph draw disabled the test in a cache layer.
        # Count surviving samples across the swap to expose the intermediate draw as well.
        alpha_tested = frame("bed-frame-alpha-test")
        samples = int(command("bed-alpha-samples"))
        assert samples == 0 if version_id else samples > 0, (version, samples)
        assert alpha_tested == (empty if version_id else bare), (version, alpha_tested)
    # The tiny homogeneous divisor keeps depth in range and overflows screen X.
    assert check_caption_compute(64, "bed-frame-nonfinite-compute") == empty
    assert frame() == bare

    assert command("hud-display 4 288") == "ok"
    gui_tick()
    assert frame("bed-frame-nonfinite-compute") == empty
    assert command("hud-display 176 288") == "ok"
    gui_tick()
    # The small frame skips the matrix callback. Restore the viewport without
    # another depth clear to render with the last published matrices.
    retained = frame("bed-frame-no-clear")
    assert retained == bare, (version, retained, bare)
    assert frame() == bare

    # This interior pixel is below the short caption and outside its shadow.
    # Mode 0 presents the bed layer with source alpha. The initial rectangle draw
    # uses SRC_ALPHA (0.15 * 0.8 * 0.64) or inherits ONE (0.15 * 0.8) after immediate text.
    background_y = 156 if version_id == 0 else 188

    def check_background(expected_channel):
        background = int(command(f"bed-pixel 88 {background_y}"))
        assert all(abs(((background >> shift) & 255) - expected_channel) <= 2 for shift in (16, 8, 0)), (
            version, graphics_version, hex(background), expected_channel,
        )

    check_background(20 if materials_supported else 30)
    frame("bed-frame-blend")
    # The row merge disables fixed-function Alpha before final presentation.
    # GL_MAX preserves RGB even where the composited background has zero alpha.
    check_background(38)
    assert frame() == bare

    if not version_id and not core:
        assert command("scene-zero") == "ok"
        # Clear the cached background before drawing with the narrow clip. The scene query
        # widens the clip after capture, so presentation can reveal any out-of-clip writes.
        assert check_caption_compute(64, "bed-frame-nonfinite-compute") == empty
        frame("bed-frame-scissor")
        check_background(0)
        assert frame() == bare

    # Center a visible word in a single caption exceeding the 9,999-byte GPU batch.
    control("bed-config 0 5000")
    oversized = check_caption_compute(0)
    assert (oversized[0] == 0 if materials_supported else oversized[0] > 0) and oversized[2] > 0, oversized

    # Center a single glyph on either side of the 16-bit quad index boundary.
    for padding, immediate_visible in ((16_383, True), (16_384, False)):
        control(f"bed-config 3 {padding}")
        boundary = check_caption_compute(0)
        assert (boundary[0] > 0) == (immediate_visible and not materials_supported), (
            version, graphics_version, padding, boundary,
        )
        assert boundary[2] > 0, (version, graphics_version, padding, boundary)

    control("bed-config 0 -1")
    empty_caption = check_caption_compute(0)
    assert empty_caption[0] == 0 and empty_caption[2] > 0, empty_caption
    check_background(20)

    # Both labels are beyond the 88-unit projection. Only the first box still
    # starts within the 176-pixel rectangle admission bounds.
    primitive_counts = []
    for x in (-16, -36):
        assert command(f"bed-player-x {x} {x}") == "ok"
        gui_tick()
        assert frame("bed-frame-primitives") == empty
        primitive_counts.append(int(command("bed-primitives")))
    assert primitive_counts[1] >= 0 and primitive_counts[0] - primitive_counts[1] == 2, primitive_counts
    assert command("bed-player-x 2 2") == "ok"
    gui_tick()

    control("bed-config 0")
    assert frame() == bare

    gui_tick()
    assert command("render-partial 0") == "ok"
    clear()  # Stage 2 reads the current endpoint at X=2.
    assert command("bed-player-x 104 104") == "ok"
    assert command("render-partial 1") == "ok"
    assert frame("bed-frame-no-clear") == bare
    clear()
    assert command("bed-player-x 2 2") == "ok"
    assert command("render-partial 0") == "ok"
    # Stage 16 first read the previous endpoint at X=104 and retains it for this tick.
    assert frame("bed-frame-no-clear") == empty
    assert command("render-partial 0.5") == "ok"
    gui_tick()
    control("hud-radar 1 0 false 1 64")
    clear()  # Radar warms the shared previous endpoint at X=2 before the swap.
    assert command("bed-player-x 2 104") == "ok"
    control("hud-radar -1 0 false 1 64")
    assert command("render-partial 0") == "ok"
    assert frame("bed-frame-no-clear") == bare
    assert command("bed-player-x 2 2") == "ok"
    assert command("render-partial 0.5") == "ok"
    gui_tick()

    control("bed-config 1")
    distance = check_caption_compute(64)  # The distance and unprotected captions share this workgroup.
    assert distance[0] > 0, distance
    if materials_supported:
        assert distance[1] > bare[1], (bare, distance)
    else:
        # The immediately drawn distance lies behind the translucent label background.
        assert distance[1] == 0 and distance[2] > bare[2], (bare, distance)
    assert frame("bed-frame-no-clear") == distance
    control("hud-theme 15")  # Mode 1 submits both captions through the elements layer.
    overlay = check_caption_compute(64)
    assert overlay[0] > 0 and (overlay[1] if materials_supported else overlay[2]) > 0 and overlay[3] == 0, overlay
    control("hud-theme 5")
    assert frame() == distance

    control("bed-config -1")
    before_disabled = chunks()
    gui_tick()
    clear()
    assert frame("bed-frame-no-clear") == empty and chunks() == before_disabled
    control("bed-config 1")
    assert frame("bed-frame-no-clear") == distance
    assert chunks() == before_disabled  # The disabled dispatcher consumed the tick.
    gui_tick()
    assert frame("bed-frame-no-clear")[0] > 0 and chunks() == before_disabled
    assert frame()[0] > 0 and chunks() > before_disabled

    before_missing = chunks()
    assert command("panel-settings-off") == "ok"
    gui_tick()
    clear()
    assert chunks() == before_missing
    assert command("panel-settings-on") == "ok"
    assert frame("bed-frame-no-clear")[0] > 0
    assert chunks() == before_missing  # Same-tick recovery retains the published list.

    clear()
    assert command("bed-scene EMPTY") == "ok"
    gui_tick()
    assert frame("bed-frame-no-clear")[0] > 0
    assert chunks() == 0, "swap scanned the replacement world after accepting the depth clear"
    wait_for_pixels(lambda pixels: pixels == empty, 4)
    assert chunks() > 0

    control("bed-config 0")
    assert command("bed-scene COVERED") == "ok"
    assert frame() == empty
    covered = wait_for_pixels(lambda pixels: pixels[2] > 0, 2 * 76)
    assert covered[0] == 0, covered
    solid_reads, color_reads = json.loads(command("bed-material-reads"))
    assert color_reads > 0 and solid_reads == 2 * color_reads, (version, solid_reads, color_reads)
    if version_id != 0:
        shell_reads = json.loads(command("bed-shell-reads"))
        wool_states, wool_descriptions, stone_descriptions, stone_states, early_stone_states = shell_reads
        assert wool_descriptions > 0 and wool_states == 0, shell_reads
        assert stone_descriptions == 2 * stone_states and stone_states == solid_reads, shell_reads
        assert early_stone_states == 0, shell_reads
    glyphs = json.loads(command("bed-pixels"))[4:]
    if materials_supported:
        assert covered[1] > 0 and covered[3] > 0, covered
        wool_width, wool_height, wool_runs, block_width, block_height, block_runs = glyphs
        # Presentation doubles the half-resolution layer and samples the original 768x16 icon sheet.
        assert 20 <= wool_width <= 24 and 22 <= wool_height <= 28 and wool_runs == 1, glyphs
        assert 22 <= block_width <= 28 and 24 <= block_height <= 30 and block_runs == 1, glyphs
        # Reverse subtraction leaves zero alpha in the icon layer. The mode-0
        # presentation uses that alpha as the source factor, so RGB adds nothing.
        assert frame("bed-frame-material-blend") == empty
        assert frame() == covered
    else:
        assert covered[1] == covered[3] == 0 and glyphs == [0] * 6, (covered, glyphs)
    covered_scissor = glyph_scissor_samples("material", covered)
    assert all(samples > 0 and clipped == 0 for _, samples, clipped in (bare_scissor, covered_scissor)), (
        version, graphics_version, bare_scissor, covered_scissor,
    )
    assert frame("bed-frame-primitives") == covered
    visible_primitives = int(command("bed-primitives"))
    assert frame("bed-frame-nonfinite-primitives") == empty
    hidden_primitives = int(command("bed-primitives"))
    # Only the two background triangles are absent from the nonfinite frame.
    assert hidden_primitives >= 0 and visible_primitives - hidden_primitives == 2, (
        version, graphics_version, visible_primitives, hidden_primitives,
    )
    if materials_supported:
        assert command("bed-arrow-peer") == "ok"
        control("hud-theme 15")
        control("module3-config 2 0 0")
        control("bed-config -1")
        gui_tick()
        assert frame()[0] > 0
        # Mode 1 preserves the source RGB. Select a visible sample whose alpha is below .1.
        x, y, red, green, blue = json.loads(command("module3-color -1 24"))
        assert x >= 0 and y >= 0 and red > 16 and green == blue == 0, (version, x, y, red, green, blue)
        control("bed-config 0")
        with_materials = frame()
        assert with_materials[1] > 0 and with_materials[3] > 0, (version, with_materials)
        arrow = json.loads(command(f"module3-color {x} {y}"))[2:]
        assert arrow == [red, green, blue], (version, arrow)
        control("module3-config -1 0 0")
        control("hud-theme 5")
    assert command("bed-remove") == "ok"
    scan(3)
    assert frame() == empty
    assert command("bed-scene HIGH") == "ok"
    assert frame() == empty
    # The replacement world can arrive after the cursor passed the target chunk.
    if version_id == 0:
        scan(2 * 76)
        high = frame()
        assert high == empty, high  # Legacy compares the first half of the raw section to zero.
    else:
        high = wait_for_pixels(lambda pixels: pixels[0] > 0, 2 * 76)
        assert high[0] > 0, high
        assert command("bed-storage-scene") == "ok"
        for _ in range(2 * 76):
            gui_tick()
            frame()
            storage_reads = command("bed-storage-reads")
            if storage_reads != "[]":
                break
        expected_storage = "[zero.width, absent.width, absent.raw, absent.size, wool.width, wool.raw, wool.size]"
        assert storage_reads == expected_storage, storage_reads
    control("bed-config -1")
    assert frame() == empty
    control("stop")
    assert frame() == empty
    assert command("graphics-stop") == "ok"
    print(version, graphics_version, "bed lifecycle, caption capacity, background blend and host GL state passed")
    return True


WORLD_BOX_PIXELS = namedtuple(
    "WorldBoxPixels",
    "red left right bottom top red_peak green green_label label_x label_y blue depth",
)


def world_box_pixels(command, present, frame, *, settings_available=True):
    gamma, *hud_pixels = present(frame)
    assert (gamma == 0.5 if settings_available else math.isnan(gamma)) and hud_pixels == [0, 0]
    pixels = WORLD_BOX_PIXELS(*json.loads(command("drops-pixels")))
    assert min(pixels) >= 0 and pixels.depth == 176 * 288, pixels
    return pixels


def check_world_clear_values(command, depth, *, private_clear=False):
    color = [0, 0, 0, 0] if private_clear else [0.125, 0.25, 0.375, 0.5]
    values = json.loads(command("world-clear-result"))
    assert values == [*color, depth], (values, color, depth)


def check_world_rasterizer_discard(version, command, frame, baseline, empty):
    discarded = frame("drops-frame-rasterizer-discard")
    samples = int(command("hud-glyph-samples"))
    assert discarded == empty and samples == 0, (version, baseline, discarded, samples)
    assert frame() == baseline


def check_world_outline_extent(version, command, frame, baseline, empty):
    assert command("world-outline-size 1024 1024") == "ok"
    assert frame() == baseline
    assert command("gui-tick") == "ok"
    # The logical radius is below half a physical texel on both axes.
    pixels = frame()
    assert pixels == empty, (version, baseline, pixels)
    defaults = "319.25 239.5" if version == "1.8.9" else "0 0"
    assert command(f"world-outline-size {defaults}") == "ok"
    assert command("gui-tick") == "ok"
    assert frame() == baseline


def check_dropped_items(version, version_id, command, control, present):
    diamond = 1 << 0
    emerald = 1 << 1
    weapons = 1 << 5

    def settings(enabled=1, box=0, range_=0, axe=False, effect=1, strength=1,
                 categories=diamond | emerald | weapons, expected=0):
        control(f"drops-config {enabled} {box} {range_} {str(axe).lower()} {effect} {strength} {categories}", expected)

    def frame(kind="drops-frame", *, settings_available=True):
        return world_box_pixels(command, present, kind, settings_available=settings_available)

    compute_counts = []

    def compute_frame(expected):
        pixels = frame("drops-frame-compute")
        invocations = int(command("world-compute-invocations"))
        assert invocations in (-1, expected), (version, invocations, expected)
        compute_counts.append(invocations)
        return pixels

    def retained_label_on_clear():
        # Keep phase 14 subscribed while removing the boxes from the label's backdrop.
        control("fireball-warning 0 false true 0 0")
        settings(enabled=0)
        pixels = frame()
        settings()
        control("fireball-warning 0 false false 0 0")
        return pixels

    binds = 0

    def bind_texture(target=0x0DE1):
        nonlocal binds
        binds += 1
        assert int(command(f"secondary-texture {target}")) == binds

    def gui_tick():
        assert command("gui-tick") == "ok"

    def read_depth_tail(kind="drops-frame-depth-tail", *, live_depth=1.0, private_clear=False):
        assert present(kind) == (0.5, 0, 0)
        check_world_clear_values(command, live_depth, private_clear=private_clear)
        pixels = WORLD_BOX_PIXELS(*json.loads(command("drops-pixels")))
        assert min(pixels) >= 0, pixels
        return pixels

    def depth_tail_count():
        pixels = read_depth_tail()
        assert pixels[:-1] == (0,) * 11, pixels
        return pixels.depth

    terminal_depth = {}

    def depth_value_case(label, suffix):
        private_clear = suffix.endswith("far")
        pixels = read_depth_tail(f"drops-frame-depth-tail-{suffix}", live_depth=1.0 if private_clear else 0.625,
                                 private_clear=private_clear)
        terminal_depth[label] = pixels.depth
        return pixels[:-1]

    def check_world_scissor(empty):
        clipped = frame("drops-frame-world-scissor")
        samples = int(command("hud-glyph-samples"))
        assert clipped == empty and samples == 0, (version, clipped, samples)

    settings(expected=3)
    control(f"start {version_id} false")
    settings(enabled=-2, expected=1)
    settings(strength="NaN", expected=1)
    if command("drops-graphics") != "true":
        print(version, "dropped items test requires an OpenGL 3.3 context")
        return False
    compute = command("graphics-compute") == "true"
    assert command("drops-scene") == "ok"
    unsubscribed = depth_tail_count()
    control("trajectory-config 1")  # Enabled with all drawing options disabled.
    trajectory_only = depth_tail_count()
    control("trajectory-config -1")
    control("bed-config 0")
    bed_only = depth_tail_count()
    control("bed-config -1")
    control("fireball-warning 0 false true 0 0")
    warning_only = depth_tail_count()
    assert command("camera-off") == "ok"
    gui_tick()
    camera_missing = depth_tail_count()
    control("fireball-warning 0 false false 0 0")
    assert command("drops-scene") == "ok"
    assert command("gui-tick-set 0") == "ok"
    full_depth = 176 * 288
    outside_scissor = full_depth - (176 - 6) * (288 - 8)
    assert (unsubscribed, camera_missing, trajectory_only, bed_only, warning_only) == (
        outside_scissor, outside_scissor, full_depth, full_depth, full_depth,
    ), (version, unsubscribed, camera_missing, trajectory_only, bed_only, warning_only)

    empty = frame("drops-frame-no-clear")
    assert empty[:-1] == (0,) * 11, empty
    settings()
    assert frame("drops-frame-no-clear") == empty

    bind_texture()  # Stage 17 starts with GUI tick 0 already cached.
    direct = compute_frame(0)
    assert direct.red > 0 and direct.green > 0 and direct.blue == direct.green_label == 0, direct
    assert 10 < direct.left < direct.right < 88 and 110 < direct.bottom < direct.top < 240, direct
    assert 112 <= direct.red_peak <= 118, direct  # Red blended with alpha 0.45 over black.
    masked = frame("drops-frame-color-mask")
    assert masked[:6] == direct[:6] and masked.green == masked.blue == 0, (version, masked, direct)
    assert depth_value_case("warm direct", "host") == direct[:-1]
    assert command("hud-display 132 216") == "ok"
    gui_tick()
    resized = depth_value_case("resized direct", "repeat-far")
    cold = WORLD_BOX_PIXELS(*resized, terminal_depth["resized direct"])
    assert 0 < cold.red < direct.red and 0 < cold.green < direct.green, (direct, cold)
    assert cold.right < direct.right and cold.top < direct.top, (direct, cold)
    assert cold.blue == cold.green_label == 0 and 112 <= cold.red_peak <= 118, cold
    # The second pure-depth clear in the frame sees the preceding clear values.
    continued_clear = json.loads(command("world-repeat-depth-clear-result"))
    assert continued_clear == [[0, 0, 0, 0, 1.0]] * 2, (version, continued_clear)
    assert depth_value_case("same resized dimensions", "host") == direct[:-1]
    assert command("hud-display 176 288") == "ok"
    gui_tick()
    control("hud-theme 5")  # Allocate the resized shared targets during stage 16 with no overlay content.
    control("hud-on")
    assert frame("drops-frame-no-clear") == empty
    control("hud-off")
    assert depth_value_case("HUD prewarmed direct", "host") == direct[:-1]
    check_world_scissor(empty)
    if version == "1.8.9":
        assert frame("drops-frame-alpha") == direct
        assert frame("drops-frame-alpha-off") == direct
    assert frame("drops-frame-glyph-blend") == empty  # Reverse subtract also applies before any label publication.
    assert frame("drops-frame-cull-all") == empty
    check_world_rasterizer_discard(version, command, frame, direct, empty)
    gui_tick()
    bind_texture(0x8513)  # A cube-map bind leaves stage 17 unarmed.
    assert frame() == direct
    bind_texture()
    labeled = compute_frame(64 if compute else 0)
    if compute:
        assert labeled[:6] == direct[:6] and labeled.green >= direct.green and labeled.green_label > 0, (direct, labeled)
        assert 100 < labeled.label_x < 160 and 140 < labeled.label_y < 230, labeled
    else:
        assert labeled == direct
    assert compute_frame(64 if compute else 0) == labeled  # Dispatch again from the retained glyph record.
    assert frame("drops-frame-depth") == direct  # The occluder affects the label and preserves both boxes.
    # Host depth writes are off. The occluder still affects the label, then the world tail
    # clears depth inside the inherited scissor and returns with host writes disabled.
    assert frame("drops-frame-depth-tail") == direct
    assert frame("drops-frame-glyph-winding") == direct
    assert frame("drops-frame-glyph-blend") == empty
    assert frame() == labeled
    assert frame("drops-frame-no-clear") == empty
    label_on_clear = retained_label_on_clear()
    if compute:
        assert label_on_clear.red == label_on_clear.blue == 0 and label_on_clear.green_label > 0, label_on_clear
    else:
        assert label_on_clear == empty

    assert command("drops-world-empty") == "ok"
    assert frame() == labeled  # World identity does not change the age key.
    assert command("drops-tick") == "ok"
    assert frame() == labeled  # Stage 14 keeps the age sampled at this GUI tick.
    gui_tick()
    label_only = frame()
    assert label_only == label_on_clear, (label_only, label_on_clear)
    settings(enabled=0)
    gui_tick()
    bind_texture()
    assert compute_frame(0) == empty
    settings()
    bind_texture()
    assert frame() == label_only  # The tick observed while disabled cannot publish on re-enable.
    control("blocks-config 1 0 7 1 1 false")  # Keep stage 14 subscribed in the empty world.
    settings(enabled=0)
    assert frame() == label_only
    gui_tick()
    bind_texture()
    assert frame() == empty
    control("blocks-config -1 0 7 1 1 false")
    settings()
    assert frame() == empty
    assert command("drops-scene") == "ok"
    gui_tick()
    assert frame() == direct  # Rebuild when age decreases to the new player's starting age.
    bind_texture()
    assert frame() == labeled

    # These matrix captures subscribe to phase 14 even while the HUD is off.
    for enable, disable in (("bed-config 0", "bed-config -1"),
                            ("fireball-warning 0 false true 0 0", "fireball-warning 0 false false 0 0")):
        control(enable)
        settings(enabled=0)
        assert frame() == label_only, enable
        gui_tick()
        bind_texture()
        assert frame() == empty, enable
        control(disable)
        settings()
        assert frame() == direct  # The empty publication persists after switching subscribers again.
        gui_tick()
        bind_texture()
        assert frame() == labeled

    control("player-tags-config 0 8")
    assert frame() == labeled
    control("player-tags-config -1 8")
    assert frame() == direct  # Disabling name tags publishes an empty shared glyph batch.
    gui_tick()
    bind_texture()
    assert frame() == labeled

    assert command("leave") == "ok"
    bind_texture()
    assert frame() == labeled  # The player wrapper is retained until the next observed depth tick.
    assert command("enter") == "ok"
    assert command("drops-scene") == "ok"
    assert command("drops-world-empty") == "ok"
    assert frame() == labeled  # A different player with the cached age reuses both batches.
    assert command("inventory-world-off") == "ok"
    assert frame() == labeled
    assert command("inventory-world-on") == "ok"
    assert frame() == labeled
    assert command("panel-settings-off") == "ok"
    assert frame(settings_available=False) == labeled
    gui_tick()
    assert frame(settings_available=False) == empty
    assert command("panel-settings-on") == "ok"
    assert frame() == empty
    gui_tick()
    assert frame() == labeled
    assert command("drops-scene") == "ok"

    assert command("drops-move") == "ok"
    assert frame() == labeled
    assert command("drops-tick") == "ok"
    gui_tick()
    moved = frame()
    assert moved.left < labeled.left and moved.right < labeled.right, moved
    assert retained_label_on_clear() == label_on_clear
    assert command("drops-zero-count") == "ok"
    assert command("drops-tick") == "ok"
    gui_tick()
    frame()
    assert retained_label_on_clear() == label_on_clear
    gui_tick()
    bind_texture()
    assert frame().green_label == 0

    settings(box=1, categories=diamond)
    assert command("drops-tick") == "ok"
    gui_tick()
    outline = frame()
    assert 0 < outline.red < moved.red / 2 and outline.green == outline.blue == 0, (moved, outline)
    assert depth_value_case("warm immediate outline", "far") == outline[:-1]
    assert frame("drops-frame-glyph-blend") == empty
    assert frame("drops-frame-cull-all") == empty
    check_world_rasterizer_discard(version, command, frame, outline, empty)
    check_world_outline_extent(version, command, frame, outline, empty)
    settings(effect=0, categories=diamond)
    effect = frame()
    assert effect.red > outline.red and effect.green == effect.blue == 0, (outline, effect)
    check_world_scissor(empty)
    assert frame("drops-frame-glyph-blend") == empty
    assert frame("drops-frame-cull-all") == empty
    check_world_rasterizer_discard(version, command, frame, effect, empty)
    if version == "1.8.9":
        assert frame("drops-frame-alpha") == effect
    subviewport = frame("drops-frame-subviewport")
    assert subviewport.red > 0 and (subviewport.left < 60 or subviewport.right >= 84), subviewport
    assert frame() == effect  # The shifted viewport neither leaks nor changes the physical-size cache key.
    assert command("hud-display 4 288") == "ok"
    gui_tick()
    assert frame() == empty  # A small physical target aborts before consuming the previous frame's deferred clear.
    assert command("hud-display 177 288") == "ok"
    settings(box=1, categories=diamond)
    gui_tick()
    resized_outline = frame("drops-frame-subviewport")  # The admitted frame has no deferred contribution.
    assert resized_outline.red > 0 and resized_outline.green == resized_outline.blue == 0, resized_outline
    assert command("hud-display 176 288") == "ok"
    settings(effect=0, categories=diamond)
    gui_tick()
    assert frame() == effect

    settings(categories=diamond)
    after_effect = depth_value_case("direct after deferred", "far")
    assert after_effect[0] > 0 and depth_value_case("direct after deferred clear", "host") == after_effect
    assert all(depth == full_depth for depth in terminal_depth.values()), (version, terminal_depth)

    settings(range_=1)
    assert command("drops-tick") == "ok"
    gui_tick()
    assert frame() == empty
    settings(axe=True, categories=weapons)
    assert command("drops-tick") == "ok"
    gui_tick()
    axes = frame()
    assert axes.red == axes.green == 0 and axes.blue > 0, axes
    assert command("chat-other") == "ok"
    assert frame() == axes
    assert command("chat-close") == "ok"
    assert frame() == axes
    settings(enabled=0)
    assert frame() == empty
    settings(axe=True, categories=weapons)
    assert frame() == axes
    settings(enabled=-1)
    assert frame() == empty
    if compute:
        assert command("drops-scene") == "ok"
        assert command("drops-add-coincident-label") == "ok"
        assert command("drops-tick") == "ok"
        settings(categories=diamond | emerald)
        gui_tick()
        bind_texture()

        def glyph_depth_samples(kind):
            frame(kind)
            return int(command("hud-glyph-samples"))

        # GL_LESS rejects the second coincident glyph only once the first writes depth.
        direct_read_only = glyph_depth_samples("drops-frame-glyph-depth")
        direct_writable = glyph_depth_samples("drops-frame-glyph-depth-write")
        assert direct_read_only > direct_writable > 0, (version, direct_read_only, direct_writable)
        settings(box=1, categories=diamond | emerald)
        outline_read_only = glyph_depth_samples("drops-frame-glyph-depth")
        outline_writable = glyph_depth_samples("drops-frame-glyph-depth-write")
        assert outline_read_only == outline_writable > 0, (version, outline_read_only, outline_writable)
        settings(enabled=-1)
    control("stop")
    assert frame() == empty
    assert command("graphics-stop") == "ok"
    labels = "label publication and depth" if compute else "quantity glyph capability gating"
    print(version, f"dropped item box styles, {labels}, category controls and GL state passed WGL checks")
    if compute_counts[0] >= 0:
        print(version, "world glyph compute invocations at admission, publication, reuse and clear", compute_counts)
    return True


def check_block_highlights(version, version_id, command, control, present):
    def settings(enabled=1, box=0, span=7, effect=1, strength=1, validate=False, expected=0):
        control(f"blocks-config {enabled} {box} {span} {effect} {strength} {str(validate).lower()}", expected)

    def frame(kind="drops-frame-depth-write"):
        return world_box_pixels(command, present, kind)

    def gui_tick():
        assert command("gui-tick") == "ok"

    def chunks():
        return int(command("bed-chunks"))

    def framebuffers(variant="", *, private_clear=False):
        suffix = f"-{variant}" if variant else ""
        assert present(f"drops-frame-world-fbo{suffix}") == (0.5, 0, 0)
        check_world_clear_values(command, 1.0 if private_clear else 0.625, private_clear=private_clear)
        values = json.loads(command("world-fbo-result"))
        assert len(values) == 15 and values[0] == 1 and min(values) >= 0, (version, values)
        expected_cull = int(variant not in ("no-clear", "rejected"))
        assert values[13:] == [expected_cull, expected_cull], (version, variant, values)
        ambient, main, read = (values[index:index + 4] for index in (1, 5, 9))
        assert read == [0, 0, 250, 250], (version, values)
        return ambient, main

    settings(expected=3)
    control(f"start {version_id} false")
    settings(enabled=-2, expected=1)
    settings(strength="NaN", expected=1)
    if command("drops-graphics") != "true":
        print(version, "block highlights test requires an OpenGL 3.3 context")
        return False
    assert command("bed-scene PAIRED") == "ok"
    empty = frame("drops-frame-no-clear")
    assert empty[:-1] == (0,) * 11, empty
    settings()
    assert frame() == empty and chunks() == 0
    gui_tick()
    assert frame("drops-frame-combined") == empty and chunks() == 0

    assert frame() == empty
    first_batch = 25 if version_id == 0 else 13
    assert chunks() == first_batch
    assert command("drops-tick") == "ok"
    assert frame() == empty and chunks() == first_batch

    settings(enabled=-1)
    gui_tick()
    assert frame() == empty and chunks() == first_batch
    settings()
    assert frame() == empty and chunks() == first_batch

    assert command("bed-scene PAIRED") == "ok"
    assert frame() == empty and chunks() == 0
    assert command("panel-settings-off") == "ok"
    gui_tick()
    gamma, fps, notice = present("drops-frame")
    assert math.isnan(gamma) and (fps, notice) == (0, 0) and chunks() == 0
    assert command("panel-settings-on") == "ok"
    assert frame() == empty and chunks() == 0

    batch_count = 2 if version_id == 0 else 4
    for _ in range(batch_count - 2):
        gui_tick()
        assert frame() == empty
    gui_tick()
    solid = frame()
    assert chunks() == 49 - first_batch
    assert solid.red > 0 and solid.green == solid.blue == 0, solid
    assert 60 < solid.left < solid.right < 120 and 90 < solid.bottom < solid.top < 180, solid
    assert frame("drops-frame-glyph-blend") == empty
    check_world_rasterizer_discard(version, command, frame, solid, empty)
    # The block source has a depth attachment, so the terminal clear uses 1.0.
    assert frame("drops-frame-depth-tail-far") == solid
    check_world_clear_values(command, 1.0, private_clear=True)
    assert frame("drops-frame-no-clear") == empty
    assert frame("drops-frame-block-offset") == empty  # The separate bed list inherits the positive offset.
    assert frame("drops-frame-cull-all") == empty
    assert frame("drops-frame") == solid

    # Changing only projected Z leaves the block geometry on the same pixels.
    # A masked source clear keeps the primed depth. Even the accepted near draw
    # must leave that depth unchanged. A writable clear then admits the far draw.
    farther = frame("drops-frame-depth-far")
    nearer = frame("drops-frame-depth-near")
    retained = frame("drops-frame")
    writable = frame("drops-frame-depth-far-write")
    assert (farther, nearer, retained, writable) == (empty, solid, solid, solid), (
        version, farther, nearer, retained, writable,
    )

    settings(box=1)
    outline = frame()
    assert 0 < outline.red < solid.red and outline.green == outline.blue == 0, (solid, outline)
    settings(effect=0)
    effect = frame()
    assert effect.red > 0 and effect.green == effect.blue == 0 and effect != solid, (solid, effect)
    assert frame("drops-frame-glyph-blend") == empty
    assert frame() == effect
    settings(effect=2)
    assert frame() == solid and chunks() == 49 - first_batch
    settings(effect=0)
    assert frame() == effect

    settings(box=1)
    assert frame() == outline
    ambient, main = framebuffers(private_clear=True)
    # The private source pop selects the reported main target for the outline and depth tail.
    assert ambient == [0, 0, 250, 250] and main[0] > 0 and main[1:] == [0, 1000, 250], (
        version, ambient, main,
    )
    ambient, main = framebuffers("no-clear")
    assert ambient == main == [0, 0, 250, 250], (version, ambient, main)
    assert command("hud-display 4 288") == "ok"
    gui_tick()
    ambient, main = framebuffers("rejected")
    assert ambient == [0, 0, 625, 250] and main == [0, 0, 250, 250], (version, ambient, main)
    assert command("hud-display 176 288") == "ok"
    gui_tick()
    assert frame() == outline

    for effect_mode in (1, 0):
        settings(box=1, effect=effect_mode)
        for stencil in ("never", "always"):
            ambient, main = framebuffers(f"stencil-{stencil}", private_clear=True)
            assert ambient == [0, 0, 250, 250] and main[1:] == [0, 1000, 250], (
                version, effect_mode, stencil, ambient, main,
            )
            assert (main[0] > 0) == (stencil == "always"), (version, effect_mode, stencil, main)

    settings()
    assert command("blocks-add-drop") == "ok"
    settings(enabled=0)
    control("drops-config 1 0 0 false 1 1 2")
    gui_tick()
    assert frame("drops-frame").green > 0
    ambient, main = framebuffers()
    # Without a private push/pop, direct geometry stays on the ambient draw target.
    assert ambient[0] == 0 and ambient[1] > 0 and ambient[2:] == [250, 250] and main == [0, 0, 625, 250], (
        version, ambient, main,
    )
    for stencil in ("never", "always"):
        ambient, main = framebuffers(f"stencil-{stencil}")
        assert ambient[0] == 0 and ambient[2:] == [250, 250] and main == [0, 0, 625, 250], (
            version, stencil, ambient, main,
        )
        assert (ambient[1] > 0) == (stencil == "always"), (version, stencil, ambient)
    assert command("hud-display 177 288") == "ok"
    gui_tick()
    ambient, main = framebuffers(private_clear=True)
    # Cold target creation leaves the same main binding as an explicit private pop.
    assert ambient == [0, 0, 250, 250] and main[0] == 0 and main[1] > 0 and main[2:] == [1000, 250], (
        version, ambient, main,
    )
    assert command("hud-display 176 288") == "ok"
    gui_tick()
    control("drops-config -1 0 0 false 0 1 0")
    settings()
    handoff_reads = []
    for draw_blocks in (False, True):
        assert frame().red == solid.red  # Prime the shared source with near block depth.
        settings(enabled=int(draw_blocks))
        control("drops-config 1 1 0 false 1 1 2")
        gui_tick()
        handoff = frame("drops-frame")
        assert handoff.green > 0, (version, draw_blocks, handoff)
        control("drops-config -1 0 0 false 0 1 0")
        settings()
        # The farther box is admitted only if the preceding drop clear replaced the primed depth.
        handoff_reads.append(frame("drops-frame-depth-far"))
    assert [result.red for result in handoff_reads] == [0, solid.red], (version, handoff_reads)

    settings(box=1)
    outline = frame()
    assert outline.red > 0, outline
    check_world_outline_extent(version, command, frame, outline, empty)
    settings(effect=0)

    control("drops-config 1 0 0 false 0 1 2")
    gui_tick()
    shared = frame()
    assert shared.red > 0 and shared.green > 0 and shared.blue == 0, shared
    assert frame("drops-frame-glyph-blend") == empty
    assert frame() == shared
    settings(enabled=-1)
    drops = frame()
    assert drops.red == drops.blue == 0 and drops.green > 0, drops
    control("drops-config -1 0 0 false 0 1 0")
    assert frame() == empty

    settings(span=3, validate=True)
    if version_id:
        assert command("blocks-storage-trace") == "ok"
    gui_tick()
    assert frame() == empty
    if version_id:
        assert command("blocks-storage-reads") == "[blocks.width, blocks.raw, blocks.size]"
        assert command("blocks-storage-trace") == "ok"
    gui_tick()
    validated = frame()
    assert validated.red > 0 and validated.green == validated.blue == 0, validated
    if version_id:
        assert command("blocks-storage-reads") == "[blocks.width, blocks.raw, blocks.size]"
    settings(enabled=0)
    assert frame() == empty
    settings(span=3, validate=True)
    assert frame() == validated
    assert command("bed-scene EMPTY") == "ok"
    assert frame() == validated and chunks() == 0
    gui_tick()
    assert frame() == empty
    control("stop")
    assert frame() == empty

    for scene, mixed in (("OBSIDIAN", False), ("MIXED_BLOCKS", True)):
        control(f"start {version_id} false")
        settings(span=3)
        assert command(f"bed-scene {scene}") == "ok"
        for _ in range(4):
            gui_tick()
            visible = frame()
            if visible.blue > 0:
                break
        assert visible.blue > 0 and (visible.red > 0) == mixed and visible.green == 0, (scene, visible)
        masked = frame("drops-frame-block-offset")
        # The ordinary obsidian list inherits the positive offset. When both
        # lists exist, the bed list uses its own negative offset and remains visible.
        assert masked.blue == masked.green == 0 and (masked.red > 0) == mixed, (version, scene, visible, masked)
        assert frame() == visible
        control("stop")
        assert frame() == empty

    if version_id:
        def validate_backing_array(mutate):
            control(f"start {version_id} false")
            settings(span=3, validate=True)
            assert command("blocks-storage-live-scene") == "ok"
            gui_tick()
            assert frame() == empty
            action = "blocks-storage-live-mutate" if mutate else "blocks-storage-live-arm"
            assert command(action) == "ok"
            gui_tick()
            result = frame()
            assert command("blocks-storage-live-read") == "true"
            control("stop")
            assert frame() == empty
            return result

        unchanged = validate_backing_array(False)
        changed = validate_backing_array(True)
        assert 0 < changed.red < unchanged.red, (unchanged, changed)

    assert command("graphics-stop") == "ok"
    print(version, "block scan lifecycle, same-tick effects, shared composition and GL state passed WGL checks")
    return True


class PositionTrailFocusLost(Exception):
    pass


class NativeDelayFocusLost(Exception):
    pass


def check_native_delays(version, version_id, command, control, present):
    configured_delay = 275
    hold_millis = 60_000
    timed = 0
    pass_through = 2

    def expect(held=0, mode=timed, delay=0, *, status=0, invalid_output=False):
        action = "native-delay-invalid-query" if invalid_output else "native-delay-query"
        expected = [status, 255, status, -1, -1] if status else [0, held, 0, mode, delay]
        actual = json.loads(command(action))
        assert actual == expected, (action, actual, expected)

    def backtrack(flags=1, hold=hold_millis, minimum=0, expected=0):
        control(f"native-delay-backtrack {flags} {hold} {minimum} 7", expected)

    def lag_range(flags=1, expected=0):
        control(f"native-delay-lag-range {flags} {configured_delay}", expected)

    def step(action):
        assert command(action) == "ok", action

    def swap(*, settings_available=True):
        gamma, = present("swap")
        assert gamma == 0.5 if settings_available else math.isnan(gamma), gamma

    def foreground():
        if (int(command("trajectory-foreground")) & 1) == 0:
            raise NativeDelayFocusLost

    def expect_foreground(held=0, mode=timed, delay=0):
        foreground()
        expect(held, mode, delay)

    backtrack(expected=3)
    lag_range(expected=3)
    expect(status=3)
    control(f"start {version_id} false")
    expect()
    expect(status=1, invalid_output=True)
    backtrack(flags=-2, expected=1)
    backtrack(minimum="NaN", expected=1)
    lag_range(flags=-2, expected=1)
    expect()

    if command("trajectory-graphics") != "true":
        control("stop")
        swap()
        print(version, "native delay ABI checks passed. WGL context unavailable")
        return False

    try:
        step("native-delay-scene")
        backtrack()
        lag_range()
        expect(mode=pass_through)  # No current swap has granted input permission.

        step("chat-other")
        step("gui-tick")
        swap()
        step("hud-depth-clear")
        expect(mode=pass_through)
        swap()
        step("chat-close")
        backtrack(flags=-1)
        lag_range(flags=0)
        expect()
        backtrack()
        lag_range()

        assert command("panel-window-prepare") == "true"
        if command("trajectory-focus") == "true" or command("panel-window-focus") == "true":
            try:
                step("gui-tick")
                swap()
                expect_foreground()  # The swap observes the tick but cannot sample either module.
                step("hud-combined-clear")
                swap()
                expect_foreground()
                step("hud-depth-clear")
                expect_foreground(delay=configured_delay)

                step("native-delay-peer 5")
                step("gui-tick")
                step("hud-depth-clear")
                expect_foreground(delay=configured_delay)  # A second depth clear in this frame is ignored.
                swap()
                expect_foreground(delay=configured_delay)
                step("hud-depth-clear")
                expect_foreground(held=1, delay=configured_delay)

                backtrack(hold=0)
                expect_foreground(held=1, delay=configured_delay)
                time.sleep(0.025)
                swap()
                expect_foreground(delay=configured_delay)  # Stage 3 expires the read gate on a swap without depth.

                step("position-trail-timers 100 0 9")
                step("panel-settings-off")
                step("gui-tick")
                step("hud-depth-clear")
                expect_foreground(delay=configured_delay)
                swap(settings_available=False)
                step("panel-settings-on")
                step("hud-depth-clear")
                expect_foreground(delay=configured_delay)  # Missing settings consumed the changed tick.
                swap()
                step("gui-tick")
                step("hud-depth-clear")
                for _ in range(5):
                    expect_foreground(mode=pass_through)
                expect_foreground()

                step("position-trail-timers 100 0 0")
                backtrack()
                step("native-delay-peer 6")
                step("gui-tick")
                swap()
                step("hud-depth-clear")
                expect_foreground(held=1, delay=configured_delay)
                backtrack(flags=-1)
                lag_range(flags=0)
                expect_foreground()

                backtrack()
                lag_range()
                swap()
                step("hud-depth-clear")
                expect_foreground()
                step("gui-tick")
                swap()
                step("hud-depth-clear")
                expect_foreground(delay=configured_delay)
                print(version, "native delay depth admission, tick gates, expiry, and disable passed")
            except NativeDelayFocusLost:
                print(version, "native delay foreground checks interrupted by loss of Windows focus")
        else:
            swap()
            expect(mode=pass_through)
            print(version, "native delay foreground checks skipped because Windows denied activation")
    finally:
        step("panel-settings-on")
        control("stop")
        expect(status=6)
        swap()
        expect(status=3)
        assert command("graphics-stop") == "ok"
    print(version, "native delay settings validation, input rejection, and stop passed")
    return True


def check_position_trail(version, version_id, command, control, present):
    if command("trajectory-graphics") != "true":
        print(version, "position trail test requires an OpenGL 3.3 context")
        return False
    assert command("panel-window-prepare") == "true"
    if command("trajectory-focus") != "true":
        print(version, "position trail test requires foreground activation")
        assert command("graphics-stop") == "ok"
        return False

    for attempt in range(2):
        try:
            check_position_trail_capture(version, version_id, command, control, present)
        except PositionTrailFocusLost as loss:
            print(version, "position trail fixture lost foreground", loss)
            control("stop")
            assert present("trajectory-frame") == (0.5, 0, 0)
            assert command("panel-window-hooked") == "false"
            if attempt == 0 and command("trajectory-focus") == "true":
                continue
            assert command("graphics-stop") == "ok"
            return False
        assert command("graphics-stop") == "ok"
        print(version, "position trail modes, optional gates, world reset and direct/outline passed WGL checks")
        return True


def check_position_trail_capture(version, version_id, command, control, present):
    key = 0x87  # F24.
    empty = [0, 0]

    def require_foreground(operation, *, after_swap=False):
        state = int(command("trajectory-foreground"))
        if not (state & 1) or (after_swap and not (state & 2)):
            raise PositionTrailFocusLost((operation, state))

    def settings(mode=1, effect=1, show=True, blue=False, exclude=False, activation=key, expected=0):
        control(f"position-trail-config {mode} {activation} 400 {effect} {str(show).lower()} "
                f"{str(blue).lower()} {str(exclude).lower()}", expected)

    def policy(flags, delay_millis=0, expected=0):
        control(f"position-trail-policy {flags} {delay_millis}", expected)

    def key_event(down, activation=key, repeated=False):
        operation = f"{'keydown' if down else 'keyup'} {activation:#x}"
        require_foreground(f"before {operation}")
        control(f"panel-window-message {0x100 if down else 0x101} {activation} {str(repeated).lower()}", 1)
        require_foreground(f"after {operation}")

    def frame(clear=True, *, focused=True, kind=None):
        if focused:
            require_foreground("before swap")
        assert present(kind or ("trajectory-frame" if clear else "trajectory-frame-no-clear")) == (0.5, 0, 0)
        pixels = json.loads(command("trajectory-pixels"))
        assert min(pixels) >= 0, pixels
        if focused:
            require_foreground("after swap", after_swap=True)
        return pixels

    def phase6(delay=0.065):
        time.sleep(delay)
        frame()
        return frame()

    def advance_gui_tick():
        assert command("gui-tick") == "ok"

    def move(x, z, *, tick=True):
        assert command(f"position-trail-move {x} {z}") == "ok"
        if tick:
            advance_gui_tick()

    def counters(age, last_attack, hurt, *, tick=True):
        assert command(f"position-trail-timers {age} {last_attack} {hurt}") == "ok"
        if tick:
            advance_gui_tick()

    def scene():
        assert command("position-trail-scene") == "ok"
        advance_gui_tick()

    def name_reads():
        return json.loads(command("position-trail-name-reads"))

    def toggle_on():
        key_event(True)
        key_event(False)
        assert phase6() == empty

    require_weapon, alternate, recent_attack, cancel_on_hurt, allow_axe = (1, 2, 4, 8, 16)
    settings(expected=3)
    policy(require_weapon, expected=3)
    control(f"start {version_id} false")
    settings(mode=5, expected=1)
    settings(activation=256, expected=1)
    policy(-2, expected=1)
    settings()
    scene()
    assert frame() == empty
    assert frame() == empty
    assert command("panel-window-hooked") == "true"
    key_event(True, activation=key - 1)
    assert phase6() == empty
    key_event(True)
    assert phase6() == empty
    move(1.1, -3.25, tick=False)
    assert phase6(0.30) == empty  # The first sample's XYZ still belong to this GUI tick.
    advance_gui_tick()
    direct = phase6(0.30)
    assert direct[0] > 0 and direct[1] == 0, (version, direct, command("panel-window-hooked"))
    assert frame(clear=False) == empty
    assert frame(kind="trajectory-frame-reverse-blend") == empty
    assert frame() == direct
    settings(effect=0, blue=True)
    outline = frame()
    assert outline[0] == 0 and outline[1] > 0, outline
    assert frame(kind="trajectory-frame-reverse-blend") == empty
    assert frame() == outline
    check_trail_outline_resolution(version, command, lambda kind: frame(kind=kind), advance_gui_tick)
    settings(effect=0, show=False, blue=True)
    assert frame() == empty
    settings(effect=1)
    assert frame() == direct
    key_event(False)
    assert phase6() == empty

    settings(mode=2)
    scene()
    assert phase6() == empty
    key_event(True, repeated=True)
    assert phase6() == empty
    key_event(True)
    assert phase6() == empty
    key_event(False)
    key_event(True, repeated=True)
    move(0.9, -3.4)
    assert phase6(0.30)[0] > 0
    key_event(True)
    assert phase6() == empty

    move(-1.0, -2.8)
    key_event(True)
    assert phase6() == empty
    move(0.9, -3.4)
    restarted = phase6(0.30)
    assert restarted[0] > 0, (version, restarted)
    if version_id:
        settings(mode=2, show=False)
        assert command("position-trail-position-off") == "ok"
        advance_gui_tick()
        assert phase6(0.30) == empty
        move(0.9, -3.4)
        settings(mode=2)
        assert phase6()[0] > 0  # Hiding the trail skips the otherwise unavailable XYZ read.
    scene()
    assert phase6() == empty
    move(1.0, -3.1)
    assert phase6(0.30) == empty

    scene()
    settings(mode=3, exclude=True)
    counters(0, 0, 0)
    assert command("position-trail-peer") == "ok"
    control("radar-roster-name true Fixture")
    assert phase6() == empty
    assert command("position-trail-peer") == "ok"
    assert phase6() == empty
    local, first, second = name_reads()
    assert local == 0 and first > 0 and second == 0, (local, first, second)
    assert command("gui-tick") == "ok"
    move(0.9, -3.4)
    assert phase6(0.30) == empty
    move(-1.0, -2.8)
    excluded = name_reads()
    assert excluded[0] == 0 and excluded[1] > first and excluded[2] > 0, excluded
    control("radar-roster-name false Fixture")
    control("radar-roster-name true Decoy")
    assert phase6() == empty
    matched = [0, excluded[1] + 1, excluded[2]]
    assert name_reads() == matched
    move(0.9, -3.4)
    assert phase6(0.30)[0] > 0
    assert name_reads() == matched
    counters(10, 0, 2, tick=False)
    assert phase6()[0] > 0  # The retained hurt counter doesn't see the mutation yet.
    advance_gui_tick()
    assert phase6() == empty
    assert name_reads() == matched
    control("radar-roster-name false Decoy")

    scene()
    settings(mode=4)
    counters(10, 7, 3)
    assert phase6() == empty
    move(0.9, -3.4)
    assert phase6(0.30) == empty
    move(-1.0, -2.8)
    counters(10, 6, 4)
    assert phase6() == empty
    move(0.9, -3.4)
    assert phase6(0.30)[0] > 0
    counters(10, 7, 4)
    assert phase6() == empty

    settings(mode=2)
    policy(require_weapon)
    scene()
    assert command("tracked-held SNOWBALL") == "ok"
    assert phase6() == empty
    toggle_on()
    move(0.9, -3.4)
    assert phase6(0.30) == empty
    move(-1.0, -2.8)
    assert command("tracked-held SWORD") == "ok"
    assert phase6() == empty
    move(0.9, -3.4)
    assert phase6(0.30)[0] > 0
    assert command("tracked-held AXE") == "ok"
    assert phase6() == empty

    policy(require_weapon | allow_axe)
    assert phase6() == empty
    move(-1.0, -2.8)
    assert phase6(0.30) == empty  # Losing the weapon cleared the toggle.
    toggle_on()
    move(0.9, -3.4)
    axe_trail = phase6(0.30)
    assert axe_trail[0] > 0
    policy(-1)
    assert command("tracked-held SNOWBALL") == "ok"
    assert phase6() == axe_trail

    scene()
    policy(recent_attack)
    counters(10, 8, 0)
    assert phase6() == empty
    toggle_on()
    move(0.9, -3.4)
    assert phase6(0.30)[0] > 0
    counters(10, 9, 0, tick=False)
    assert phase6()[0] > 0  # The last attack age is still from the retained player.
    advance_gui_tick()
    assert phase6() == empty

    scene()
    policy(cancel_on_hurt, delay_millis=1)
    counters(10, 8, 0)
    assert phase6() == empty
    toggle_on()
    move(0.9, -3.4)
    assert phase6(0.30)[0] > 0
    counters(10, 8, 1)
    assert phase6() == empty
    policy(-1)
    assert phase6() == empty
    move(-1.0, -2.8)
    assert phase6(0.30)[0] > 0

    policy(alternate)
    assert phase6() == empty  # The first alternate event reseeds the visible path.
    move(0.9, -3.4)
    assert phase6(0.30)[0] > 0
    policy(-1)

    settings(mode=-1)
    assert frame() == empty
    assert command("panel-window-hooked") == "false"
    control("stop")
    assert frame(focused=False) == empty


def check_player_gpu_publication(version, version_id, command, control, frame):
    def skeleton(fixed, enabled):
        control(f"player-skeleton-config-v2 {1 if enabled else -1} 8 false {str(fixed).lower()}")

    def boxes(fixed, enabled):
        control(f"player-boxes-config {2 if enabled else -1} 1 false {str(fixed).lower()}")

    def model(fixed, enabled):
        control(f"player-model-config {0 if enabled else -1} 8 false {str(fixed).lower()} 3")

    def check_batch(fixed, name_color):
        # Draw one overlay at a time so another pass cannot cover its pixels.
        for configure in (skeleton, boxes, model):
            configure(fixed, True)
            pixels = frame()
            index = int(name_color)
            assert pixels[index] > 0 and pixels[1 - index] == 0, (version, configure.__name__, name_color, pixels)
            configure(fixed, False)

    control("player-skeleton-config-v2 1 8 false false", 3)
    control(f"start {version_id} false")
    assert command("player-skeleton-scene 0") == "ok"
    assert command("radar-name colored") == "ok"

    control("module3-config 1 8 0")
    frame(clear=False)
    frame(advance=True)  # Stage 14 initializes the GPU resources for the next publication.
    frame(advance=True)
    control("module3-config -1 8 0")
    check_batch(fixed=True, name_color=True)  # The first publication used all three default profiles.

    control("player-tags-config 18 8")
    assert frame(advance=True, clear=False) == [0, 0]
    frame()
    control("player-tags-config -1 8")
    check_batch(fixed=False, name_color=False)  # The disabled overlays retained their fixed profiles.

    control("module3-config 1 8 0")
    frame(advance=True)
    control("module3-config -1 8 0")
    check_batch(fixed=True, name_color=True)  # The next depth-stage publication used the new dynamic profiles.

    control("stop")
    assert frame() == [0, 0]
    print(version, "shared GPU palette publication, late activation and disabled profiles passed WGL checks")


def check_player_skeleton(version, version_id, command, control, present):
    if command("trajectory-graphics") != "true":
        print(version, "player skeleton test requires an OpenGL 3.3 context")
        return False
    compute = command("graphics-compute") == "true"
    color_index = int(compute)
    empty = [0, 0]

    def settings(effect=1, distance=8, invisible=False, overrides=False, expected=0):
        control(f"player-skeleton-config {effect} {distance} {str(invisible).lower()} {str(overrides).lower()}",
                expected)

    def frame(advance=False, clear=True, kind=None):
        if advance:
            assert command("gui-tick") == "ok"
        assert present(kind or ("trajectory-frame" if clear else "trajectory-frame-no-clear")) == (0.5, 0, 0)
        pixels = json.loads(command("trajectory-pixels"))
        assert min(pixels) >= 0, pixels
        return pixels

    def visible(pixels):
        assert pixels[color_index] > 0 and pixels[1 - color_index] == 0, (version, compute, pixels)

    settings(expected=3)
    control(f"start {version_id} false")
    assert command("player-skeleton-scene 0") == "ok"
    assert command("player-layer-font false") == "ok"
    settings()
    assert frame(clear=False) == empty
    assert frame(advance=True) == empty
    if compute:
        assert frame(advance=True) == empty
    assert command("player-layer-font true") == "ok"
    initial = frame()
    visible(initial)
    assert command("player-layer-font false") == "ok"
    assert frame() == initial
    assert frame(advance=True) == empty
    assert command("player-layer-font true") == "ok"
    assert frame() == initial
    assert frame(kind="trajectory-frame-reverse-blend") == empty
    assert frame() == initial
    assert frame(kind="trajectory-frame-cull-all") == empty
    assert frame(clear=False) == empty
    assert command("player-skeleton-pose true") == "ok"
    assert frame() == initial
    assert frame(advance=True, clear=False) == empty
    posed = frame()
    visible(posed)
    assert posed != initial, (initial, posed)

    assert command("player-skeleton-pose false") == "ok"
    settings(effect=-1)
    assert frame(advance=True) == empty
    settings()
    assert frame() == posed
    assert frame(advance=True) == initial

    for missing in ("leave", "inventory-world-off", "camera-off", "panel-settings-off"):
        assert command("player-skeleton-pose true") == "ok"
        assert frame(advance=True) == posed
        assert command(missing) == "ok"
        assert command("gui-tick") == "ok"
        gamma, *_ = present("trajectory-frame")
        if missing == "leave":
            assert command("enter") == "ok"
        elif missing == "panel-settings-off":
            assert math.isnan(gamma)
            assert command("panel-settings-on") == "ok"
        assert command("player-skeleton-scene 0") == "ok"
        assert frame() == empty, missing  # The restored host is visible at the next depth tick.
        assert frame(advance=True) == initial, missing

    assert command("player-skeleton-pose true") == "ok"
    assert command("player-skeleton-peer invisible") == "ok"
    assert frame(advance=True) == (posed if compute else empty)
    settings(invisible=True)
    assert frame() == posed
    assert command("player-skeleton-peer dead") == "ok"
    assert frame(advance=True) == empty
    assert command("player-skeleton-peer visible") == "ok"
    assert frame(advance=True) == posed
    if compute:
        settings(overrides=True)
        assert frame() == posed
        assert frame(advance=True) == empty
        control("hud-radar-policy 32 41")
        assert frame() == empty
        associated = frame(advance=True)
        assert associated[0] > 0 and associated[1] == 0, associated
        control("hud-radar-policy -1 -1")
        assert frame() == associated
    settings(effect=0)
    outlined = frame(advance=True)
    visible(outlined)
    assert frame(kind="trajectory-frame-reverse-blend") == empty
    assert frame(kind="trajectory-frame-offset") == empty
    assert present("trajectory-frame-outline-depth") == (0.5, 0, 0)
    check_world_clear_values(command, 1.0, private_clear=True)
    assert json.loads(command("trajectory-pixels")) == outlined
    assert command("world-outline-size 1024 1024") == "ok"
    assert frame() == outlined
    # The logical radius is now below half a physical texel in both axes.
    assert frame(advance=True) == empty
    defaults = "319.25 239.5" if version == "1.8.9" else "0 0"
    assert command(f"world-outline-size {defaults}") == "ok"
    assert frame(advance=True) == outlined
    assert command("player-skeleton-scene 256") == "ok"
    settings()
    distant_origin = frame(advance=True)
    if compute:
        visible(distant_origin)
    else:
        assert distant_origin == empty  # The CPU model subtracts the camera origin from the sampled relative pose.
    settings(effect=-1)
    assert frame() == empty
    control("stop")
    if compute:
        assert frame() == empty
        check_player_gpu_publication(version, version_id, command, control, frame)
    assert command("graphics-stop") == "ok"
    print(version, f"player skeleton {'GPU' if compute else 'CPU'} poses, tick admission, record retention, "
                   "filters and outlining passed WGL checks")
    return True


def check_player_boxes(version, version_id, command, control, present):
    if command("trajectory-graphics") != "true":
        print(version, "player boxes test requires an OpenGL 3.3 context")
        return False
    compute = command("graphics-compute") == "true"

    def settings(mode=2, effect=1, invisible=False, fixed=True, expected=0):
        control(f"player-boxes-config {mode} {effect} {str(invisible).lower()} {str(fixed).lower()}", expected)

    def frame(advance=False, clear=True, kind=None):
        if advance:
            assert command("gui-tick") == "ok"
        assert present(kind or ("trajectory-frame" if clear else "trajectory-frame-no-clear")) == (0.5, 0, 0)
        pixels = json.loads(command("trajectory-pixels"))
        assert min(pixels) >= 0, pixels
        return pixels

    settings(expected=3)
    control(f"start {version_id} false")
    assert command("player-skeleton-scene 256") == "ok"
    settings(mode=1, expected=1)
    if compute:
        # The screen-only pass should publish a red box before a same-tick switch to 3D.
        enabled, show_box, fixed_rgb = 1, 1 << 7, 1 << 8
        control(f"player-screen-overlay-v2 {enabled | show_box | fixed_rgb} 8 1 0 1 1 0 0")
        assert frame(clear=False) == [0, 0]  # Establish the first swap context.
        frame(advance=True)
        frame(advance=True)
        control("player-screen-overlay-v2 -1 0 0 0 1 0 0 0")
    settings(fixed=not compute)
    assert frame(clear=False) == [0, 0]
    if compute:
        switched = frame()
        assert switched[0] > 0 and switched[1] == 0, (version, "2D to 3D without a new tick", switched)
        settings()
    initial = frame(advance=True)
    assert initial[0] > 0 and initial[1] == 0, initial
    assert frame(kind="trajectory-frame-reverse-blend") == [0, 0]
    assert frame() == initial

    control("hud-theme 5")
    control("hud-list 1")
    control("hud-on")
    # A menu suppresses the swap HUD while the depth callback caches a small height.
    assert command("chat-other") == "ok"
    assert command("hud-display 176 4") == "ok"
    assert frame(advance=True) == [0, 0]
    assert command("chat-close") == "ok"
    assert command("hud-display 176 288") == "ok"
    assert frame(clear=False) == [0, 0]
    hud_only = frame(advance=True, clear=False)
    assert hud_only[0] > 0, hud_only

    # With no matching depth callback, the swap HUD caches width for the next world pass.
    assert command("hud-display 4 288") == "ok"
    assert frame(advance=True, clear=False) == [0, 0]
    assert command("hud-display 176 288") == "ok"
    assert frame() == [0, 0]
    control("hud-off")
    control("hud-list 0")
    assert command("hud-display 5 5") == "ok"
    cold = frame(advance=True)
    assert cold[0] < initial[0] and cold[1] == 0, (initial, cold)
    assert frame() == initial  # Same-size reuse leaves the full host viewport in place.
    assert command("hud-display 176 288") == "ok"
    assert frame(advance=True) == initial

    assert command("player-skeleton-pose true") == "ok"
    assert frame() == initial
    moved = frame(advance=True)
    assert moved[0] > 0 and moved[1] == 0 and moved != initial, (initial, moved)
    assert command("player-skeleton-peer invisible") == "ok"
    assert frame(advance=True) == (moved if compute else [0, 0])
    settings(invisible=True)
    assert frame() == moved
    assert command("player-skeleton-peer dead") == "ok"
    assert frame(advance=True) == [0, 0]
    assert command("player-skeleton-peer visible") == "ok"
    assert command("radar-name colored") == "ok"
    settings(fixed=False)
    colored = frame(advance=True)
    index = int(compute)
    assert colored[index] > 0 and colored[1-index] == 0, (version, compute, colored)
    settings(mode=3, fixed=False)
    outline = frame()
    assert 0 < outline[index] < initial[0] and outline[1 - index] == 0, (version, compute, initial, outline)
    assert frame(kind="trajectory-frame-reverse-blend") == [0, 0]
    check_world_outline_extent(version, command, frame, outline, [0, 0])
    settings(effect=0)
    deferred = frame()
    assert deferred[index] > 0 and deferred[1 - index] == 0, (version, compute, deferred)
    assert frame(kind="trajectory-frame-reverse-blend") == [0, 0]
    assert frame() == deferred
    assert command("player-skeleton-scene 0") == "ok"
    settings(mode=3)
    control("player-skeleton-config 1 8 false false")
    combined = frame(advance=True)
    assert combined[0] > 0 and (not compute or combined[1] > 0), combined
    settings(mode=-1)
    remaining = frame()
    assert remaining[index] > 0 and remaining[1 - index] == 0, remaining
    assert frame(kind="trajectory-frame-depth-never") == [0, 0]
    settings(mode=2)
    assert frame(kind="trajectory-frame-depth-never") == [0, 0]
    for mode, effect in ((3, 1), (2, 0), (3, 0)):
        settings(mode=mode, effect=effect)
        inherited = frame(kind="trajectory-frame-depth-never")
        assert inherited[index] > 0 and inherited[1 - index] == 0, (version, mode, effect, inherited)
    settings(mode=-1)
    control("player-skeleton-config -1 8 false false")
    assert frame() == [0, 0]
    control("stop")
    assert command("graphics-stop") == "ok"
    print(version, f"player boxes {'GPU' if compute else 'CPU'} geometry, colors and composites passed WGL checks")
    return True


def check_player_model(version, version_id, command, control, present):
    if command("trajectory-graphics-compat") != "true":
        print(version, "player model test requires an OpenGL 3.3 context")
        return False
    compute = command("graphics-compute") == "true"

    def settings(mode=0, distance=8, invisible=False, fixed=True, strength=3.0, expected=0):
        control(f"player-model-config {mode} {distance} {str(invisible).lower()} {str(fixed).lower()} {strength}",
                expected)

    def frame(advance=False, clear=True, kind=None):
        if advance:
            assert command("gui-tick") == "ok"
        assert present(kind or ("trajectory-frame" if clear else "trajectory-frame-no-clear")) == (0.5, 0, 0)
        pixels = json.loads(command("trajectory-pixels"))
        assert min(pixels) >= 0, pixels
        return pixels

    settings(expected=3)
    settings(strength="NaN", expected=1)
    control(f"start {version_id} false")
    assert command("player-skeleton-scene 0") == "ok"
    assert command("radar-view 0 0 0.5 false") == "ok"
    settings()
    assert frame(clear=False) == [0, 0]
    if compute:
        assert frame(advance=True) == [0, 0]
    initial = frame(advance=True)
    assert initial[0] > 0 and initial[1] == 0, (version, compute, initial)
    assert frame(kind="trajectory-frame-depth-never") == [0, 0]
    control("player-skeleton-config 0 8 false false")
    for mode in (0, 1):
        settings(mode=mode)
        inherited = frame(advance=True, kind="trajectory-frame-depth-never")
        assert inherited[0] > 0 and inherited[1] == 0, (version, mode, inherited)
    control("player-skeleton-config -1 8 false false")
    settings()
    assert frame(advance=True) == initial
    clipped = frame(kind="trajectory-frame-world-scissor")
    samples = int(command("hud-glyph-samples"))
    assert clipped == [0, 0] and samples == 0, (version, clipped, samples)
    assert frame() == initial
    assert frame(kind="trajectory-frame-reverse-blend") == [0, 0]
    alpha_tested = frame(kind="trajectory-frame-alpha-test")
    samples = int(command("world-alpha-samples"))
    assert samples == 0 if version_id else samples > 0, (version, samples)
    assert alpha_tested == ([0, 0] if version_id else initial), (version, alpha_tested)
    check_world_outline_extent(version, command, frame, initial, [0, 0])
    if compute and version_id == 1:
        # Model only, without a name tag or tracer to request camera history.
        assert command("warning-eye-height 32 32") == "ok"
        assert frame() == initial
        assert frame(advance=True) == [0, 0]
        assert command("warning-eye-height 1.62 1.62") == "ok"
        assert frame(advance=True) == initial
    assert command("player-model-head -4 -7") == "ok"
    assert frame(advance=True) == initial
    assert command("player-model-swing 0.53 0") == "ok"
    assert frame() == initial
    current_swing = frame(advance=True)
    assert current_swing[0] > 0 and current_swing[1] == 0 and current_swing != initial, (initial, current_swing)
    assert command("player-model-swing 0.53 0.25") == "ok"
    swung = frame(advance=True)
    assert swung[0] > 0 and swung[1] == 0 and swung != current_swing, (current_swing, swung)
    assert command("player-model-head 90 45") == "ok"
    assert frame(advance=True) == swung
    settings(distance=46341)
    assert frame() == (swung if compute else [0, 0])
    settings()
    assert command("player-skeleton-peer invisible") == "ok"
    assert frame(advance=True) == (swung if compute else [0, 0])
    settings(invisible=True)
    assert frame() == swung
    assert command("player-skeleton-peer dead") == "ok"
    assert frame(advance=True) == [0, 0]
    assert command("player-skeleton-peer visible") == "ok"
    assert command("radar-name colored") == "ok"
    settings(fixed=False)
    dynamic = frame(advance=True)
    assert dynamic[0] == 0 and dynamic[1] > 0, dynamic
    assert frame(kind="trajectory-frame-cull-all") == [0, 0]
    assert frame(kind="trajectory-frame-offset") == [0, 0]
    control("player-boxes-config 2 1 false true")
    boxes_and_model = frame(advance=True, kind="trajectory-frame-cull-all")
    assert boxes_and_model[0] > 0 and boxes_and_model[1] > 0, boxes_and_model
    offset_after_direct_boxes = frame(kind="trajectory-frame-offset")
    assert offset_after_direct_boxes[0] > 0 and offset_after_direct_boxes[1] > 0, offset_after_direct_boxes
    for mode, effect in ((3, 1), (2, 0), (3, 0)):
        control(f"player-boxes-config {mode} {effect} false true")
        offscreen = frame(advance=True, kind="trajectory-frame-cull-all")
        assert offscreen[0] > 0 and offscreen[1] > 0, (version, mode, effect, offscreen)
    control("player-boxes-config 3 1 false true")
    offset_after_offscreen_boxes = frame(advance=True, kind="trajectory-frame-offset")
    assert offset_after_offscreen_boxes[0] > 0 and offset_after_offscreen_boxes[1] > 0, offset_after_offscreen_boxes
    control("player-boxes-config -1 1 false true")
    assert frame(kind="trajectory-frame-cull-all") == [0, 0]
    assert frame(kind="trajectory-frame-offset") == [0, 0]
    assert frame() == dynamic
    settings(mode=1)
    same_tick_extended = frame()
    index = int(compute)
    assert same_tick_extended[index] > 0 and same_tick_extended[1 - index] == 0, (version, compute, same_tick_extended)
    extended = frame(advance=True)
    assert extended[0] > 0 and extended[1] == 0 and extended != swung, (extended, swung)
    assert frame(kind="trajectory-frame-reverse-blend") == [0, 0]
    alpha_tested = frame(kind="trajectory-frame-alpha-test")
    samples = int(command("world-alpha-samples"))
    assert samples == 0 if version_id else samples > 0, (version, samples)
    assert alpha_tested == ([0, 0] if version_id else extended), (version, alpha_tested)
    check_world_outline_extent(version, command, frame, extended, [0, 0])
    control("player-boxes-config 2 0 false false")
    combined = frame(advance=True)
    assert combined[0] > 0 and (not compute or combined[1] > 0), combined
    control("player-boxes-config -1 0 false false")
    assert frame() == extended
    settings(mode=-1)
    assert frame() == [0, 0]
    control("stop")
    assert command("graphics-stop") == "ok"
    print(version, f"player model {'GPU' if compute else 'CPU'} swing, head independence, color and composites passed WGL checks")
    return True


def check_player_tag_held(version, command, control, frame):
    def equipment(flags):
        control(f"player-tags-equipment-v2 {flags}")

    def pixels(advance=False, *, count_compute=False):
        frame(advance=advance, count_compute=count_compute)
        colors = json.loads(command("player-tags-equipment-colors"))
        return dict(zip(("white", "leather", "diamond", "stone", "wood", "block", "potion"),
                        (int(command("player-tags-equipment-white-pixels")), *colors)))

    def slot(index):
        assert command(f"player-tags-held-slot {index}") == "ok"

    def stack(index, item):
        assert command(f"player-tags-held-stack {index} {item}") == "ok"

    baseline = pixels(advance=True, count_compute=True)
    baseline_before_swap = json.loads(command("player-tags-equipment-before-swap"))
    baseline_invocations = int(command("world-compute-invocations"))
    baseline_cyan = int(command("associated-cyan-pixels"))
    stack(8, "ARROW")
    stack(2, "SWORD")
    slot(8)
    equipment(2)
    arrow = pixels(advance=True, count_compute=True)
    arrow_before_swap = json.loads(command("player-tags-equipment-before-swap"))
    if baseline_invocations >= 0:
        assert baseline_invocations >= 64, baseline_invocations
        equipped_invocations = int(command("world-compute-invocations"))
        assert equipped_invocations == baseline_invocations + 64, (baseline_invocations, equipped_invocations)
        print(version, "world compute invocations before and after publishing equipment", baseline_invocations, equipped_invocations)
    assert arrow["white"] > baseline["white"], (baseline, arrow, baseline_before_swap, arrow_before_swap)
    assert arrow["leather"] == baseline["leather"], (baseline, arrow)

    slot(2)
    assert pixels() == arrow
    sword = pixels(advance=True)
    assert sword["diamond"] > baseline["diamond"] and sword["white"] == baseline["white"], sword

    equipment(3)
    both = pixels(advance=True)
    assert both["leather"] > baseline["leather"] and both["diamond"] > baseline["diamond"], both
    equipment(1)
    assert pixels() == both
    armor = pixels(advance=True)
    assert armor["leather"] > baseline["leather"] and armor["diamond"] == baseline["diamond"], armor
    equipment(2)
    assert pixels(advance=True) == sword

    slot(8)
    assert pixels(advance=True) == arrow
    assert command("player-tags-held-read-failure") == "ok"
    assert pixels() == arrow
    assert pixels(advance=True) == baseline
    slot(2)

    for item, color in (("PICKAXE", "stone"), ("ZERO_SPEED_PICKAXE", "wood"), ("BLOCK", "block"),
                        ("BLOCK_NULL_COLOR", None), ("BLOCK_ZERO_COLOR", None), ("BLOCK_ABSENT", None),
                        ("POTION", "potion"), ("SPLASH_POTION", "potion"), ("ARMOR_LEGS", "diamond"),
                        ("ARMOR_HEAD", "diamond" if version == "1.8.9" else None),
                        ("AIR", None), ("UNSUPPORTED", None), ("EMPTY", None)):
        stack(2, item)
        current = pixels(advance=True)
        if color:
            assert current[color] > baseline[color], (item, baseline, current)
        else:
            assert current == baseline, (item, baseline, current)

    def check_cached_enchanted_sword(expected):
        # The wall-clock glint can cross the blue potion threshold within one GUI tick.
        # Check the stable tints, the level text and the continued icon submission.
        current = pixels(count_compute=True)
        for tint in expected:
            if tint != "potion":
                assert current[tint] == expected[tint], (version, tint, expected, current)
        assert int(command("associated-cyan-pixels")) > baseline_cyan, (version, expected, current)
        if baseline_invocations >= 0:
            assert int(command("world-compute-invocations")) == equipped_invocations

    stack(2, "ENCHANTED_SWORD")
    unannotated = pixels(advance=True, count_compute=True)
    enchanted_cyan = int(command("associated-cyan-pixels"))
    assert unannotated["diamond"] == baseline["diamond"], (sword, unannotated)
    assert enchanted_cyan > baseline_cyan, (baseline_cyan, enchanted_cyan)
    equipment(6)
    check_cached_enchanted_sword(unannotated)
    annotated = pixels(advance=True)
    assert annotated["white"] > unannotated["white"], (unannotated, annotated)
    equipment(-1)
    check_cached_enchanted_sword(annotated)
    assert pixels(advance=True) == baseline


def check_immediate_player_tag_shadow(version, version_id, command, control, present):
    assert command("trajectory-graphics") == "true"
    control(f"start {version_id} false")
    control("hud-off")
    control("hud-panel-settings 0")
    control("player-tags-config 18 0")
    assert command("player-skeleton-scene 0") == "ok"
    assert command("player-tags-peer -4 16 0 false") == "ok"
    assert command("player-tags-unready") == "ok"  # Exercise phase 14 even when compute is available.
    if version_id:
        assert command("warning-eye-height 0 0") == "ok"

    def name_pixels():
        assert command("gui-tick") == "ok"
        # Leave phase 17 unarmed so the published batches cannot draw over the immediate glyphs.
        assert present("trajectory-frame") == (0.5, 0, 0)
        red, magenta = json.loads(command("trajectory-pixels"))
        assert min(red, magenta) >= 0, (red, magenta)
        neutral, _ = json.loads(command("player-tags-pixels"))
        return red, magenta, neutral

    for _ in range(5):
        name_pixels()
    plain = name_pixels()
    assert plain[0] > 0 and plain[1] == 0, (version, plain)

    def state_pixels(face=0x0405, winding=0x0901, rgb=0x8006, alpha=0x8006):
        values = f"{face} {winding} {rgb} {alpha}"
        assert command(f"player-tags-draw-state true {values}") == "true"
        pixels = name_pixels()
        assert command(f"player-tags-draw-state false {values}") == "true"
        return pixels

    assert state_pixels(face=0x0404)[:2] == (0, 0)  # GL_FRONT
    assert state_pixels(winding=0x0900)[:2] == (0, 0)  # GL_CW
    assert state_pixels(face=0x0404, winding=0x0900) == plain
    assert state_pixels(rgb=0x800b, alpha=0x800a)[:2] == (0, 0)  # Separate subtraction equations.
    assert state_pixels() == plain

    control("hud-panel-settings 1")
    # The enabled empty panel writes its font state at swap, after world text draws.
    assert name_pixels() == plain
    shadow = name_pixels()
    assert 0 < shadow[0] <= plain[0] and shadow[1] == 0 and shadow[2] <= plain[2] and shadow != plain, (
        version, plain, shadow,
    )

    control("player-tags-config 2 0")
    if version_id:
        assert command("player-tags-no-display") == "ok"
        no_display = name_pixels()
        assert no_display[:2] == (0, 0), (version, no_display)
    assert command("radar-name plain") == "ok"
    plain_display = name_pixels()
    assert plain_display[:2] == (0, 0), (version, plain_display)
    # The modern display uses {FF55FF}. The legacy display uses the section-sign palette code.
    assert command("radar-name colored") == "ok"
    styled = name_pixels()
    if version_id:
        assert styled[:2] == (0, 0) and styled[2] > plain_display[2] > no_display[2], (
            version, no_display, plain_display, styled,
        )
    else:
        assert styled[0] == 0 and styled[1] > 0 and styled[2] < plain_display[2], (version, plain_display, styled)
    control("stop")
    assert present("swap") == (0.5,)
    assert command("graphics-stop") == "ok"


def check_player_tags(version, version_id, command, control, present):
    if command("trajectory-graphics-compat") != "true":
        print(version, "player tags test requires an OpenGL 3.3 context")
        return False
    compute = command("graphics-compute") == "true"

    def settings(flags=18, distance=0, expected=0):
        control(f"player-tags-config {flags} {distance}", expected)

    def gui_tick():
        assert command("gui-tick") == "ok"

    binds = 0

    def bind_texture(target=0x0DE1):
        nonlocal binds
        binds += 1
        assert int(command(f"secondary-texture {target}")) == binds

    def frame(advance=False, clear=True, *, bind=True, count_compute=False, kind=None):
        if advance:
            gui_tick()
            if bind:
                bind_texture()
        frame_kind = "trajectory-frame-compute" if count_compute else "trajectory-frame"
        assert present(kind or (frame_kind if clear else "trajectory-frame-no-clear")) == (0.5, 0, 0)
        color = json.loads(command("trajectory-pixels"))
        assert min(color) >= 0, color
        return (*color, *json.loads(command("player-tags-pixels")))

    empty = (0, 0, 0, 0)
    settings(expected=3)
    settings(flags=-2, expected=1)
    control("player-tags-equipment 1", 3)
    control("player-tags-equipment -2", 1)
    control("player-tags-equipment-v2 2", 3)
    control("player-tags-equipment-v2 -2", 1)
    control(f"start {version_id} false")
    assert command("player-skeleton-scene 0") == "ok"
    assert command("player-tags-peer -4 16 3.5 false -0.25 0.25") == "ok"
    if version == "1.21.4":
        assert command("warning-eye-height 0 0") == "ok"  # Keep eye smoothing steady while sampling phase 1.
    settings()
    assert frame(clear=False) == empty
    initial = frame(advance=True)
    if compute:
        assert initial[0] > 0 and initial[1:] == (0, 0, 0), initial

        # The published glyphs use this frame's partial tick for the sampled position endpoints.
        assert command("render-partial 0") == "ok"
        assert frame()[0] > 0
        lower = int(command("associated-bottom"))
        assert command("render-partial 1") == "ok"
        assert frame()[0] > 0
        upper = int(command("associated-bottom"))
        assert upper > lower + 8, (version, lower, upper)
        assert command("render-partial 0.5") == "ok"
        assert frame() == initial

        settings(distance=46341)
        assert frame() == initial
        assert frame(advance=True)[:2] == (0, 0)  # The new publication rejects the wrapped range.
        settings()
        assert frame()[:2] == (0, 0)
        assert command("player-skeleton-peer invisible") == "ok"
        background_only = frame(advance=True)
        assert background_only[:2] == (0, 0) and background_only[2] > 0 and background_only[3] == 0, background_only
        alpha_tested = frame(kind="trajectory-frame-alpha-test")
        samples = int(command("world-alpha-samples"))
        assert samples == 0 if version_id else samples > 0, (version, samples)
        assert alpha_tested == (empty if version_id else background_only), (version, alpha_tested)

        # The uploaded width survives same-tick text settings. A new range affects the current draw.
        settings(flags=18 | 4 | 8, distance=1)
        assert frame() == empty
        settings(flags=18 | 4 | 8)
        assert frame() == background_only
        widened = frame(advance=True)
        assert widened[:2] == (0, 0) and widened[2] > background_only[2] and widened[3] == 0, (
            background_only, widened,
        )
        settings()
        assert frame() == widened
        assert frame(advance=True) == background_only

        settings(flags=19)
        assert frame() == background_only
        shown = frame(advance=True)
        # The text covers part of the background in the final framebuffer.
        assert shown[:2] == initial[:2] and 0 < shown[2] <= background_only[2] and shown[3] == 0, (
            initial, background_only, shown,
        )
        assert command("player-skeleton-peer visible") == "ok"
        assert command("radar-name colored") == "ok"
        settings(flags=2)
        old_name = frame(advance=True, bind=False)  # Stage 2 sampled the new name before stage 17 was armed.
        assert old_name[0] > 0 and old_name[1] == 0, old_name
        bind_texture(0x8513)
        assert frame() == old_name
        bind_texture()
        name_color = frame()
        assert name_color[0] == 0 and name_color[1] > 0 and name_color[2] > 0 and name_color[3] == 0, name_color
        settings()
        assert frame()[0] == 0
        assert frame(advance=True)[0] > 0
    else:
        assert initial == empty
    assert command("player-tags-alternate") == "ok"
    control("hud-radar-roster 1")
    control("radar-roster-name true HiddenPeer")
    gui_tick()
    bind_texture()
    if not compute:
        for _ in range(3):
            assert frame() == empty
    with_background = frame()
    assert with_background[0] > 0 and with_background[2] > 0, with_background
    if version == "1.21.4":
        without_score = int(command("associated-bottom"))
        assert command("player-tags-peer -4 16 3.5 true -0.25 0.25") == "ok"
        assert frame(advance=True)[0] > 0
        assert int(command("associated-bottom")) > without_score
        assert command("player-tags-score-slot false") == "ok"
        assert frame(advance=True) == with_background
        assert int(command("associated-bottom")) == without_score
        assert command("player-tags-score-slot true") == "ok"
        assert command("player-tags-peer -4 16 3.5 false -0.25 0.25") == "ok"
        assert command("player-tags-no-display") == "ok"
        settings(flags=2)
        no_display = frame(advance=True)
        assert no_display[:2] == (0, 0) and 0 < no_display[2] < with_background[2], no_display
        if compute:
            assert command("radar-name plain") == "ok"
            plain_display = frame(advance=True)
            assert plain_display[:2] == (0, 0) and plain_display[2] > no_display[2], (no_display, plain_display)
            assert command("player-tags-no-style") == "ok"
            assert frame(advance=True) == plain_display
            assert command("player-tags-no-display") == "ok"
        settings()
        assert frame(advance=True) == with_background
        assert command("radar-name " + ("colored" if compute else "plain")) == "ok"
    settings(flags=18 | 32)
    translucent = frame()
    assert translucent[0] > 0, translucent
    settings(flags=18 | 4 | 8)
    if compute:
        assert frame()[3] == 0
    with_health = frame(advance=compute)
    assert with_health[0] > 0 and with_health[3] > 0, with_health
    assert command("player-tags-peer -4 4 0 true") == "ok"
    assert frame() == with_health
    hurt = frame(advance=True)
    assert hurt[0] > 0 and hurt[3] == 0 and hurt != with_health, (with_health, hurt)
    if version == "1.8.9":
        settings(flags=18 | 64)
        if compute:
            assert frame()[0] == hurt[0]
            assert command("player-tags-host-draws") == "0"
            assert frame(advance=True)[0] == 0
            assert command("player-tags-host-draws") == "0"
            for _ in range(2):
                assert frame()[0] == 0
                assert command("player-tags-host-draws") == "0"
        assert frame()[0] == 0
        assert int(command("player-tags-host-draws")) > 0

        def legacy_draw_state(face, source):
            # Start with front-face culling, clockwise winding, and two independent blend equations.
            seed = f"{0x0404} {0x0900} {0x800b} {0x800a}"
            assert command(f"player-tags-draw-state true {seed}") == "true"
            command("line-smoothing-on")
            frame()
            assert command("line-smoothing") == "false", "legacy world tags restored the incoming line smoothing"
            state = json.loads(command("player-tags-host-state"))
            assert state == [face, 0x0900, source, 0x0303, 0x800b, 0x800a,
                             int(not compute), 0, 1, 1, 1], (version, compute, state)
            assert command(f"player-tags-draw-state false {seed}") == "true"

        legacy_draw_state(0x0404, 0x0302)
        control("player-boxes-config 3 1 false true")
        legacy_draw_state(0x0405, 1)
        settings(flags=18 | 64 | 32)
        legacy_draw_state(0x0405, 0x0302 if compute else 1)
        control("player-boxes-config -1 1 false true")
        assert command(f"player-tags-draw-state true {0x0405} {0x0901} {0x8006} {0x8006}") == "true"
    if compute:
        settings()
        assert command("player-tags-peer -4 16 0 false") == "ok"
        assert command("player-tags-armor dyed") == "ok"
        without_equipment = frame(advance=True)
        without_chain = int(command("player-tags-equipment-chain-pixels"))
        control("player-tags-equipment 1")
        equipped = frame(advance=True)
        assert equipped[3] > without_equipment[3], (equipped, without_equipment)
        if version == "1.8.9":
            settings(flags=18 | 64)
            retained = frame()
            assert retained[:2] == equipped[:2] and retained[3] == equipped[3], (equipped, retained)
            host_equipment = frame(advance=True)
            assert host_equipment[0] == 0 and host_equipment[3] == equipped[3], host_equipment
            settings()
            equipped = frame(advance=True)

        assert command("player-tags-armor diamond") == "ok"
        assert frame() == equipped
        frame(advance=True)
        assert int(command("associated-cyan-pixels")) > 0

        assert command("player-tags-armor chain") == "ok"
        chain = frame(advance=True)
        chain_pixels = int(command("player-tags-equipment-chain-pixels"))
        print(version, "chain texture pixels", chain_pixels, "baseline", without_chain)
        assert chain_pixels > without_chain, (chain_pixels, without_chain)
        assert int(command("associated-cyan-pixels")) == 0

        if version == "1.21.4":
            assert command("player-tags-armor chain-rounded") == "ok"
            assert frame(advance=True) == chain
            assert int(command("player-tags-equipment-chain-pixels")) == chain_pixels

        assert command("player-tags-armor enchanted") == "ok"
        frame(advance=True)
        before_annotations = int(command("player-tags-equipment-white-pixels"))
        control("player-tags-equipment 3")
        frame()
        assert int(command("player-tags-equipment-white-pixels")) == before_annotations
        frame(advance=True)
        assert int(command("player-tags-equipment-white-pixels")) > before_annotations

        assert command("player-tags-armor empty") == "ok"
        assert frame(advance=True) == without_equipment
        control("player-tags-equipment -1")
        assert command("player-tags-armor dyed") == "ok"
        assert frame(advance=True) == without_equipment
        check_player_tag_held(version, command, control, frame)
    settings(flags=-1)
    assert frame() == empty

    # Labels and skeletons share the player records captured for each GUI tick.
    def expect_held_reads(expected):
        reads = int(command("player-tags-held-reads"))
        assert reads == expected, (version, "selected stack reads", expected, reads)

    assert command("player-skeleton-scene 0") == "ok"
    control("player-skeleton-config 1 8 false false")
    settings(flags=2)
    control("player-tags-equipment-v2 3")
    assert command("player-tags-held-slot 2") == "ok"
    assert command("player-tags-held-stack 2 SWORD") == "ok"
    assert command("player-tags-read-order-start") == "ok"
    skeleton_index = int(compute)
    skeleton_pixels = frame(advance=True)[skeleton_index]
    assert skeleton_pixels > 0, (version, compute)
    expect_held_reads(1)
    read_order = command("player-tags-read-order").split(",")
    hand_reads = ["main hand"] if version == "1.8.9" else ["main hand", "offhand"]
    assert read_order == hand_reads + ["armor"] * 4 + ["sneaking"], (version, read_order)

    assert command("player-tags-held-stack 2 EMPTY") == "ok"
    assert frame()[skeleton_index] == skeleton_pixels
    expect_held_reads(1)
    skeleton_pixels = frame(advance=True)[skeleton_index]
    assert skeleton_pixels > 0, (version, compute)
    expect_held_reads(2)

    assert command("player-skeleton-peer dead") == "ok"
    assert frame()[skeleton_index] == skeleton_pixels
    settings(flags=-1)
    after_disable = frame()[skeleton_index]
    assert after_disable == skeleton_pixels, (version, "same-tick skeleton after disabling tags", after_disable,
                                               skeleton_pixels)
    assert frame(advance=True) == empty

    # World enumeration runs after phase 2 retains the player and camera, before it updates player records.
    assert command("player-skeleton-scene 0") == "ok"
    settings(flags=2)
    assert command("player-tags-held-slot 2") == "ok"
    assert command("player-tags-held-stack 2 SWORD") == "ok"
    assert command("player-tags-read-order-start") == "ok"
    gui_tick()
    assert command("player-tags-detach-on-enumeration") == "ok"
    try:
        assert command("hud-depth-clear") == "ok"
    finally:
        detached = command("player-tags-restore-host")
    assert detached == "true", (version, "phase 2 enumeration did not detach the live player and camera")
    expect_held_reads(1)
    read_order = command("player-tags-read-order").split(",")
    assert read_order == hand_reads + ["armor"] * 4 + ["sneaking"], (version, read_order)

    control("stop")
    assert present("swap") == (0.5,)
    assert command("graphics-stop") == "ok"
    check_immediate_player_tag_shadow(version, version_id, command, control, present)
    equipment = ", armor and held items" if compute else ""
    print(version, f"player tags names, health, range, background{equipment} and shared tick cache passed WGL checks")
    return True


SCREEN_EQUIPMENT_PIXELS = namedtuple(
    "ScreenEquipmentPixels",
    "lit armor armor_left armor_right sword sword_left sword_right tool white bed",
)
SCREEN_HEALTH_BAND = namedtuple("ScreenHealthBand", "count left top right bottom")
SCREEN_HEALTH_PIXELS = namedtuple("ScreenHealthPixels", "black red green gold")
SCREEN_BOX_PIXELS = namedtuple(
    "ScreenBoxPixels", "count left top right bottom black blue sample_red sample_green sample_blue",
)
HUD_SCENE_LAYER = namedtuple("HudSceneLayer", "framebuffer texture width height")


def check_player_screen_equipment(version, version_id, command, control, present):
    if command("trajectory-graphics") != "true":
        print(version, "screen equipment test requires an OpenGL 3.3 context")
        return False
    compute = command("graphics-compute") == "true"
    enabled, armor, held, annotations, show_invisible = (1 << bit for bit in range(5))
    health_bar = 1 << 6
    show_box, fixed_box_rgb = 1 << 7, 1 << 8
    box_only = enabled | show_box | fixed_box_rgb

    def settings(flags=enabled | armor | held, distance=0, expected=0):
        control(f"player-screen-equipment-config {flags} {distance}", expected)

    def overlay(flags=enabled | health_bar, distance=0, rounding=0, expected=0):
        control(f"player-screen-overlay-config {flags} {distance} {rounding}", expected)

    def boxes(flags=box_only, mode=0, distance=0, rounding=0, outline=1.5, expected=0):
        control(f"player-screen-overlay-v2 {flags} {distance} {mode} {rounding} {outline} 0 0 1", expected)

    def frame(kind="", *, advance=False, missing_settings=False):
        if advance:
            assert command("gui-tick") == "ok"
        gamma, visible, notices = present("screen-equipment-frame" + (f"-{kind}" if kind else ""))
        assert (visible, notices) == (0, 0)
        assert (math.isnan(gamma) if missing_settings else gamma == 0.5), gamma
        pixels = SCREEN_EQUIPMENT_PIXELS(*json.loads(command("screen-equipment-pixels")))
        assert pixels.lit >= 0, (version, "host GL state was changed", pixels)
        return pixels

    def health_frame(*, advance=False, no_clear=False):
        equipment = frame("health-no-clear" if no_clear else "health", advance=advance)
        raw = json.loads(command("screen-health-pixels"))
        band_size = len(SCREEN_HEALTH_BAND._fields)
        bars = SCREEN_HEALTH_PIXELS(*(
            SCREEN_HEALTH_BAND(*raw[index:index + band_size]) for index in range(0, len(raw), band_size)
        ))
        assert all(band.count >= 0 for band in bars), bars
        return equipment, bars

    def health_values(health, maximum, absorption):
        assert command(f"player-screen-health {health} {maximum} {absorption}") == "ok"

    def read_box(sample=(-1, -1)):
        pixels = SCREEN_BOX_PIXELS(*json.loads(command(f"screen-box-pixels {sample[0]} {sample[1]}")))
        assert pixels.count >= 0, pixels
        return pixels

    def box_frame(*, advance=False, no_clear=False):
        pixels = frame("box-no-clear" if no_clear else "box", advance=advance)
        box = read_box()
        assert pixels.lit == box.count, (pixels, box)
        return box

    def check_rgb(pixels, expected):
        assert all(abs(value - target) <= 2 for value, target in zip(pixels[-3:], expected)), (pixels, expected)

    def stack(slot, item):
        assert command(f"player-tags-held-stack {slot} {item}") == "ok"

    def select(slot):
        assert command(f"player-tags-held-slot {slot}") == "ok"

    settings(expected=3)
    settings(flags=-2, expected=1)
    overlay(expected=3)
    overlay(flags=-2, expected=1)
    boxes(expected=3)
    boxes(flags=-2, expected=1)
    boxes(mode=2, expected=1)
    control(f"start {version_id} false")
    control("hud-off")
    control("player-tags-config -1 0")
    control("player-tags-equipment-v2 -1")
    settings()
    assert command("player-skeleton-scene 0") == "ok"
    assert command("player-tags-peer -4 16 0 false") == "ok"
    if version == "1.21.4":
        assert command("warning-eye-height 0 0") == "ok"
    assert command("player-tags-armor dyed") == "ok"
    stack(2, "SWORD")
    stack(3, "ZERO_SPEED_PICKAXE")
    select(2)
    assert frame("no-clear").lit == 0  # Select the WGL context before the first depth clear.
    frame("no-clear")  # Retire cold stage 16 target setup before seeding the binding probe.
    command("line-smoothing-off")
    both = frame("texture-handoff", advance=True)
    expected_smoothing = "true" if version == "1.8.9" else "false"
    assert command("line-smoothing") == expected_smoothing, (version, "screen equipment line smoothing")
    if compute:
        assert both.armor > 0 and both.sword > 0 and both.sword_right < both.armor_left, both
        assert both.white == both.tool == 0, both

        assert frame("no-clear") == both
        shifted = frame("shifted")
        assert shifted.armor_left > both.armor_left + 10 and shifted.sword_left > both.sword_left + 10, (both, shifted)
        assert frame("no-clear") == shifted
        assert frame() == both

        select(3)
        assert frame() == both  # Another depth clear in the same GUI tick preserves the selected item.
        tool = frame(advance=True)
        assert tool.armor == both.armor and tool.sword == 0 and tool.tool > 0, (both, tool)

        settings(enabled | armor)
        armor_only = frame(advance=True)
        assert armor_only.armor == both.armor and armor_only.sword == armor_only.tool == 0, armor_only
        select(2)
        settings(enabled | held)
        held_only = frame(advance=True)
        assert held_only.armor == 0 and held_only.sword == both.sword, held_only

        settings(enabled | held, distance=1)
        assert frame(advance=True).lit == 0
        settings(enabled | held)
        assert command("player-skeleton-peer invisible") == "ok"
        assert frame(advance=True).lit == 0
        settings(enabled | held | show_invisible)
        assert frame(advance=True) == held_only
        assert command("player-skeleton-peer visible") == "ok"
    else:
        assert both.lit == 0, both  # The type-2 icon pass requires OpenGL 4.3.

    select(2)
    stack(2, "ENCHANTED_SWORD")
    settings(enabled | held)
    unannotated = frame(advance=True)
    settings(enabled | held | annotations)
    annotated = frame(advance=True)
    assert annotated.white > unannotated.white, (unannotated, annotated)
    settings(enabled | annotations)
    assert frame(advance=True).lit == 0  # The annotation toggle needs a selected equipment category.
    settings(enabled | held | annotations)
    assert frame(advance=True).white == annotated.white
    settings(flags=0)
    assert frame("no-clear").lit == 0
    settings(enabled | held | annotations)
    assert frame(advance=True).white > 0
    settings(flags=-1)
    assert frame("no-clear").lit == 0

    overlay()
    primitive_counts = []
    for absorption in (0, 4, 60):
        health_values(8, 20, absorption)
        frame("health-primitives", advance=True)
        primitive_counts.append(int(command("screen-equipment-primitives")))
    # The last segment still submits two triangles when its origin crosses the half-height.
    assert primitive_counts[0] >= 0 and primitive_counts[1] == primitive_counts[2] == primitive_counts[0] + 2, (
        version, primitive_counts,
    )

    # Publish the player in phase 2 with equipment alone, then enable health before the next GUI tick.
    # HUD rows and nametags are off throughout.
    stack(2, "SWORD")
    overlay(enabled | held)
    health_values(10, 40, 4)
    equipment_before_enable, bars_before_enable = health_frame(advance=True)
    assert all(band.count == 0 for band in bars_before_enable), bars_before_enable
    if compute:
        assert equipment_before_enable.sword > 0, equipment_before_enable

    health_values(28, 40, 0)
    overlay()
    low_equipment, low_bars = health_frame()
    black, red, green, gold = low_bars
    assert low_equipment.lit > 0 and low_equipment.armor == low_equipment.sword == low_equipment.white == 0, (
        low_equipment, low_bars,
    )
    assert black.count > 0 and red.count > 0 and gold.count > 0 and green.count == 0, low_bars
    assert gold.bottom < red.top and black.top < red.top and gold.bottom < black.bottom, low_bars
    # Physical-resolution edge coverage can leave the black strip one pixel narrower.
    assert black.left - 1 <= min(gold.left, red.left) <= max(gold.right, red.right) <= black.right + 1, low_bars
    assert max(gold.left, red.left) <= min(gold.right, red.right), low_bars

    assert health_frame() == (low_equipment, low_bars)
    assert health_frame(no_clear=True) == (low_equipment, low_bars)
    _, high_bars = health_frame(advance=True)
    assert high_bars.black.count > 0 and high_bars.green.count > red.count, high_bars
    assert high_bars.red.count == high_bars.gold.count == 0, high_bars
    assert high_bars.green.top < red.top and high_bars.green.bottom == red.bottom, (low_bars, high_bars)

    health_values(28, 32, 0)
    assert health_frame()[1] == high_bars
    _, greater_fraction = health_frame(advance=True)
    assert greater_fraction.green.top < high_bars.green.top, (high_bars, greater_fraction)
    assert greater_fraction.green.bottom == high_bars.green.bottom, (high_bars, greater_fraction)

    if compute:
        health_values(10, 40, 4)
        overlay(enabled | armor | held)
        icons_only, off_bars = health_frame(advance=True)
        assert icons_only.sword > 0 and icons_only.armor > 0 and all(band.count == 0 for band in off_bars), (
            icons_only, off_bars,
        )
        overlay(enabled | armor | held | health_bar)
        icons_with_bar, combined_bars = health_frame(advance=True)
        assert combined_bars == low_bars, (low_bars, combined_bars)
        assert icons_with_bar.armor == icons_only.armor and icons_with_bar.armor_left == icons_only.armor_left
        assert icons_with_bar.sword > 0 and icons_with_bar.sword_left < icons_only.sword_left, (icons_only, icons_with_bar)
        assert icons_with_bar.sword_right < min(icons_only.sword_right, combined_bars.black.left), (
            icons_only, icons_with_bar, combined_bars,
        )
        settings()  # The equipment V1 call restores the original layout and clears health.
        assert health_frame(advance=True) == (icons_only, off_bars)
        print(version, f"screen health held icon x={icons_only.sword_left}->{icons_with_bar.sword_left} and restored")

    overlay(flags=-1)
    cleared, cleared_bars = health_frame(no_clear=True)
    assert cleared.lit == 0 and all(band.count == 0 for band in cleared_bars), (cleared, cleared_bars)
    print(version, f"screen health phase 16 black={black.count} red={red.count} green={high_bars.green.count} "
          f"gold={gold.count} pixels with same-tick enable, phase 2 retention and host GL state restored")

    assert command("radar-name colored") == "ok"
    boxes(flags=enabled | show_box)
    check_rgb(box_frame(advance=True), (80, 59, 80))
    boxes()
    filled_box = box_frame()
    assert filled_box.black > 0 and filled_box.blue > 0, filled_box
    # The .5 source alpha is applied inside the elements layer. HUD mode 0 also uses SRC_ALPHA to composite it.
    check_rgb(filled_box, (48, 48, 80))
    frame("box-blend")
    check_rgb(read_box(), (64, 64, 255))  # RGB MAX operates even when the cached alpha is zero.
    assert box_frame(no_clear=True) == filled_box
    control("hud-theme 2")
    other_hud = box_frame()
    check_rgb(other_hud, (48, 48, 176))  # HUD mode 1 composites the layer with ONE.
    control("hud-theme 5")
    assert box_frame() == filled_box

    boxes(mode=1)
    outline_box = box_frame()
    assert outline_box.left < filled_box.left and outline_box.top < filled_box.top, (filled_box, outline_box)
    assert outline_box.right > filled_box.right and outline_box.bottom > filled_box.bottom, (filled_box, outline_box)
    assert 0 < outline_box.blue < filled_box.blue and outline_box.black > 0, (filled_box, outline_box)
    check_rgb(outline_box, (64, 64, 64))

    boxes(distance=1)
    assert box_frame(advance=True).count == 0
    boxes()
    assert command("player-skeleton-peer invisible") == "ok"
    assert box_frame(advance=True).count == 0
    boxes(flags=box_only | show_invisible)
    assert box_frame() == filled_box
    assert command("player-skeleton-peer visible") == "ok"

    # All overrides compete with the same fixed blue fill.
    boxes()
    control("hud-radar-policy 32 41")
    check_rgb(box_frame(advance=True), (80, 64, 48))
    assert command("radar-teams shared") == "ok"
    control("hud-radar-policy 50 41")
    check_rgb(box_frame(advance=True), (48, 80, 80))
    control("hud-radar-roster 2")
    control("radar-roster-name true Peer")
    check_rgb(box_frame(advance=True), (80, 48, 80))
    control("radar-roster-name false Peer")
    control("hud-radar-roster -1")
    control("hud-radar-policy -1 -1")
    assert command("radar-teams missing") == "ok"
    assert command("radar-name plain") == "ok"
    assert box_frame(advance=True) == filled_box

    health_values(10, 40, 4)
    overlay()
    assert health_frame(advance=True)[1] == low_bars
    red_center = ((red.left + red.right) // 2, (red.top + red.bottom) // 2)
    health_sample = read_box(red_center)[-3:]
    boxes(mode=1, outline=7)
    thick_outline = box_frame()
    check_rgb(read_box(red_center), (0, 0, 255))
    boxes(flags=box_only | armor | held | health_bar, mode=1, outline=7)
    composite, _ = health_frame(advance=True)
    assert read_box(red_center)[-3:] == health_sample, (thick_outline, composite, health_sample)
    if compute:
        assert composite.armor > 0 and composite.sword > 0, composite
    overlay()  # Overlay V1 clears the box and retains health.
    assert health_frame()[1] == low_bars and read_box().blue == 0
    boxes()
    assert box_frame() == filled_box
    settings(enabled | held)  # Equipment V1 clears the box and retains held equipment.
    assert box_frame(advance=True).blue == 0
    boxes()
    assert box_frame() == filled_box

    def scene_layer():
        return HUD_SCENE_LAYER(*json.loads(command("hud-scene-layer")))

    def live_layer_objects(layer):
        return int(command(f"hud-scene-layer-live-objects {layer.framebuffer} {layer.texture}"))

    def assert_scene_layer_alive(alive):
        if retained_layer is not None:
            count = live_layer_objects(retained_layer)
            assert count == (2 if alive else 0), (retained_layer, count, alive)

    retained_layer = None
    if version == "1.8.9":
        assert command("hud-scene-layer-probe") == "ok"
        assert box_frame(no_clear=True) == filled_box
        retained_layer = scene_layer()
        assert min(retained_layer) > 0, retained_layer

    initial_size = (176, 288)
    display = initial_size
    previous_box = filled_box
    for size in (initial_size, (177, 288), (177, 289), initial_size):
        assert command(f"hud-display {size[0]} {size[1]}") == "ok"
        assert box_frame(no_clear=True) == previous_box
        if retained_layer is not None:
            cached_layer = scene_layer()
            assert cached_layer == retained_layer and cached_layer[2:] == display, cached_layer

        if size != display and size != initial_size:
            assert command(f"hud-expect-viewport {size[0]} {size[1]}") == "ok"
        refreshed_box = box_frame(advance=True, no_clear=True)
        assert refreshed_box.black > 0 and refreshed_box.blue > 0, (size, refreshed_box)
        if retained_layer is not None:
            resized_layer = scene_layer()
            assert resized_layer[2:] == size, (size, resized_layer)
            if size == display:
                assert resized_layer == retained_layer, (retained_layer, resized_layer)
            else:
                assert resized_layer.framebuffer != retained_layer.framebuffer, (retained_layer, resized_layer)
                assert resized_layer.texture != retained_layer.texture, (retained_layer, resized_layer)
                assert live_layer_objects(retained_layer) == 0, retained_layer
            retained_layer = resized_layer
        # The viewport returns to the host's 176 x 288 on same-size reuse.
        previous_box = box_frame(no_clear=True)
        assert previous_box.black > 0 and previous_box.blue > 0, (size, previous_box)
        display = size
    assert previous_box == filled_box

    # Suspend each input without advancing the GUI tick or capturing new world matrices.
    for field in ("player", "world", "settings", "camera", "menu"):
        lost = "chat-other" if field == "menu" else f"screen-equipment-host {field}"
        restored = "chat-close" if field == "menu" else "screen-equipment-host-restore"
        assert command(lost) == "ok"
        assert frame("box-no-clear", missing_settings=field == "settings").lit == 0, (version, field)
        assert_scene_layer_alive(True)
        assert command(restored) == "ok"
        assert box_frame(no_clear=True) == filled_box, (version, field)
        if retained_layer is not None:
            layer = scene_layer()
            assert layer == retained_layer, (version, field, retained_layer, layer)

    for state in ("hud-on", "hud-off"):
        control(state)
        assert box_frame(no_clear=True) == filled_box, (version, state)
        if retained_layer is not None:
            layer = scene_layer()
            assert layer == retained_layer, (version, state, retained_layer, layer)
            assert_scene_layer_alive(True)

    boxes(flags=0)
    assert box_frame(no_clear=True).count == 0
    assert_scene_layer_alive(True)
    print(version, f"screen box phase 16 fill bounds={filled_box[1:5]} outline bounds={outline_box[1:5]} "
          f"with priority colors, health overlap, legacy settings and host GL state restored")

    def check_health_reads(expected, *, advance=True):
        before = json.loads(command("player-screen-health-reads"))
        frame("health", advance=advance)
        after = json.loads(command("player-screen-health-reads"))
        actual = tuple(end - start for start, end in zip(before, after, strict=True))
        assert actual == expected, (version, actual, expected)

    overlay()
    control("hud-radar 1 0 false 1 10")
    health_values(20, 20, 0)
    check_health_reads((1, 1))  # Each player is read once by the two stage-2 consumers.
    health_values(0, 20, 0)
    check_health_reads((0, 0), advance=False)
    check_health_reads((1, 1))  # A tick rebuilds the wrappers and samples the new health.
    health_values("3.4028235e38", 20, 0)
    check_health_reads((1, 2))  # FLT_MAX is read again when ESP assembles the health bar.
    overlay(flags=-1)
    control("hud-radar 1 1 false 1 10")
    health_values(20, 20, 0)
    check_health_reads((1, 1))  # Radar reads vitality before excluding itself and the peer's type.
    control("hud-radar -1 0 false 1 10")
    print(version, "screen overlay and radar shared the phase-2 player vitality cache")

    if compute:
        assert command("screen-equipment-bed-scene") == "ok"
        assert command("player-tags-armor dyed") == "ok"
        control("hud-theme 5")
        settings(enabled | armor)
        icons = frame(advance=True)
        assert icons.armor > 0 and icons.bed == 0, icons
        assert command("screen-equipment-save-icons") == "true"

        settings(flags=-1)
        control("bed-config 0")
        for _ in range(152):
            bed_only = frame(advance=True)
            if bed_only.bed > 0:
                break
        assert bed_only.bed > 0 and bed_only.armor == 0, bed_only
        assert command("screen-equipment-save-bed") == "true"
        settings(enabled | armor)
        combined = frame(advance=True)
        assert combined.armor > 0 and combined.bed > 0, combined
        background_overlap, icon_front, caption_overlap, caption_front = json.loads(
            command("screen-equipment-bed-overlap"),
        )
        # The batched caption adds a positive clip-space depth offset after the icons draw.
        assert 0 < icon_front <= background_overlap and caption_overlap > 0 and caption_front == 0, (
            version, background_overlap, icon_front, caption_overlap, caption_front,
        )
        combined_always = frame("depth-always", advance=True)
        assert combined_always.armor > 0 and combined_always.bed > 0, combined_always
        background_overlap, icon_front, caption_overlap, caption_front = json.loads(
            command("screen-equipment-bed-overlap"),
        )
        assert 0 < icon_front <= background_overlap and 0 < caption_front <= caption_overlap, (
            version, background_overlap, icon_front, caption_overlap, caption_front,
        )
        control("bed-config -1")
        settings(flags=-1)

    control("stop")
    assert frame("no-clear").lit == 0
    assert_scene_layer_alive(False)
    assert command("graphics-stop") == "ok"
    print(version, "screen equipment publication, phase 16 input recovery, HUD toggles and GL state passed WGL checks")
    return True


def check_world_texture_cache(version, command, present):
    legacy = version == "1.8.9"
    for active in (3, 7):
        present("trajectory-frame-no-clear")
        observed = json.loads(command(f"world-texture-cache {active}"))
        initial, sampled, edited, clips, during, terminal, cached = observed
        assert initial[0] == 7 and sampled[0] == active and clips == [1], (version, observed)
        assert len(set(initial[1:9] + sampled[1:5])) == 12, (version, observed)
        assert during == [4, *initial[1:]], (version, observed)

        # Fixed-function enable changes use logical slot 4 on each of units 4–7.
        scratch_enable = [1, 0, 1, 1] if legacy else [-1] * 4
        expected_terminal = [0, *initial[1:5], 0, 0, 0, 0, *initial[9:13], *scratch_enable]
        assert terminal == expected_terminal, (version, expected_terminal, observed)

        # The reclip overwrites all four Java slots after the native cache reads them.
        expected_cached = [0, *edited[1:3], *sampled[3:5]]
        if legacy:
            expected_cached.extend((*edited[5:7], *sampled[7:9]))
        assert cached == expected_cached, (version, expected_cached, observed)
    # The last probe issued a direct depth clear. End its frame before the next depth handoff check.
    present("trajectory-frame-no-clear")
    print(version, "world texture units and partial Java cache publication passed WGL handoff checks")


def check_trajectory_lifecycle(version, version_id, command, control, present):
    def scene(kind):
        assert command(f"trajectory-scene {kind}") == "ok"
        assert command("trajectory-steady") == "ok"

    def frame(kind="trajectory-frame", *, advance=False):
        if advance:
            assert command("gui-tick") == "ok"
        present(kind)
        pixels = tuple(json.loads(command("trajectory-pixels")))
        assert min(pixels) >= 0, pixels
        return pixels

    def clips():
        return int(command("trajectory-clip-calls"))

    assert command("trajectory-graphics") == "true"
    scene("miss")
    control(f"start {version_id} false")
    control("trajectory-config 69")
    present("trajectory-frame-no-clear")
    control("hud-watch-inventory 2")
    inventory_order = [*range(9, 36), *range(9)]
    assert command("inventory-slot-reads-start") == "ok"
    empty = (0, 0)
    line = frame(advance=True)
    assert line[0] > 0 and line[1] == 0, line
    reads = json.loads(command("inventory-slot-reads"))
    assert reads == inventory_order, (version, "occupied selected slot", reads)
    initial_clips = clips()
    assert initial_clips > 0
    assert frame("trajectory-frame-reverse-blend") == empty
    assert frame() == line and clips() == initial_clips  # Held redraw does not integrate again.
    control("trajectory-config 5")
    ribbon = frame()
    assert ribbon[0] > 0 and ribbon[1] == 0, ribbon
    assert frame("trajectory-frame-reverse-blend") == empty
    assert frame() == ribbon and clips() == initial_clips
    control("trajectory-config 69")
    for screen in ("chat-other", "chat-open", "chat-close"):
        assert command(screen) == "ok"
        assert frame() == line and clips() == initial_clips, screen

    scene("empty")
    assert frame() == line and clips() == 0  # New world, same tick, same cached held launch.
    assert command("panel-settings-off") == "ok"
    assert frame() == line and clips() == 0  # Stage 14 still has the settings sampled for this tick.
    assert frame(advance=True) == empty
    assert command("panel-settings-on") == "ok"
    assert frame() == empty and clips() == 0
    if version == "1.21.4":
        assert command("inventory-slot 0 AIR") == "ok"
    assert command("inventory-slot-reads-start") == "ok"
    assert frame(advance=True) == empty
    reads = json.loads(command("inventory-slot-reads"))
    assert reads == [*inventory_order, 0], (version, "empty selected slot", reads)
    control("hud-watch-inventory -1")

    for missing, restore in (("leave", "enter"), ("inventory-world-off", "inventory-world-on")):
        scene("miss")
        assert frame(advance=True) == line
        assert command(missing) == "ok"
        assert frame(advance=True) == empty
        assert command(restore) == "ok"
        scene("empty")
        assert frame() == empty and clips() == 0, missing  # The current tick still has the missing wrapper.
        assert frame(advance=True) == empty

    scene("miss")
    assert frame(advance=True) == line
    scene("empty")
    control("trajectory-config -1")
    assert frame(advance=True) == empty
    control("trajectory-config 69")
    assert frame() == line and clips() == 0  # Re-enabling does not resample the consumed tick.
    assert frame(advance=True) == empty

    scene("flying")
    control("trajectory-config 577")
    flying = frame(advance=True)
    assert flying[0] > 0 and flying[1] == 0, flying
    scene("flying")
    assert command("trajectory-flight-still") == "ok"
    assert frame() == flying and clips() == 0
    aged = frame(advance=True)
    assert 0 < aged[0] < flying[0] and aged[1] == 0 and clips() == 0, (flying, aged)

    control("trajectory-config 65")  # Flight lines remain in stage 14's last cache.
    assert frame() == aged
    assert frame(advance=True) == empty
    control("trajectory-config 577")
    assert frame() == empty
    resumed = frame(advance=True)
    assert 0 < resumed[0] < aged[0] and resumed[1] == 0 and clips() == 0, (aged, resumed)
    assert command("trajectory-player-respawn") == "ok"
    assert frame() == resumed
    assert frame(advance=True) == empty and clips() == 0

    scene("block")
    control("trajectory-config 41")
    block = frame(advance=True)
    assert block[0] > 0 and block[1] == 0, block
    assert frame("trajectory-frame-depth-never") == empty
    block_clips = clips()
    assert frame("trajectory-frame-reverse-blend") == empty
    assert frame("trajectory-frame-cull-all") == empty
    assert frame() == block and clips() == block_clips + 3
    block_clips = clips()
    control("trajectory-config 1")
    assert frame() == empty and clips() == block_clips + 1  # Hidden stage 14 still reclips.
    control("trajectory-config 41")
    assert frame() == block and clips() == block_clips + 2
    check_world_texture_cache(version, command, present)

    # The warmed prediction reclips once on the same tick, after the earlier world passes.
    def handoff_depth(expected, *, enabled=False):
        kind = "trajectory-frame-depth-handoff-enabled" if enabled else "trajectory-frame-depth-handoff"
        assert present(kind) == (0.5, 0, 0)
        observed = json.loads(command("trajectory-depth-handoff"))
        assert observed == [1, expected, int(enabled)], (version, observed)

    handoff_depth(0)
    control("player-tags-config 18 0")
    frame(advance=True)
    handoff_depth(3)
    control("player-tags-config -1 0")

    control("drops-config 1 0 0 false 1 1 2")
    frame(advance=True)
    handoff_depth(1, enabled=True)  # The empty dropped-item list keeps the input state.
    assert command("drops-add-depth-sample") == "ok"
    assert command("drops-tick") == "ok"
    frame(advance=True)
    handoff_depth(0, enabled=True)
    for effect in (1, 0):
        control(f"drops-config 1 1 0 false {effect} 1 2")
        handoff_depth(2, enabled=True)
    control("drops-config -1 0 0 false 0 1 0")

    scene("entity")
    control("trajectory-config 49")
    assert frame(advance=True)[1] > 0
    assert frame("trajectory-frame-cull-all") == empty
    control("player-boxes-config 3 1 false true")
    assert frame("trajectory-frame-cull-all", advance=True)[1] > 0
    control("player-boxes-config -1 1 false true")
    assert frame("trajectory-frame-cull-all") == empty

    scene("miss")
    control("trajectory-config 69")
    control("hud-watch-inventory 2")
    control("module33-config 1 75 1 0 healing")
    # A non-player screen isolates the capacity scan from refill eligibility.
    assert command("chat-other") == "ok"
    assert command("inventory-slot 9 AIR") == "ok"
    assert command("inventory-slot 10 STEW") == "ok"
    assert command("inventory-slot-reads-start") == "ok"
    assert frame(advance=True)[0] > 0 and clips() > 0
    reads = json.loads(command("inventory-slot-reads"))
    raw_reads = [9, 10, 11] if version_id == 0 else [9]
    assert reads == [*raw_reads, *range(9), *range(9, 36), *range(1, 9)], (version, reads)
    assert command("chat-close") == "ok"

    assert command("hud-display 4 288") == "ok"
    assert command("gui-tick") == "ok"
    present("trajectory-frame-no-clear")
    initial, sampled, edited, texture_clips, _, terminal, cached = json.loads(command("world-texture-cache 3"))
    assert terminal == [4, *initial[1:]], (version, terminal, initial)
    assert cached == (edited if texture_clips[0] else sampled), (version, cached, sampled, edited)

    control("stop")
    assert frame() == empty
    assert command("graphics-stop") == "ok"
    print(version, "shared trajectory tick, missing host references, redraw and flight cache passed")
    return True


def check_missing_gamma_box(command, control, swap, start_enabled):
    control(start_enabled)
    assert command("gamma-box-off") == "ok"
    assert math.isnan(swap())
    time.sleep(0.25)
    assert math.isnan(swap())
    assert command("gamma-set 20") == "ok"
    resumed = swap()
    assert 2.5 < resumed < 15, resumed
    control("stop")
    assert swap() == 0.0
    assert command("gamma-set 0.5") == "ok"


def check_brightness_frame(command, control, swap, start_enabled):
    def depth_frame():
        assert command("gui-tick") == "ok"
        assert command("hud-depth-clear") == "ok"
        return swap()

    control(start_enabled)
    assert swap() == 0.5
    initial = swap()
    assert initial > 0.5, initial
    assert command("replace") == "ok"
    assert command("gamma-set 20") == "ok"
    assert command("hud-depth-clear") == "ok"
    assert swap() == 20.0
    retained = float(command("previous"))
    assert retained > initial, (retained, initial)

    assert command("gui-tick") == "ok"
    assert command("hud-combined-clear") == "ok"
    assert swap() == 20.0
    later = float(command("previous"))
    assert later > retained, (later, retained)
    assert command("hud-depth-clear") == "ok"
    boosted = swap()
    assert later < boosted < 15.0, (later, boosted)
    assert float(command("previous")) == later

    for missing, restore in (("inventory-world-off", "inventory-world-on"), ("leave", "enter")):
        assert command(missing) == "ok"
        assert depth_frame() == boosted, missing
        assert command(restore) == "ok"
        assert swap() == boosted, restore
        resumed = depth_frame()
        assert resumed > boosted, (restore, resumed, boosted)
        boosted = resumed

    assert command("replace") == "ok"
    assert command("panel-settings-off") == "ok"
    assert math.isnan(depth_frame())
    assert float(command("previous")) == boosted
    assert command("panel-settings-on") == "ok"
    assert command("gamma-set 20") == "ok"
    assert swap() == 20.0
    resumed = depth_frame()
    assert boosted < resumed < 15.0, (boosted, resumed)

    assert command("replace") == "ok"
    assert command("gamma-set 20") == "ok"
    control("stop")
    assert swap() == 20.0
    assert float(command("previous")) == 0.5
    assert command("gamma-set 0.5") == "ok"


def check_world_raster_cache(version, command, control, swap):
    live = [0, 0x0204, 0, 0]  # Disabled, GL_GREATER, no writes, no culling.
    terminal = [1, 0x0203, 1, 1]  # Enabled, GL_LEQUAL, writes, culling.
    disabled = [0, 0x0200, 0, 0]  # Cached GL_NEVER with all three flags off.
    live_blend = [0, 0x0302, 0x0303, 1, 0]  # Straight RGB, separate alpha.
    cached_blend = [1, 0x0304, 0x0305, 0x0305, 0x0304]  # Enabled only in the host cache.
    straight = [0x0302, 0x0303]

    def check(cached, expected_live, expected_cache, *, draw=True, empty_trajectory=False, blend_bound=True):
        blend = [0, *cached_blend[1:]] if empty_trajectory else cached_blend
        if not blend_bound:
            blend = [-1, *blend[1:]]
        settings = " ".join(map(str, live + cached + live_blend + blend))
        observed = json.loads(command(f"world-raster-cache {settings}"))
        expected_live_blend = [int(empty_trajectory), *straight, *straight] if draw else live_blend
        expected_cached_blend = ([1, *straight, *blend[3:]] if draw else blend) if blend_bound else []
        expected = [expected_live, expected_cache, expected_live_blend, expected_cached_blend]
        assert observed == expected, (version, cached, expected, observed)

    swap()
    try:
        check(terminal, live, terminal, blend_bound=False)
        swap()
        check(terminal, live, terminal)
        swap()
        check(disabled, terminal, terminal)
        swap()
        assert command("camera-off") == "ok"
        assert command("gui-tick") == "ok"
        try:
            check(disabled, live, disabled, draw=False)
        finally:
            assert command("camera-on") == "ok"
            assert command("gui-tick") == "ok"
        swap()
        control("trajectory-config 1")  # The blend entry also runs with all draw options and caches empty.
        try:
            check(terminal, live, terminal, empty_trajectory=True)
        finally:
            control("trajectory-config -1")
        if version == "1.8.9":
            def lighting(live_flag, cached_flag):
                swap()
                return json.loads(command(f"world-lighting-cache {live_flag} {cached_flag}"))

            assert lighting(0, 1) == [0, 1]
            control("player-boxes-config 2 1 false true")
            try:
                assert lighting(1, 1) == [0, 0]
                assert lighting(1, 0) == [1, 0]
            finally:
                control("player-boxes-config -1 1 false true")
    finally:
        assert command("world-raster-cache-reset") == "ok"
    print(version, "world raster cache and live state passed WGL handoff checks")


def run(jdk, dll, fixture, classes, version, mode, options=None):
    java = jdk / "bin/java.exe"
    automatic = mode in ("bootstrap", "bootstrap-delayed")
    environment = dict(os.environ, OPENDRIP_AUTOSTART="1" if automatic else "0",
                       OPENDRIP_WATERMARK="1" if automatic else "0",
                       OPENDRIP_SELF_STATUS="1" if mode in ("self_status", "self_status_rows") else "0")
    # libdrip_lite embeds the captured original atlases by default; the player
    # tags fixture separately exercises the explicit OPENDRIP_FONT_DIR override.
    environment.pop("OPENDRIP_FONT_DIR", None)
    environment.pop("OPENDRIP_TEST_NIO_THREAD", None)
    environment.pop("OPENDRIP_NIO_THREAD_FILTER", None)
    if mode == "player_tags":
        environment["OPENDRIP_FONT_DIR"] = str(
            Path(__file__).resolve().parents[2] / "resources" / "optional-fonts")
    if mode == "nio":
        # The NIO fixture cannot own the foreground window. Force the same
        # input permission the production path gets from a focused game.
        environment["OPENDRIP_TEST_INPUT_ALLOWED"] = "1"
        environment["OPENDRIP_TEST_NIO_THREAD"] = "1"
    elif mode == "nio_delay":
        environment["OPENDRIP_TEST_INPUT_ALLOWED"] = "1"
        environment["OPENDRIP_TEST_NIO_THREAD"] = "1"
    elif mode == "nio_scope":
        environment["OPENDRIP_TEST_INPUT_ALLOWED"] = "1"
    elif mode == "nio_filter":
        environment["OPENDRIP_TEST_INPUT_ALLOWED"] = "1"
        environment["OPENDRIP_NIO_THREAD_FILTER"] = "opendrip-test"
    elif mode == "nio_pump":
        environment["OPENDRIP_TEST_INPUT_ALLOWED"] = "1"
        environment["OPENDRIP_NIO_THREAD_FILTER"] = "opendrip-test"
    extra = ["bootstrap-delayed"] if mode == "bootstrap-delayed" else []
    checked = ["-Xcheck:jni"] if mode != "hud_performance" or options.hud_check_jni else []
    proc = subprocess.Popen(
        [java, *checked, "-XX:+DisableAttachMechanism", "-XX:-EnableDynamicAgentLoading", "-cp", classes,
         "Fixture", version, fixture, dll, *extra],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=environment,
    )

    def read():
        line = proc.stdout.readline().strip()
        # -Xcheck:jni emits timestamped re-registration warnings on stdout
        # when the live binding installs the platform SocketDispatcher stubs.
        while re.match(r"^\[\d+(?:\.\d+)?s\]\[", line):
            line = proc.stdout.readline().strip()
        if not line:
            detail = proc.stderr.read() if proc.poll() is not None else ""
            raise AssertionError(f"fixture produced no response (exit={proc.poll()}): {detail}")
        return line

    def command(text):
        proc.stdin.write(text + "\n")
        proc.stdin.flush()
        return read()

    def control(text, expected=0):
        result = command(text)
        assert int(result) == expected, (text, result, expected)

    count = 1 if version == "1.8.9" else 2
    version_id = 0 if version == "1.8.9" else 1
    start_enabled = f"start {version_id} true"

    def radar_settings(mode=2, fireballs=True, scale=1, radius=10, preset=1, expected=0):
        control(f"hud-radar {preset} {mode} {str(fireballs).lower()} {scale} {radius}", expected)

    def fireball_settings(mode=0, label=False, enabled=True, scale=0, distance=0, expected=0):
        control(f"fireball-warning {mode} {str(label).lower()} {str(enabled).lower()} {scale} {distance}",
                expected)

    def present(text, *, swaps=1):
        nonlocal count
        time.sleep(0.02)
        gamma, forwarded, *pixels = command(text).split()
        count += swaps if version == "1.8.9" else 2 * swaps
        assert int(forwarded) == count, (text, forwarded, count)
        return (float(gamma), *(int(value) for value in pixels))

    def swap(text="swap"):
        return present(text)[0]

    try:
        assert read() == ("ready delayed" if mode == "bootstrap-delayed" else "ready 0.5")
        if automatic:
            control("load")  # Plain LoadLibrary on a detached native thread.

            def wait_phase(expected):
                deadline = time.monotonic() + 5
                while True:
                    state = json.loads(command("bootstrap-status"))
                    if state[0] == expected:
                        return state
                    assert state[0] != 4 and time.monotonic() < deadline, (version, mode, state)
                    time.sleep(0.01)

            if mode == "bootstrap-delayed":
                assert wait_phase(2) == [2, 6, -1, 0]
                control("bootstrap-retry", 6)  # No second worker while binding waits.
                control("on", 3)
                assert command("initialize-host") == "0.5"
            assert wait_phase(3) == [3, 0, version_id, 0]
            # READY also promises a usable pipe, without explicitly starting it.
            with open(rf"\\.\pipe\OpenDrip.Control.{proc.pid}", "r+b", buffering=0) as pipe:
                pipe.write(b"GET 1\n")
                reply = pipe.read(4096).decode("ascii").split()
            assert reply[:4] == ["STATE", "1", "0", str(version_id)] and int(reply[4]) > 0, reply
            control("bootstrap-retry", 2)
            control(f"start {version_id} true", 2)
            control("release-client-handle")  # Registered proxies retain the module.
            assert swap() == 0.5  # First swap constructs clocks on this thread.
            print(version, "nio-binding", command("nio-binding"))
            control("on")
            if version == "1.21.4":
                assert swap("other") == 0.5  # Other invokePV calls only forward.
            assert swap() > 0.5

            if command("graphics") == "true":
                import sys
                sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
                from tests.shared.local_controls_host import pipe as control_pipe
                assert present("hud-frame")[1] > 0, "startup HUD missing"
                session = int(reply[4])
                # The master HUD control retires the startup HUD and restores the default header on re-enable.
                assert control_pipe(proc.pid, f"SET 1 {version_id} {session} 1 0\n")[2] == "0"
                assert present("hud-frame")[1] == 0, "startup HUD survived HUD off"
                assert control_pipe(proc.pid, f"SET 1 {version_id} {session} 1 1\n")[2] == "0"
                assert present("hud-frame")[1] > 0, "HUD on did not render the default header"

            control("stop")
            assert swap() == 0.5
            if command("graphics-stop") != "ok":
                raise AssertionError("graphics stop failed")
            control("on", 3)
            for _ in range(3):
                assert swap() == 0.5
            assert json.loads(command("bootstrap-status")) == [3, 0, version_id, 0]
            print(version, mode, "VM discovery, daemon attach, version binding, first frame and stop passed")
            return True
        if mode == "nio":
            control("load")
            assert command("nio-roundtrip") == "1"  # Initialize SocketDispatcher before attach.
            control(f"start {version_id} false")
            binding = json.loads(command("nio-binding"))
            print(version, "nio bindings", binding, "error", command("nio-error"))
            assert binding[0] == 4, binding  # read0/write0/readv0/writev0.
            assert binding[4:8] == [1, 1, 1, 1], binding
            assert binding[3] == 0, binding
            assert command("nio-roundtrip") == "1"  # The wrappers must forward real scalar and gather I/O.
            after = json.loads(command("nio-binding"))
            print(version, "nio callbacks", after)
            assert after[8] >= 1, after   # read0 callback
            assert after[9] >= 1, after   # write0 callback
            assert after[10] >= 1, after  # readv0 callback
            assert after[11] >= 1, after  # writev0 callback
            assert all(value >= 1 for value in after[12:16]), after  # Each wrapper was entered.
            control("stop")
            print(version, "SocketDispatcher read0/write0/readv0/writev0 binding passed")
            return True
        if mode == "nio_delay":
            control("load")
            assert command("nio-open") == "1"  # Initialize SocketDispatcher before attach.
            control(f"start {version_id} false")
            assert swap() == 0.5
            control("nio-delay-mode 0 250")
            assert command("nio-send") == "8"
            assert command("nio-poll") == "0"  # Accepted into the write queue.
            swap()
            assert command("nio-poll") == "0"  # Deadline has not elapsed.
            time.sleep(0.35)
            swap()
            assert command("nio-poll") == "8"  # Frame pump released the queued write.
            control("nio-delay-mode 1 0")
            assert command("nio-send") == "8"
            assert command("nio-poll") == "0"  # Hold keeps the bytes queued.
            swap()
            assert command("nio-poll") == "0"
            time.sleep(0.1)
            swap()
            assert command("nio-poll") == "0"  # Hold has no deadline.
            control("nio-delay-mode 2 0")
            assert command("nio-send") == "8"  # Pass drains the held prefix and forwards.
            time.sleep(0.05)
            assert int(command("nio-poll")) + int(command("nio-poll")) == 16
            control("nio-delay-mode -1 0")
            control("position-trail-config 3 0 400 0 true false false")
            control("position-trail-policy 0 250")
            control("position-trail-test-active true")
            module_query = json.loads(command("native-delay-query"))
            print(version, "module hold query", module_query)
            assert module_query[3] == 1 and module_query[4] == 250, module_query
            assert command("nio-send") == "8"
            assert command("nio-poll") == "0"  # Module hold queued the write.
            swap()
            assert command("nio-poll") == "0"
            time.sleep(0.1)
            swap()
            assert command("nio-poll") == "0"
            control("position-trail-test-active false")
            control("position-trail-config -1 0 0 0 false false false")
            control("position-trail-policy -1 0")
            assert command("nio-send") == "8"
            time.sleep(0.05)
            assert int(command("nio-poll")) + int(command("nio-poll")) == 16

            # Two different descriptors must both take the read-hold path.
            assert command("nio-send") == "8"
            assert command("nio-send2") == "8"
            time.sleep(0.05)
            control("position-trail-config 4 0 400 0 true false false")
            control("position-trail-policy 0 0")
            control("position-trail-test-active true")
            assert command("nio-poll") == "0"
            assert command("nio-poll2") == "0"
            control("position-trail-test-active false")
            after_one = command("nio-poll")
            after_two = command("nio-poll2")
            print(version, "released descriptor reads", after_one, after_two)
            assert after_one == "8", after_one
            assert after_two == "8", after_two
            control("position-trail-config -1 0 0 0 false false false")
            control("position-trail-policy -1 0")
            assert command("nio-close") == "1"
            control("stop")
            assert swap() == 0.5  # The stopping frame completes teardown.
            # Restart allocates a fresh worker and queue; the stop above released
            # every pending global reference from the first session.
            control(f"start {version_id} false")
            assert swap() == 0.5
            assert command("nio-open") == "1"
            control("nio-delay-mode 0 250")
            restart_send = command("nio-send")
            restart_poll = command("nio-poll")
            print(version, "restart binding", command("nio-binding"), "error", command("nio-error"),
                  "send", restart_send, "poll", restart_poll)
            assert restart_send == "8"
            assert restart_poll == "0"
            time.sleep(0.35)
            swap()
            assert command("nio-poll") == "8"
            control("nio-delay-mode -1 0")
            control("stop")
            print(version, "SocketDispatcher timed, fixture hold, module hold and restart passed")
            return True
        if mode == "self_status":
            control("load")
            control(f"start {version_id} false")
            startup = json.loads(command("self-status"))
            print(version, "self status startup", startup, command("self-status-message"))
            assert startup[0] == 1 and startup[1] >= 1, startup
            assert command("self-status-message") == "Injected successfully"
            control("module-change-dir true")
            enabled = json.loads(command("self-status"))
            print(version, "self status enabled", enabled, command("self-status-message"))
            assert enabled[0] == 4 and enabled[1] == startup[1] + 1, enabled
            assert command("self-status-message") == "Module has been enabled"
            control("module-change-dir false")
            disabled = json.loads(command("self-status"))
            print(version, "self status disabled", disabled, command("self-status-message"))
            assert disabled[0] == 3 and disabled[1] == enabled[1] + 1, disabled
            assert command("self-status-message") == "Module has been disabled"
            control("module39-config 81")
            control("self-status-block-in")
            deadline = time.monotonic() + 2.0
            while True:
                assert swap() == 0.5
                block_in = json.loads(command("self-status"))
                if block_in[0] == 2 or time.monotonic() >= deadline:
                    break
                time.sleep(0.02)
            print(version, "self status block-in", block_in, command("self-status-message"))
            assert block_in[0] == 2 and block_in[1] == disabled[1] + 1, block_in
            assert command("self-status-message") == "Not enough blocks"
            control("module39-config -1")
            control("stop")
            print(version, "client-side self status producer passed")
            return True
        if mode == "self_status_rows":
            control("load")
            return check_self_status_rows(version, version_id, command, control, present)
        if mode in ("nio_scope", "nio_filter"):
            import sys
            sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
            from tests.shared.local_controls_host import pipe
            control("load")
            check = check_nio_scope if mode == "nio_scope" else check_nio_filter
            return check(version, version_id, command, control, present, lambda request: pipe(proc.pid, request))
        if mode == "nio_pump":
            control("load")
            return check_nio_pump(version, version_id, command, control, present)
        if mode == "module_controls":
            import sys
            sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
            from tests.shared.module_controls_host import check
            control("load")
            return check(version, version_id, command, control, present, dll.parent / "opendrip_injector.exe", proc.pid)
        if mode == "local_controls":
            import sys
            sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
            from tests.shared.local_controls_host import check
            control("load")
            return check(version, version_id, command, control, present, dll.parent / "opendrip_injector.exe", proc.pid)
        if mode == "panel":
            control("load")
            return check_panel_window(version, version_id, command, control, present, swap)
        if mode == "panel_inbox":
            control("load")
            return check_panel_inbox(version, version_id, command, control, present)
        if mode == "panel_outbound":
            control("load")
            return check_panel_outbound(version, version_id, command, control)
        if mode == "panel_history_scissor":
            control("load")
            return check_panel_history_scissor(version, version_id, command, control, present)
        if mode == "module_notices":
            control("load")
            return check_module_notices(version, version_id, command, control, present)
        if mode == "hud_list_live":
            control("load")
            return check_hud_list_live(version, version_id, command, control, present)
        if mode == "hud_performance":
            control("load")
            return check_hud_performance(version, version_id, command, control, swap, options)
        if mode == "hud_clear_cache":
            control("load")
            return check_hud_clear_cache(version, version_id, command, control, present)
        if mode == "tracked":
            control("load")
            try:
                return check_tracked_association(version, version_id, command, control, present)
            except MovementFixtureFocusLost as error:
                control("stop")
                present("trajectory-frame")
                assert command("graphics-stop") == "ok"
                print(version, f"tracked association foreground checks skipped because {error}")
                return False
        if mode == "view":
            control("load")
            return check_view_override(version, version_id, command, control, swap)
        if mode == "secondary":
            control("load")
            return check_secondary_association(version, version_id, command, control, present)
        if mode in ("beds", "beds_core"):
            control("load")
            if mode == "beds_core":
                rows_passed = check_immediate_hud_rows(version, version_id, command, control, present)
                if not rows_passed or version_id == 0:
                    return rows_passed
            return check_bed_labels(version, version_id, command, control, present, core=mode == "beds_core")
        if mode == "trajectory":
            control("load")
            return check_trajectory_lifecycle(version, version_id, command, control, present)
        if mode == "drops":
            control("load")
            return check_dropped_items(version, version_id, command, control, present)
        if mode == "blocks":
            control("load")
            return check_block_highlights(version, version_id, command, control, present)
        if mode == "reach":
            control("load")
            return check_reach_range(version, version_id, command, control, present)
        if mode == "interaction_delays":
            control("load")
            return check_interaction_delays(version, version_id, command, control, present)
        if mode == "module38":
            control("load")
            return check_module38(version, version_id, command, control, present)
        if mode == "module44":
            control("load")
            return check_module44(version, version_id, command, control, present)
        if mode == "module7":
            control("load")
            return check_module7(version, version_id, command, control, present)
        if mode == "module33":
            control("load")
            return check_module33(version, version_id, command, control, present)
        if mode == "module15":
            control("load")
            return check_module15(version, version_id, command, control, present)
        if mode == "module34":
            control("load")
            return check_module34(version, version_id, command, control, present)
        if mode == "module37":
            control("load")
            return check_module37(version, version_id, command, control, present)
        if mode == "module36":
            control("load")
            return check_module36(version, version_id, command, control, present)
        if mode == "module13":
            control("load")
            return check_module13(version, version_id, command, control, present)
        if mode == "module14":
            control("load")
            return check_module14(version, version_id, command, control, swap)
        if mode == "module3":
            control("load")
            return check_module3(version, version_id, command, control, swap)
        if mode == "module26":
            control("load")
            return check_module26(version, version_id, command, control, present)
        if mode == "module1":
            control("load")
            return check_module1(version, version_id, command, control, present)
        if mode == "module35":
            control("load")
            return check_module35(version, version_id, command, control, present)
        if mode == "blocking-axe":
            control("load")
            return check_blocking_axe(version, version_id, command, control, present)
        if mode == "blocking-axe-buckets":
            control("load")
            return check_blocking_axe_buckets(version, version_id, command, control, present)
        if mode == "blocking-axe-selection":
            control("load")
            return check_blocking_axe_selection(version, version_id, command, control, present)
        if mode == "blocking-axe-hold":
            control("load")
            return check_blocking_axe_hold(version, version_id, command, control, present)
        if mode == "mushroom-stew":
            control("load")
            return check_mushroom_stew(version, version_id, command, control, present)
        if mode == "offhand-totem":
            control("load")
            return check_offhand_totem(version, version_id, command, control, present)
        if mode == "module39":
            control("load")
            return check_module39(version, version_id, command, control, present)
        if mode == "player_skeleton":
            control("load")
            return check_player_skeleton(version, version_id, command, control, present)
        if mode == "player_boxes":
            control("load")
            return check_player_boxes(version, version_id, command, control, present)
        if mode == "player_model":
            control("load")
            return check_player_model(version, version_id, command, control, present)
        if mode == "player_tags":
            control("load")
            return check_player_tags(version, version_id, command, control, present)
        if mode == "player_screen_equipment":
            control("load")
            return check_player_screen_equipment(version, version_id, command, control, present)
        if mode == "position_trail":
            control("load")
            return check_position_trail(version, version_id, command, control, present)
        if mode == "native_delays":
            control("load")
            return check_native_delays(version, version_id, command, control, present)
        control(start_enabled, 3)
        control("load")
        control("load", 2)
        assert swap() == 0.5
        control("on", 3)
        control("hud-on", 3)
        control("hud-theme 1", 3)
        control("hud-header 1", 3)
        control("hud-header -1", 1)
        control("hud-unread 9 true false", 3)
        control("hud-unread -1 true false", 1)
        control("hud-panel-count 1 12 1 true", 3)
        control("hud-panel-record -1 1", 3)
        control("hud-panel-clear", 3)
        control("hud-panel-dismiss", 3)
        control("hud-panel-scroll 120", 3)
        control("hud-panel-text-scale 1.25", 3)
        control("hud-inventory 1 2 2 1 1", 3)
        control("hud-watch-inventory 1", 3)
        radar_settings(expected=3)
        radar_settings(preset=-2, expected=1)
        control("hud-radar-policy 1 41", 3)
        control("hud-radar-policy -2 41", 1)
        control("hud-list 1", 3)
        control("notice", 3)
        control("hud-status 0", 3)
        control("hud-status -1", 1)
        control("invalid-notice", 1)
        control("module-change", 3)
        control("invalid-module-change", 1)
        control("start -1 false", 1)
        control(f"start {1 - version_id} true", 4)
        control(f"start-detached {version_id}", 5)
        control("on", 3)
        control(f"start {version_id} false")
        control(start_enabled, 2)
        assert swap() == 0.5
        control("on")
        if version == "1.21.4":
            assert swap("other") == 0.5
        initial = swap()
        assert initial > 0.5, initial
        assert command("leave") == "ok"
        retained = swap()
        assert retained > initial, (retained, initial)
        assert command("enter") == "ok"
        assert command("replace") == "ok"
        assert swap() == 0.5
        boosted = float(command("previous"))
        assert boosted > retained, (boosted, retained)
        control("off")
        for _ in range(30):
            assert swap() == 0.5
            value = float(command("previous"))
            assert 0.5 <= value <= boosted, (value, boosted)
            boosted = value
            if value == 0.5:
                break
        assert boosted == 0.5, boosted
        control("on")
        assert swap() == 0.5
        assert float(command("previous")) > 0.5
        control("stop")
        control(start_enabled, 6)
        control("hud-on", 6)
        control("hud-theme 1", 6)
        control("hud-header 1", 6)
        control("hud-unread 9 true false", 6)
        control("hud-watch-inventory 1", 6)
        radar_settings(expected=6)
        control("hud-radar-policy 1 41", 6)
        control("hud-list 1", 6)
        control("notice", 6)
        control("hud-status 0", 6)
        control("module-change", 6)
        assert swap() == 0.5
        assert float(command("previous")) == 0.5
        assert swap() == 0.5
        control("on", 3)
        if version_id == 1:
            check_missing_gamma_box(command, control, swap, start_enabled)
        control(start_enabled)
        # The first matching swap constructs the clocks and forwards without running stage 3.
        time.sleep(0.02)
        if version == "1.21.4":
            assert swap("other") == 0.5
        assert swap() == 0.5
        first_boost = swap()
        assert first_boost > 0.5, first_boost
        assert swap() >= first_boost
        if command("graphics") == "true":
            control("stop")
            assert swap() == 0.5
            check_brightness_frame(command, control, swap, start_enabled)
            control(start_enabled)
            assert command("graphics-error-seed") == "0"
            assert swap() == 0.5
            assert command("graphics-error-read") == "0"
            assert command("graphics-error-seed") == "0"
            assert swap() > 0.5
            assert command("graphics-error-read") == "1280"  # GL_INVALID_ENUM survives a maintenance frame.
            control("stop")
            assert command("graphics-error-seed") == "0"
            assert swap() == 0.5
            assert command("graphics-error-read") == "0"
            control(start_enabled)
            assert swap() == 0.5
            compute = command("graphics-compute") == "true"
            hud_invocations = []

            def hud_compute(expected):
                pixels = present("hud-frame-compute")
                invocations = int(command("hud-compute-invocations"))
                assert invocations in (-1, expected if compute else 0), (version, expected, invocations, pixels)
                hud_invocations.append(invocations)
                return pixels

            check_hud_list_cache(command, control, present)
            check_hud_display_cache(command, control, present)
            control("hud-theme 13")
            control("hud-on")
            first_fps = hud_compute(64)[1]
            assert first_fps > 0 and int(command("fps-left")) < 176, first_fps
            # The sparse frame checks its layout in the fixture. The shader has one color output.
            present("hud-frame-sparse-output")
            assert present("hud-frame")[1:] == (first_fps, 0)
            print(version, "sparse default draw buffer layout and normal back buffer presentation passed")
            if version == "1.21.4":
                assert present("hud-other")[1] == 0
            control("hud-off")
            assert present("hud-frame")[1] == 0
            control("hud-on")
            assert present("hud-frame")[1] == first_fps
            expire_hud_notices(present)
            control("hud-theme 1")
            control("hud-theme 0", 1)
            control("notice")
            if version == "1.21.4":
                assert present("hud-other")[1:] == (0, 0)
            time.sleep(0.5)
            _, fps_pixels, notice_pixels = hud_compute(64)  # FPS and notice share a workgroup.
            assert fps_pixels > 0 and notice_pixels == 7, (fps_pixels, notice_pixels)
            control("hud-list 1")
            assert hud_compute(64)[2] == notice_pixels and int(command("module-pixels")) > 0
            control("hud-list 5")  # A hidden row with an oversized font setting.
            notice_with_list = present("hud-frame")[2]
            assert notice_with_list == notice_pixels, (notice_with_list, notice_pixels)
            control("hud-list 0")
            check_hud_notice_cache(command, control, present)
            control("hud-theme 2")
            assert hud_compute(64)[1:] == (0, 11)  # Notice title and body, with FPS disabled.
            control("hud-theme 4")
            _, rounded_baseline, notice_pixels = present("hud-frame")
            assert rounded_baseline > fps_pixels and notice_pixels == 0, (rounded_baseline, notice_pixels)
            control("hud-theme 3")
            _, rounded_pixels, notice_pixels = present("hud-frame")
            assert rounded_pixels > 1.5 * rounded_baseline and notice_pixels == 0, (rounded_pixels, notice_pixels)
            control("hud-off")
            assert present("hud-frame")[1:] == (0, 0)
            control("hud-theme 1")
            control("hud-on")
            restored_notice = present("hud-frame")[2]
            assert restored_notice >= 0 and restored_notice & 4, restored_notice
            control("hud-theme 5")
            assert hud_compute(0)[1:] == (0, 0)
            assert int(command("module-pixels")) == 0
            control("hud-list 1")
            if version == "1.21.4":
                assert present("hud-other")[1:] == (0, 0)
                assert int(command("module-pixels")) == 0
            assert hud_compute(64)[1:] == (0, 0)
            main_left = int(command("module-left"))
            assert 88 <= main_left < 176 and int(command("module-pixels")) > 0, main_left

            def assert_main_module():
                # The wave changes red coverage over time. The left edge stays in place.
                left = int(command("module-left"))
                assert abs(left - main_left) <= 2 and int(command("module-pixels")) > 0, (main_left, left)

            control("hud-list -1", 1)
            present("hud-frame")
            assert_main_module()
            control("hud-list 4")
            present("hud-frame")
            alternate_left = int(command("module-left"))
            assert 88 <= alternate_left < main_left - 2, (main_left, alternate_left)
            control("hud-list 2")
            present("hud-frame")
            assert int(command("module-pixels")) > 0
            time.sleep(0.25)
            present("hud-frame")
            assert int(command("module-pixels")) == 0
            control("hud-list 3")
            present("hud-frame")
            assert int(command("module-pixels")) == 0
            control("hud-list 1")
            present("hud-frame")
            assert_main_module()
            control("hud-list 0")
            present("hud-frame")
            assert int(command("module-pixels")) == 0
            control("hud-list 1")
            present("hud-frame")
            assert_main_module()

            control("hud-header 2")  # Nine title bytes, plus 56 or 57 module name bytes.
            for preset, invocations in ((6, 128), (7, 128)):
                control(f"hud-list {preset}")
                _, title_pixels, notice_pixels = hud_compute(invocations)
                assert title_pixels > 0 and notice_pixels == 0 and int(command("module-pixels")) > 0
            control("hud-header 0")
            control("hud-list 0")
            control("hud-theme 6")

            def scene_pixels():
                assert present("hud-frame")[1] > 0
                return int(command("scene-pixels"))

            assert command("scene-on") == "ok"
            assert scene_pixels() > 0
            control("hud-theme 7")
            assert scene_pixels() == 0
            control("hud-theme 6")
            assert scene_pixels() > 0
            if version == "1.8.9":
                assert command("scene-disable") == "ok"
                assert scene_pixels() == 0
                assert command("scene-enable") == "ok"
                assert scene_pixels() > 0
                assert command("hud-scene-layer-probe") == "ok"
                assert command("scene-translucent") == "ok"
                assert scene_pixels() > 0
                stencil_count, additive_alpha = json.loads(command("scene-masked-alpha"))
                assert stencil_count > 0 and additive_alpha > 64, (stencil_count, additive_alpha)
                assert present("hud-frame-scene-blend")[1] > 0
                inherited_count, inherited_alpha = json.loads(command("scene-masked-alpha"))
                assert inherited_count == stencil_count and 64 <= inherited_alpha < additive_alpha, (
                    stencil_count, additive_alpha, inherited_count, inherited_alpha,
                )
                assert command("hud-scene-layer-probe-off") == "ok"
            for unavailable in ("scene-zero", "scene-negative", "scene-null"):
                assert command(unavailable) == "ok"
                assert scene_pixels() == 0, unavailable
                assert command("scene-on") == "ok"
                assert scene_pixels() > 0, unavailable
            control("stop")
            assert present("hud-frame") == (0.5, 0, 0)
            assert int(command("module-pixels")) == 0
            control(f"start {version_id} false")
            control("hud-theme 2")
            control("hud-on")
            expire_hud_notices(present)
            control("module-change")
            time.sleep(0.05)
            present("hud-frame")
            time.sleep(0.5)
            frame = present("hud-frame")
            assert frame[0] == 0.5 and frame[2] == 11, frame
            assert command("scene-zero") == "ok"
            control("hud-theme 5")

            def header_pixels(expected=None):
                if expected is None:
                    present("hud-frame")
                else:
                    hud_compute(expected)
                return int(command("header-pixels")), int(command("fps-left"))

            control("hud-header 4")  # A version label requires the title.
            no_pixels, no_fps = header_pixels(0)
            assert no_pixels == 0 and no_fps == 176
            control("hud-header 1")
            if version == "1.21.4":
                present("hud-other")
                assert int(command("header-pixels")) == 0
            badge_pixels, fps = header_pixels(0)
            assert badge_pixels > 0 and fps == no_fps
            control("hud-header 2")
            title_pixels, fps = header_pixels(64)
            assert title_pixels > 0 and fps == no_fps
            control("hud-theme 8")
            previous = 0
            for flags in (0, 1, 2, 6, 15):
                control(f"hud-header {flags}")
                pixels, left = header_pixels()
                assert (pixels > 0) == (flags != 0), (flags, pixels)
                assert previous < left < no_fps, (flags, previous, left)
                previous = left
            control("hud-theme 7")
            pixels, left = header_pixels()
            assert pixels > 0 and previous < left < no_fps, (pixels, previous, left)
            control("hud-off")
            assert header_pixels() == (0, no_fps)
            control("hud-on")
            header_pixels()
            assert header_pixels()[0] > 0
            assert command("camera-off") == "ok"
            assert header_pixels() == (0, no_fps)
            assert command("camera-on") == "ok"
            pixels, left = header_pixels()
            assert pixels > 0 and left < no_fps, (pixels, left)
            assert command("chat-other") == "ok"
            assert header_pixels() == (0, no_fps)
            assert command("chat-open") == "ok"
            pixels, left = header_pixels()
            assert pixels > 0 and left < no_fps, (pixels, left)
            assert command("chat-close") == "ok"

            control("hud-header 0")
            control("hud-theme 5")

            def unread_pixels(open_panel=False):
                frame = "unread-panel-frame" if open_panel else "unread-frame"
                assert present(frame) == (0.5, 0, 0)
                return int(command("unread-pixels"))

            # Region flags mark any coverage, the cyan icon, bright text, and dark background.
            badge = 1 | 2 | 4
            background = 8
            assert unread_pixels() == 0
            control("hud-off")
            control("hud-unread 9 true false")
            assert unread_pixels() == 0
            control("hud-unread 0 true false")
            control("hud-on")
            assert unread_pixels() == 0
            assert unread_pixels() == 0
            control("hud-unread 9 true false")
            assert unread_pixels() == 0
            time.sleep(0.5)
            assert unread_pixels() == badge

            assert command("chat-open") == "ok"
            assert unread_pixels() == 0
            control("hud-unread 0 true false")
            assert unread_pixels() == 0
            control("hud-unread 9 true false")
            assert command("chat-other") == "ok"
            assert unread_pixels() == 0
            assert command("chat-close") == "ok"
            assert unread_pixels() == badge

            for hidden in ("hud-unread 0 true true", "hud-unread 0 false false"):
                control(hidden)
                assert unread_pixels(open_panel=hidden.endswith("true")) == 0, hidden
                control("hud-unread 9 true false")
                assert unread_pixels() == badge, hidden

            control("hud-unread 0 true false")
            assert unread_pixels() == 0
            control("hud-unread 5 true false")
            assert unread_pixels() == 0
            time.sleep(0.5)
            assert unread_pixels() == badge
            control("hud-theme 9")
            assert unread_pixels() == badge | background

            control("stop")
            assert unread_pixels() == 0
            control(f"start {version_id} false")
            control("hud-theme 5")
            control("hud-on")
            assert unread_pixels() == 0
            control("hud-unread 9 true false")
            assert unread_pixels() == 0
            time.sleep(0.5)
            assert unread_pixels() == badge
            control("stop")
            assert unread_pixels() == 0
            assert int(command("header-pixels")) == 0

            control(f"start {version_id} false")
            control("hud-theme 5")
            control("hud-on")
            control("hud-unread 0 false false")
            assert unread_pixels() == 0

            def post_pending_record():
                control("hud-panel-record -1 1")
                assert unread_pixels() == 0
                time.sleep(0.5)
                assert unread_pixels() == badge

            control("hud-panel-record -1 5")
            assert unread_pixels() == 0
            time.sleep(0.5)
            assert unread_pixels() == 0
            post_pending_record()
            control("hud-panel-record -1 5")
            assert unread_pixels() == badge
            control("hud-unread 9 true false")
            control("hud-panel-record 41 1")
            assert unread_pixels() == 0
            post_pending_record()

            control("hud-panel-dismiss")
            assert unread_pixels() == badge
            control("hud-unread 9 true true")
            assert unread_pixels(open_panel=True) == 0
            control("hud-panel-dismiss")
            assert unread_pixels() == 0
            post_pending_record()

            control("hud-panel-clear")
            assert unread_pixels() == 0
            post_pending_record()
            control("stop")
            assert unread_pixels() == 0

            control(f"start {version_id} false")
            control("hud-theme 2")
            control("hud-status 0")
            time.sleep(0.05)
            assert present("hud-frame") == (0.5, 0, 0)
            time.sleep(3.6)  # An input consumed while the HUD was off would already have expired.
            assert present("hud-frame") == (0.5, 0, 0)
            control("hud-theme 14")  # Compact rows leave room for the status above the blue HUD enable notice.
            control("hud-on")
            time.sleep(0.05)
            present("hud-frame")
            time.sleep(0.5)
            assert present("hud-frame")[0] == 0.5
            green_runs = json.loads(command("hud-green-runs"))
            assert max(green_runs[34:]) > 10, green_runs

            expire_hud_notices(present)
            control("hud-theme 2")
            assert command("gui-tick") == "ok"
            control("hud-status 3")
            time.sleep(0.05)
            present("hud-frame")
            time.sleep(0.5)
            assert present("hud-frame")[:2] == (0.5, 0)
            check_yellow_hud_status_icon(command)

            control("hud-status -2")
            control("stop")
            assert present("hud-frame") == (0.5, 0, 0)
            assert command("graphics-stop") == "ok"
            print(version, "HUD visibility, accent, rounded scale, module list, scene texture and panel unread badge passed WGL checks")
            print(version, "main HUD compute invocations", sorted(set(hud_invocations)))

            assert command("inventory-graphics") == "true"
            control(f"start {version_id} false")
            control("hud-theme 5")
            control("hud-on")

            def inventory_span(advance=True):
                frame = "inventory-frame" if advance else "inventory-frame-unchanged"
                assert present(frame) == (0.5, 0, 0)
                span = int(command("inventory-span"))
                assert span >= 0, span
                return span

            assert inventory_span() == 0
            control("hud-inventory 1 2 3 1 1")
            short_span = inventory_span()
            assert short_span > 0
            control("hud-inventory 1 3 2 1 1")
            long_span = inventory_span()
            assert long_span >= 2 * short_span, (short_span, long_span)

            def check_wide_inventory_hint(context, advance=True):
                span = inventory_span(advance)
                # The flashing red can round faint edge pixels to zero.
                assert span >= 2 * short_span, (context, short_span, span)

            control("hud-inventory 1 2 2 1 1")
            check_wide_inventory_hint("both categories")
            for invalid in (-2, -3, -4):
                control(f"hud-inventory {invalid} 2 2 1 1", 1)
                check_wide_inventory_hint(invalid)
            control("hud-off")
            check_wide_inventory_hint("manual hint with main HUD off")
            control("hud-inventory 1 3 3 1 1")
            assert inventory_span() == 0
            control("hud-inventory 1 2 2 1 1")
            control("hud-on")
            check_wide_inventory_hint("HUD re-enabled")
            for hidden in ("1 3 3 1 1", "1 0 0 0 0", "0 2 2 1 1", "-1 0 0 0 0"):
                control(f"hud-inventory {hidden}")
                assert inventory_span() == 0, hidden
                control("hud-inventory 1 2 2 1 1")
                check_wide_inventory_hint(hidden)

            def inventory_slot(index, item):
                assert command(f"inventory-slot {index} {item}") == "ok"

            def check_short_inventory_hint(context, advance=True):
                span = inventory_span(advance)
                assert 0 < span < 2 * short_span, (context, short_span, span)

            control("hud-watch-inventory 1")
            assert inventory_span(advance=False) == 0
            for slot in (0, 8, 35):
                inventory_slot(slot, "SPLASH")
            for slot in (1, 2, 3, 9):
                inventory_slot(slot, "STEW")
            for slot, kind in ((5, "WRONG_EFFECT"), (6, "NON_SPLASH"), (7, "AIR")):
                inventory_slot(slot, kind)
            check_short_inventory_hint("two hotbar splash and three hotbar stew")
            inventory_slot(3, "EMPTY")
            check_short_inventory_hint("cached count before GUI tick", advance=False)
            assert command("hud-depth-clear") == "ok"
            check_wide_inventory_hint("first depth sample supersedes the swap-only count", advance=False)
            inventory_slot(3, "STEW")
            assert command("hud-depth-clear") == "ok"
            check_wide_inventory_hint("second depth sample on the same tick preserves the count", advance=False)
            assert command("gui-tick") == "ok"
            assert command("hud-combined-clear") == "ok"
            inventory_slot(3, "STEW")
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            inventory_slot(3, "EMPTY")
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            check_short_inventory_hint("first pure depth clear samples three hotbar stew", advance=False)
            check_wide_inventory_hint("stew takes precedence on the next swap", advance=False)
            for invalid in (-2, -3, -4):
                control(f"hud-watch-inventory {invalid}", 1)
                check_wide_inventory_hint(invalid, advance=False)

            control("hud-off")
            check_wide_inventory_hint("watched hint with main HUD off", advance=False)
            inventory_slot(3, "STEW")
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            inventory_slot(3, "EMPTY")
            check_short_inventory_hint("stage 2 runs while the HUD is off", advance=False)
            control("hud-on")
            check_wide_inventory_hint("next GUI tick after re-enabling HUD")

            inventory_slot(9, "EMPTY")
            check_short_inventory_hint("stew missing from storage")
            inventory_slot(4, "SPLASH")
            assert inventory_span() == 0
            inventory_slot(4, "EMPTY")
            check_short_inventory_hint("splash returns to threshold two")
            inventory_slot(35, "EMPTY")
            assert inventory_span() == 0
            inventory_slot(35, "SPLASH")
            check_short_inventory_hint("splash returns to storage")
            control("hud-watch-inventory 2")
            assert inventory_span(advance=False) == 0
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            inventory_slot(9, "STEW")
            control("hud-watch-inventory 1")
            assert inventory_span(advance=False) == 0  # The completed GUI tick does not sample the new filter.
            check_wide_inventory_hint("watch replaced after the depth clear")
            control("hud-watch-inventory 2")
            assert inventory_span(advance=False) == 0
            check_wide_inventory_hint("stew-only watch")

            assert command("inventory-fail") == "ok"
            assert inventory_span() == 0
            assert command("inventory-recover") == "ok"
            assert inventory_span(advance=False) == 0
            check_wide_inventory_hint("new GUI tick after failed scan")
            assert command("inventory-fail") == "ok"
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            assert command("inventory-recover") == "ok"
            assert command("gui-tick") == "ok"
            assert inventory_span(advance=False) == 0
            check_wide_inventory_hint("next swap after failed depth-clear scan", advance=False)
            control("hud-watch-inventory 1")
            assert inventory_span(advance=False) == 0
            check_wide_inventory_hint("both categories after failed scan")
            assert command("inventory-world-off") == "ok"
            check_wide_inventory_hint("world missing at a new GUI tick")
            inventory_slot(9, "EMPTY")
            assert command("inventory-world-on") == "ok"
            check_wide_inventory_hint("world returns with unchanged GUI tick", advance=False)
            check_short_inventory_hint("first valid new tick after world recovery")
            assert command("hud-depth-clear") == "ok"
            inventory_slot(9, "STEW")
            assert command("inventory-world-on") == "ok"
            check_short_inventory_hint("same tick after world replacement", advance=False)
            check_wide_inventory_hint("next GUI tick after world replacement")

            control("hud-inventory 1 2 3 1 1")
            check_short_inventory_hint("manual source supersedes live inventory", advance=False)
            control("hud-watch-inventory 1")
            assert inventory_span(advance=False) == 0
            check_wide_inventory_hint("watch supersedes manual source at the next GUI tick")
            control("hud-inventory -1 0 0 0 0")
            assert inventory_span(advance=False) == 0
            control("hud-inventory 1 2 2 1 1")
            control("hud-watch-inventory -1")
            assert inventory_span(advance=False) == 0

            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            assert command("gui-tick") == "ok"
            control("hud-watch-inventory 1")
            assert inventory_span(advance=False) == 0
            check_wide_inventory_hint("watch after clearing both sources", advance=False)
            assert command("leave") == "ok"
            check_wide_inventory_hint("player missing at a new GUI tick")
            assert command("enter") == "ok"
            check_wide_inventory_hint("new player with unchanged GUI tick", advance=False)
            assert inventory_span() == 0

            inventory_slot(9, "STEW")
            control("module33-config 1 75 1 0 healing")
            assert inventory_span() == 0  # Refill and the paired watch wait for a real depth clear.
            assert command("hud-depth-clear") == "ok"
            check_wide_inventory_hint("paired refill and watch on the consumed swap tick", advance=False)
            inventory_slot(9, "EMPTY")
            assert inventory_span(advance=False) >= 2 * short_span
            control("module33-config -1 75 1 0 healing")
            assert inventory_span() == 0  # The standalone watch can sample at the swap again.

            # Without a host inventory hint, module 33 supplies the original built-in labels.
            control("hud-watch-inventory -1")
            control("hud-inventory -1 0 0 0 0")
            for slot in range(36):
                inventory_slot(slot, "EMPTY")
            inventory_slot(0, "SPLASH")
            inventory_slot(9, "SPLASH")
            control("module33-config 1 75 1 0 healing")
            assert inventory_span() == 0
            assert command("hud-depth-clear") == "ok"
            potions_span = inventory_span(advance=False)
            assert potions_span > 0, potions_span
            inventory_slot(10, "STEW")
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            soup_span = inventory_span(advance=False)
            assert soup_span > 0 and soup_span < potions_span, (potions_span, soup_span)
            control("module33-config -1 75 1 0 healing")
            control("stop")
            assert inventory_span() == 0
            check_inventory_hint_style(version_id, command, control, present)
            assert command("graphics-stop") == "ok"
            print(version, "manual and watched inventory hint selection, sampling, placement and visibility passed WGL checks")
            print(version, "inventory hint coverage, inherited shadow and radar order passed WGL checks")

            assert command("radar-graphics") == "true"
            assert command("radar-scene primary") == "ok"
            control(f"start {version_id} false")
            control("hud-theme 5")
            control("hud-on")

            def radar_frame(frame="hud-frame", *, settings_available=True):
                if frame != "hud-other":
                    assert command("hud-depth-clear") == "ok"
                gamma, *hud_pixels = present(frame)
                assert (gamma == 0.5 if settings_available else math.isnan(gamma)) and hud_pixels == [0, 0]
                pixels = json.loads(command("radar-pixels"))
                assert len(pixels) == 21 and min(pixels) >= 0, pixels
                return pixels

            def radar_markers(pixels, local, player=None, other=None, fireball=None):
                for kind, center, index in zip(("self", "player", "other", "fireball"),
                                               (local, player, other, fireball), (4, 7, 10, 13)):
                    count, x, y = pixels[index:index + 3]
                    if center is None:
                        assert count == 0, (kind, pixels)
                    else:
                        assert 26 <= count <= 64, (kind, pixels)
                        assert abs(x - center[0]) <= 2 and abs(y - center[1]) <= 2, (kind, center, pixels)

            no_radar = [0] * 21
            assert radar_frame() == no_radar  # Construct the clocks.
            assert radar_frame() == no_radar  # Observe the tick before enabling radar.
            radar_settings()
            if version == "1.21.4":
                assert radar_frame("hud-other") == no_radar
            center, player, other, fireball = (110, 85), (60, 85), (110, 55), (110, 115)
            radar_markers(radar_frame(), center)  # Enabling at an observed tick has no earlier samples.
            assert command("gui-tick") == "ok"
            baseline = radar_frame()
            coverage, corner, fill, axis = baseline[:4]
            assert 28_000 < coverage < 30_800 and corner == 0 and 0 < fill < axis, baseline
            radar_markers(baseline, center, player, other, fireball)

            # The host clips the right axis and marker while the left half stays drawable.
            clipped = radar_frame("hud-frame-radar-scissor")
            assert clipped[2:4] == baseline[2:4] and baseline[20] > fill and clipped[20] == 0, (baseline, clipped)
            radar_markers(clipped, None, player)
            assert 9_000 < clipped[0] < 12_000, clipped
            assert radar_frame() == baseline

            # An open panel without records puts a neutral backdrop behind the radar.
            control("hud-unread 0 false true 0.5")
            assert command("gui-tick") == "ok"
            additive = radar_frame()
            inherited = radar_frame("hud-frame-radar-blend")
            assert 12 <= inherited[2] <= 14 and additive[2] > inherited[2] + 2, (additive, inherited)
            assert 49 <= inherited[3] <= 52 and additive[3] > inherited[3] + 4, (additive, inherited)
            assert 74 <= inherited[18] <= 78 and additive[18] > inherited[18] + 3, (additive, inherited)
            assert additive[19] == 0x00ff00 and inherited[19] == 0x0dff0d, (additive, inherited)
            control("hud-unread 0 false false")
            assert radar_frame() == baseline

            radar_settings(preset=-2, expected=1)
            radar_settings(radius=0, expected=1)
            radar_settings(mode=3, expected=1)
            radar_settings(scale="NaN", expected=1)
            assert radar_frame() == baseline

            def radar_color(expected, index=16, *, advance=False):
                if advance:
                    assert command("gui-tick") == "ok"
                rgb = radar_frame()[index]
                actual = tuple(rgb >> shift & 255 for shift in (16, 8, 0))
                assert all(abs(a - b) <= 3 for a, b in zip(actual, expected)), (index, actual, expected)

            control("hud-radar-policy -3 41", 1)
            control("hud-radar-policy 1 41")
            assert radar_frame() == baseline
            radar_color((255, 85, 255), advance=True)
            assert command("radar-name plain") == "ok"
            radar_color((255, 85, 255))
            assert command("gui-tick") == "ok"
            radar_color((255, 255, 255))
            assert command("radar-name child") == "ok"
            assert command("gui-tick") == "ok"
            radar_color((255, 85, 255))
            assert command("radar-name colored") == "ok"

            assert command("radar-teams shared") == "ok"
            control("hud-radar-policy 50 41")  # Object identity, tint, and ID override.
            radar_color((0, 255, 255), advance=True)
            masked = radar_frame("hud-frame-radar-color-mask")[16]
            assert 252 <= masked <= 255, (version, hex(masked))
            radar_color((0, 255, 255))
            assert command("radar-teams prefix") == "ok"
            assert command("gui-tick") == "ok"
            radar_color((255, 128, 0))
            control("hud-radar-policy 52 41")  # Text prefix, tint, and ID override.
            radar_color((0, 255, 255), advance=True)
            control("hud-radar-policy 14 41")  # Both comparisons and hide.
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, other=other, fireball=fireball)
            assert command("radar-teams missing") == "ok"
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline
            control("hud-radar-policy 32 42")
            radar_color((255, 128, 0), index=17, advance=True)
            control("hud-radar-policy 0 41")
            assert command("radar-peer-id -1") == "ok"
            radar_color((255, 128, 0), advance=True)
            assert command("radar-peer-id 41") == "ok"
            radar_color((255, 128, 0))
            control("hud-radar-policy -1 0")
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline

            control("hud-radar-roster -2", 1)
            control("radar-roster-name true null", 1)
            control("hud-radar-roster 2")
            control("radar-roster-name true peer")
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline
            control("radar-roster-name true Peer")
            assert radar_frame() == baseline
            assert command("gui-tick") == "ok"
            radar_color((255, 0, 255))

            assert command("radar-teams shared") == "ok"
            control("hud-radar-policy 50 41")
            radar_color((255, 0, 255), advance=True)
            control("hud-radar-policy 58 41")
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, other=other, fireball=fireball)
            control("hud-radar-policy -1 0")
            control("hud-radar-roster 3")
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, other=other, fireball=fireball)
            control("hud-radar-roster -1")
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline
            control("hud-radar-roster 2")
            radar_color((255, 0, 255), advance=True)

            control("radar-roster-name false Peer")
            radar_color((255, 0, 255))
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline
            assert command("radar-raw-name cc") == "ok"
            control("radar-roster-name true bB")
            assert command("gui-tick") == "ok"
            radar_color((255, 0, 255))  # Both names map to the same original key.
            control("radar-roster-name false cc")
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline
            for name in ("encoded", "empty"):
                assert command("radar-raw-name " + name) == "ok"
                control("radar-roster-name true " + name)
                assert command("gui-tick") == "ok"
                radar_color((255, 0, 255))
                control("radar-roster-name false " + name)
            assert command("radar-name colored") == "ok"
            control("radar-roster-name false peer")
            control("hud-radar-roster -1")
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline

            def exclusion_player(pitch=0, entity_id=41, grounded=True, visible=True, moving=True, in_roster=True,
                                 *, advance=True):
                flags = " ".join(str(value).lower() for value in (grounded, visible, moving, in_roster))
                assert command(f"radar-exclusion-player {pitch} {entity_id} {flags}") == "ok"
                if advance:
                    assert command("gui-tick") == "ok"

            def player_excluded():
                radar_markers(radar_frame(), center, other=other, fireball=fireball)

            control("hud-player-exclusions -2", 1)
            control("hud-player-exclusions 1")  # Observe independently of the radar filter.
            assert command("radar-raw-name Broken") == "ok"
            exclusion_player(pitch=91)
            assert radar_frame() == baseline
            control("hud-player-exclusions 3")
            assert radar_frame() == baseline
            assert command("gui-tick") == "ok"
            player_excluded()
            exclusion_player(pitch=90)
            player_excluded()
            control("hud-player-exclusions -1")
            player_excluded()
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline
            control("hud-player-exclusions 3")
            assert radar_frame() == baseline
            assert command("gui-tick") == "ok"
            player_excluded()
            assert command("panel-settings-off") == "ok"
            assert math.isnan(present("hud-frame")[0])
            assert command("panel-settings-on") == "ok"
            assert command("gui-tick") == "ok"
            player_excluded()

            assert command("radar-raw-name SettingsGap") == "ok"
            exclusion_player()
            assert radar_frame() == baseline
            assert command("panel-settings-off") == "ok"
            exclusion_player(pitch=91)
            assert radar_frame(settings_available=False) == baseline
            assert command("panel-settings-on") == "ok"
            assert radar_frame() == baseline  # The incomplete frame consumed this GUI tick.
            assert command("gui-tick") == "ok"
            player_excluded()

            control("hud-player-exclusions -1")
            assert command("radar-raw-name DisabledTick") == "ok"
            exclusion_player(pitch=91)
            assert radar_frame() == baseline
            control("hud-player-exclusions 3")
            assert radar_frame() == baseline  # The dispatcher consumed the tick with module 6 disabled.
            assert command("gui-tick") == "ok"
            player_excluded()

            for raw_name, pitch, entity_id, hidden in (
                ("123456789012345678", -90, 999999999, False),
                ("1234567890123456789", 0, 41, True),
                ("null", 0, 41, True), ("empty", 0, 41, True),
                ("InvalidId", 0, -1, True), ("encoded", "NaN", 41, False),
            ):
                assert command("radar-raw-name " + raw_name) == "ok"
                exclusion_player(pitch=pitch, entity_id=entity_id)
                if hidden:
                    player_excluded()
                else:
                    assert radar_frame() == baseline

            control("hud-player-exclusions 63")
            assert command("radar-raw-name Candidate") == "ok"
            exclusion_player(grounded=False, visible=False, moving=False, in_roster=False)
            player_excluded()
            exclusion_player(grounded=True, visible=False, moving=False, in_roster=False)
            player_excluded()
            exclusion_player(grounded=False, visible=True, moving=False, in_roster=False)
            player_excluded()
            exclusion_player(grounded=False, visible=False, moving=True, in_roster=False)
            player_excluded()
            stationary_player = (40, 85)
            exclusion_player(grounded=False, visible=False, moving=False)
            radar_markers(radar_frame(), center, stationary_player, other, fireball)
            exclusion_player(grounded=False, visible=False, moving=False, in_roster=False, advance=False)
            radar_markers(radar_frame(), center, stationary_player, other, fireball)
            assert command("gui-tick") == "ok"
            player_excluded()

            assert command("radar-exclusion-roster-failure true") == "ok"
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, stationary_player, other, fireball)
            assert command("radar-exclusion-roster-failure false") == "ok"
            radar_markers(radar_frame(), center, stationary_player, other, fireball)
            assert command("gui-tick") == "ok"
            player_excluded()

            assert command("radar-scene primary") == "ok"
            assert command("radar-raw-name Candidate") == "ok"
            exclusion_player(grounded=False, visible=False, moving=False, advance=False)
            player_excluded()  # The replacement world shares the GUI tick.
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, stationary_player, other, fireball)
            assert command("inventory-world-off") == "ok"
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, stationary_player, other, fireball)
            assert command("radar-scene primary") == "ok"
            assert command("radar-raw-name Candidate") == "ok"
            exclusion_player(grounded=False, visible=False, moving=False, in_roster=False, advance=False)
            radar_markers(radar_frame(), center, stationary_player, other, fireball)
            assert command("gui-tick") == "ok"
            player_excluded()
            control("hud-player-exclusions -1")
            assert command("radar-scene primary") == "ok"
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline

            def roster_reads():
                return int(command("radar-exclusion-roster-reads"))

            radar_settings(preset=-1)
            control("hud-player-exclusions 21")  # Ground history precedes the online roster.
            exclusion_player(grounded=False, in_roster=False, advance=False)
            assert command("radar-exclusion-roster-failure true") == "ok"
            reads = roster_reads()
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            assert radar_frame() == no_radar
            assert roster_reads() == reads
            assert command("radar-exclusion-roster-failure false") == "ok"
            control("hud-player-exclusions 5")
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            assert roster_reads() == reads + 2  # An empty roster is read for each qualifying player.
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            assert radar_frame() == no_radar
            assert roster_reads() == reads + 2
            exclusion_player(in_roster=True, advance=False)
            assert radar_frame() == no_radar
            assert roster_reads() == reads + 3  # Both players share the populated roster.

            control("hud-player-exclusions -1")
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            assert command("gui-tick") == "ok"
            control("hud-player-exclusions 5")
            assert radar_frame() == no_radar
            assert roster_reads() == reads + 3
            assert command("hud-depth-clear") == "ok"
            assert roster_reads() == reads + 4
            control("hud-player-exclusions -1")
            assert command("radar-scene primary") == "ok"
            assert command("gui-tick") == "ok"
            assert radar_frame() == no_radar
            radar_settings()
            assert radar_frame() == baseline

            # Phase 16 reuses body heading endpoints until the next GUI tick.
            assert command("radar-view 0 180 0.5") == "ok"
            assert radar_frame() == baseline
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, (110, 122.5), (70, 85), (150, 85))
            if version == "1.21.4":
                assert command("radar-view 0 0 0.5 true") == "ok"
                assert radar_frame() == baseline
                assert command("radar-view 0 180 0.5 true") == "ok"
                radar_markers(radar_frame(), center, (110, 122.5), (70, 85), (150, 85))
            assert command("radar-view 0 0 1") == "ok"
            radar_markers(radar_frame(), center, (170, 85), (100, 115), (100, 55))
            assert command("radar-view 0 0 0.5") == "ok"
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            assert command("radar-move-player") == "ok"
            assert command("gui-tick") == "ok"
            assert command("radar-view 0 180 1") == "ok"
            assert command("hud-depth-clear") == "ok"
            # The first clear freezes positions. The first swap reads yaw for that snapshot.
            radar_markers(radar_frame(), center, (170, 85), (100, 115), (100, 55))
            radar_markers(radar_frame(), center, (180, 85), (100, 115), (100, 55))

            assert command("radar-scene primary") == "ok"
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline
            assert command("radar-move-player") == "ok"
            assert radar_frame() == baseline
            assert command("hud-combined-clear") == "ok"
            assert command("gui-tick") == "ok"
            moved_player = (35, 85)
            radar_markers(radar_frame(), center, moved_player, other, fireball)

            radar_settings(mode=1, fireballs=False)
            radar_markers(radar_frame(), center, moved_player, other, fireball)
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, other=other)
            radar_settings(mode=0, fireballs=True)
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, moved_player, fireball=fireball)
            radar_settings(mode=2, fireballs=False, scale=0.75)
            assert command("gui-tick") == "ok"
            smaller = radar_frame()
            assert 14_000 < smaller[0] < coverage, smaller
            radar_markers(smaller, (85, 66.25), (28.75, 66.25), (85, 43.75))

            radar_settings()
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, moved_player, other, fireball)
            # A same-tick replacement preserves the sampled center and markers until the next depth tick.
            assert command("radar-scene edge") == "ok"
            radar_markers(radar_frame(), center, moved_player, other, fireball)
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, (20, 85))
            assert command("radar-view 0 0 0") == "ok"
            radar_markers(radar_frame(), center, (20, 85), fireball=(150, 85))
            assert command("hud-depth-clear") == "ok"
            assert command("radar-scene empty") == "ok"
            radar_markers(radar_frame(), center, (20, 85))
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center)
            assert command("radar-scene primary") == "ok"
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline

            assert command("inventory-world-off") == "ok"
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline
            assert command("radar-scene primary") == "ok"
            assert command("radar-move-player") == "ok"
            assert radar_frame() == baseline
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, moved_player, other, fireball)

            assert command("panel-settings-off") == "ok"
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(settings_available=False), center, moved_player, other, fireball)
            assert command("panel-settings-on") == "ok"
            assert command("radar-scene primary") == "ok"
            radar_markers(radar_frame(), center, moved_player, other, fireball)
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline

            control("hud-theme 13")  # Reserve a row above radar for the FPS caption.
            lowered = radar_frame()
            offset = lowered[6] - baseline[6]
            assert offset > 0, lowered
            lowered_markers = tuple((x, y + offset) for x, y in (center, player, other, fireball))
            radar_markers(lowered, *lowered_markers)
            control("hud-off")
            assert radar_frame() == baseline
            control("hud-on")
            radar_markers(radar_frame(), *lowered_markers)
            control("hud-theme 5")
            assert radar_frame() == baseline
            radar_settings(preset=0)
            assert command("radar-move-player") == "ok"
            assert command("gui-tick") == "ok"
            assert radar_frame() == no_radar
            radar_settings()
            assert radar_frame() == baseline
            assert command("gui-tick") == "ok"
            radar_markers(radar_frame(), center, moved_player, other, fireball)
            radar_settings(preset=-1)
            assert radar_frame() == no_radar
            radar_settings()
            radar_markers(radar_frame(), center, moved_player, other, fireball)
            assert command("radar-scene primary") == "ok"
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline

            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            assert command("enter") == "ok"  # The swap still uses the player staged by this clear.
            assert command("radar-view 90 90 0.5") == "ok"
            assert radar_frame() == baseline
            assert radar_frame() == baseline  # Same-tick clears preserve the retained player.
            assert command("leave") == "ok"
            assert command("gui-tick") == "ok"
            assert radar_frame() == no_radar
            assert command("enter") == "ok"
            assert command("radar-scene primary") == "ok"
            assert radar_frame() == no_radar
            assert command("gui-tick") == "ok"
            assert radar_frame() == baseline
            assert command("trajectory-scene entity") == "ok"
            control("trajectory-config -2", 1)
            control("hud-radar-policy 32 4242")
            control("trajectory-config 129")
            assert radar_frame() == baseline
            radar_color((255, 0, 0), advance=True)  # Radar samples before the trajectory publishes its hit.
            radar_color((255, 128, 0), advance=True)
            assert command("trajectory-scene block") == "ok"
            radar_color((255, 128, 0))
            radar_color((255, 128, 0), advance=True)  # The block result clears the ID after radar samples.
            radar_color((255, 0, 0), advance=True)
            control("trajectory-config -1")

            # A new client session starts with an empty Friends roster.
            assert command("radar-scene primary") == "ok"
            assert command("radar-raw-name Peer") == "ok"
            control("hud-radar-roster 2")
            assert command("gui-tick") == "ok"
            unlisted_color = radar_frame()[16]
            assert unlisted_color and unlisted_color != 0xFF00FF
            control("radar-roster-name true Peer")
            radar_color((255, 0, 255), advance=True)
            control("stop")
            assert radar_frame() == no_radar
            control(f"start {version_id} false")
            control("hud-theme 5")
            control("hud-on")
            control("hud-radar-roster 2")
            radar_settings()
            radar_frame()
            radar_frame()
            assert command("gui-tick") == "ok"
            assert radar_frame()[16] == unlisted_color
            control("stop")
            assert radar_frame() == no_radar
            assert command("graphics-stop") == "ok"
            print(version, "radar geometry, exclusions, roster colors and session reset passed WGL checks")

            assert command("warning-graphics") == "true"
            assert command("warning-scene approach") == "ok"
            fireball_settings(expected=3)
            control(f"start {version_id} false")
            control("hud-theme 5")
            control("hud-on")
            fireball_settings()
            no_warning = [0, 0, 0, 0]

            def warning_scene(scene):
                assert command("warning-scene " + scene) == "ok"
                assert command("gui-tick") == "ok"

            def warning_frame(kind="warning-frame"):
                assert present(kind) == (0.5, 0, 0)
                pixels = json.loads(command("warning-pixels"))
                assert len(pixels) == 4 and min(pixels) >= 0, (kind, pixels)
                return pixels

            def warning_arrow(x, kind="warning-frame", *, y=144, tolerance=10):
                pixels = warning_frame(kind)
                assert pixels[0] > 0 and pixels[3] == 0, pixels
                assert abs(pixels[1] - x) < tolerance and abs(pixels[2] - y) < tolerance, (x, y, pixels)
                return pixels[1]

            assert warning_frame("warning-frame-swap") == no_warning  # Construct the clocks before the depth clear.
            first_person = warning_arrow(132)
            clears = int(command("warning-clears"))
            warning_arrow(132, "warning-frame-no-clear")
            warning_arrow(132, "warning-frame-combined")
            orthographic = warning_arrow(156, "warning-frame-ortho")
            assert orthographic > first_person + 12
            # The first clear publishes the orthographic projection for both calls this frame.
            # The warning's pulse can move the color-thresholded centroid by one pixel.
            orthographic_first = warning_arrow(156, "warning-frame-ortho-first")
            assert abs(orthographic_first - orthographic) <= 1, (orthographic_first, orthographic)
            warning_arrow(132)
            if version == "1.21.4":
                assert int(command("warning-clears")) == clears + 5
                assert command("warning-camera 1") == "ok"
                assert command("warning-clip miss") == "ok"
                rear = warning_arrow(117)
                assert command("warning-clip half") == "ok"
                clipped = warning_arrow(123)
                assert rear + 3 < clipped < first_person - 4, (rear, clipped, first_person)
                assert command("warning-camera 2") == "ok"
                warning_arrow(20)
                assert command("warning-camera 0") == "ok"

            shifted = warning_arrow(154, "warning-frame-shifted")
            unshifted = warning_arrow(132)
            assert shifted > unshifted + 12, (version, shifted, unshifted)
            assert command("hud-display 4 288") == "ok"
            assert command("gui-tick") == "ok"
            assert warning_frame("warning-frame-shifted") == no_warning
            assert command("hud-display 176 288") == "ok"
            assert command("gui-tick") == "ok"
            warning_arrow(132, "warning-frame-no-clear")
            warning_arrow(132)

            fireball_settings(enabled=False)
            control("trajectory-config 1")  # Keep phase 14 active without any fireball callback.
            assert warning_frame("warning-frame-shifted") == no_warning
            control("trajectory-config -1")
            fireball_settings()
            warning_arrow(132, "warning-frame-no-clear")

            fireball_settings(mode=1, distance=0.5)
            warning_arrow(163)
            assert warning_frame("warning-frame-blend") == no_warning
            warning_arrow(163)
            fireball_settings(scale="NaN", expected=1)
            warning_arrow(163)
            fireball_settings(mode=2, label=True)
            caption = warning_frame()
            assert caption[:3] == no_warning[:3] and caption[3] > 0, caption
            # The caption-only immediate draw should leave the seeded gray pixels intact.
            assert warning_frame("warning-frame-blend") == no_warning
            assert warning_frame()[3] > 0
            fireball_settings()
            for scene in ("away", "near", "empty"):
                warning_scene(scene)
                assert warning_frame() == no_warning, scene
            warning_scene("approach")
            warning_arrow(132)
            fireball_settings(enabled=False)
            warning_scene("empty")
            assert warning_frame() == no_warning
            assert command("warning-entities approach") == "ok"
            fireball_settings(mode=2, label=True)
            assert warning_frame() == no_warning  # Enabling at the same tick keeps the previously sampled empty group.
            assert command("gui-tick") == "ok"
            assert warning_frame("warning-frame-no-clear") == no_warning  # An exchange cannot refresh the group.
            assert warning_frame()[3] > 0  # The first pure-depth clear at the new tick publishes the fireball.
            fireball_settings()
            warning_arrow(132)

            split_frame = "warning-frame-swap"

            assert command("warning-scene empty") == "ok"
            assert command("gui-tick") == "ok"
            assert command("warning-combined-clear") == "ok"
            assert command("warning-entities approach") == "ok"
            assert command("warning-clear") == "ok"
            assert command("warning-entities left") == "ok"
            assert command("gui-tick") == "ok"
            assert command("warning-clear") == "ok"
            warning_arrow(132, split_frame)  # The first pure clear supplies the right-hand member and projection.
            assert command("warning-clear") == "ok"
            warning_arrow(44, split_frame)

            assert command("warning-scene approach") == "ok"
            assert command("gui-tick") == "ok"
            assert command("warning-camera-x 3 -1") == "ok"
            assert command("warning-clear") == "ok"
            assert command("warning-camera-x 12 12") == "ok"
            assert command("render-partial 0") == "ok"
            warning_arrow(143, split_frame)  # Stage 16 interpolates the kept endpoints with the latest partial tick.
            assert command("warning-clear") == "ok"
            assert command("render-partial 1") == "ok"
            warning_arrow(99, split_frame)  # The same GUI tick retains both endpoints across the swap.
            assert command("render-timer false") == "ok"
            warning_arrow(99, split_frame)  # The swap frame retains its full-tick fallback with no timer object.
            assert command("render-timer true") == "ok"
            assert command("render-partial 1") == "ok"
            assert command("gui-tick") == "ok"
            assert command("warning-clear") == "ok"
            assert warning_frame(split_frame) == no_warning  # The new X=12 makes the fireball head away.

            assert command("warning-scene away") == "ok"
            assert command("gui-tick") == "ok"
            assert command("warning-clear") == "ok"
            assert command("warning-position 4 -8 0 -8") == "ok"
            assert command("warning-velocity -1 0.25") == "ok"
            warning_arrow(110, split_frame)  # Stage 16 first reads the previous position and velocity.
            assert command("warning-position 1 -2 4 -8") == "ok"
            assert command("warning-velocity 1 -0.25") == "ok"
            assert command("warning-bounds -2 -8") == "ok"
            assert command("warning-clear") == "ok"
            warning_arrow(44, split_frame)  # The changed box uses the earlier position and velocity.
            assert command("gui-tick") == "ok"
            assert command("warning-clear") == "ok"
            assert warning_frame(split_frame) == no_warning

            warning_scene("approach")
            assert command("warning-clear") == "ok"
            assert command("warning-position 1 -2 1 -2") == "ok"
            assert warning_frame(split_frame) == no_warning  # The current position is also read at Stage 16.

            assert command("warning-scene away") == "ok"
            assert command("gui-tick") == "ok"
            assert command("chat-other") == "ok"
            assert command("warning-clear") == "ok"
            assert warning_frame(split_frame) == no_warning
            assert command("warning-velocity -1 0.25") == "ok"
            assert command("chat-close") == "ok"
            assert command("warning-clear") == "ok"
            warning_arrow(132, split_frame)  # The visible HUD first reads velocity in the same GUI tick.

            for show_fireballs in (False, True):
                radar_settings(mode=0, fireballs=show_fireballs, scale=0.2)
                assert command("warning-scene away") == "ok"
                assert command("gui-tick") == "ok"
                assert command("warning-clear") == "ok"
                assert command("warning-position 1 -2 1 -2") == "ok"
                assert command("warning-velocity -1 0.25") == "ok"
                if show_fireballs:
                    warning_arrow(132, split_frame)  # Stage 2 radar fills the endpoints and velocity is still live.
                else:
                    assert warning_frame(split_frame) == no_warning
            radar_settings(preset=0)

            assert command("warning-scene flight") == "ok"
            control("trajectory-config 2625")  # Green fireball trajectory and an empty hand.
            assert command("gui-tick") == "ok"
            assert command("warning-clear") == "ok"
            flight_clips = int(command("trajectory-clip-calls"))
            assert flight_clips > 0
            assert command("warning-velocity -1 0.25") == "ok"
            assert warning_frame(split_frame) == no_warning  # The new path sampled the outward velocity.
            assert command("warning-velocity 1 -0.25") == "ok"
            assert command("gui-tick") == "ok"
            assert command("warning-clear") == "ok"
            assert int(command("trajectory-clip-calls")) == flight_clips
            assert command("warning-velocity -1 0.25") == "ok"
            warning_arrow(132, split_frame)  # A cached path leaves velocity for Stage 16 to read.
            control("trajectory-config -1")

            warning_scene("approach")
            assert command("warning-clear") == "ok"
            assert command("warning-scene left") == "ok"
            warning_arrow(132, split_frame)  # Replacing the live world does not invalidate the retained wrappers.
            assert command("warning-clear") == "ok"
            warning_arrow(132, split_frame)  # Another pure clear at the same tick keeps the same wrappers.
            assert command("gui-tick") == "ok"
            assert command("warning-clear") == "ok"
            warning_arrow(44, split_frame)
            warning_scene("approach")

            def module_colors(active):
                blue, green, red_name, red_detail, name_peak, detail_peak = json.loads(command("warning-list-pixels"))
                colors = [blue, green, red_name, red_detail]
                shown, hidden = (colors[2:], colors[:2]) if active else (colors[:2], colors[2:])
                assert min(shown) > 0 and hidden == [0, 0], (active, colors)
                if active:
                    assert name_peak > 1.5 * detail_peak, (name_peak, detail_peak)

            control("warning-list 20 true")
            warning_arrow(132)
            module_colors(True)
            assert command("camera-off") == "ok"
            assert warning_frame() == no_warning
            assert json.loads(command("warning-list-pixels")) == [0] * 6
            warning_scene("away")
            assert warning_frame() == no_warning
            module_colors(True)
            assert warning_frame() == no_warning
            module_colors(False)

            warning_scene("approach")
            warning_arrow(132)
            module_colors(False)  # Rows rebuild before the first active warning refresh.
            warning_arrow(132)
            module_colors(True)
            fireball_settings(enabled=False)
            assert warning_frame() == no_warning
            module_colors(True)
            control("warning-list 20 false")
            assert warning_frame() == no_warning
            module_colors(False)
            control("warning-list 21 true")
            assert warning_frame() == no_warning
            module_colors(False)
            control("warning-list 20 true")
            assert warning_frame() == no_warning
            module_colors(True)

            if version == "1.21.4":
                warning_scene("away")
                fireball_settings()
                assert warning_frame("warning-frame-ortho") == no_warning
                module_colors(True)  # The pure clear captures the away scene before the list rebuild.
                assert warning_frame("warning-frame-no-clear") == no_warning
                module_colors(False)

                assert command("warning-scene approach") == "ok"
                assert command("warning-camera 1") == "ok"
                assert command("warning-eye-height 2.5 6") == "ok"
                assert command("gui-tick") == "ok"
                textures = int(command("secondary-texture 34067"))  # GL_TEXTURE_CUBE_MAP

                def bind_texture():
                    nonlocal textures
                    textures += 1
                    assert int(command("secondary-texture 3553")) == textures  # GL_TEXTURE_2D

                def warning_eye_frame(ray_y, draw_eye):
                    assert command("warning-clear") == "ok"
                    observed_y = float(command("warning-clip-origin-y"))
                    assert math.isclose(observed_y, ray_y, abs_tol=0.00001), (ray_y, observed_y)
                    # The rear view projects the fireball at depth 8 + 4. The triangle's centroid is
                    # four pixels from its projected center toward its base.
                    dx = 88 * 4 / 12
                    dy = 144 * draw_eye / 12
                    centroid_scale = 1 - 4 / math.hypot(dx, dy)
                    warning_arrow(88 + dx * centroid_scale, split_frame, y=144 + dy * centroid_scale, tolerance=3)

                warning_eye_frame(0, 2.5)  # Without history, Stage 14 clips from the feet and Stage 16 uses view cS().
                assert command("gui-tick") == "ok"
                bind_texture()
                bind_texture()
                warning_eye_frame(1.5, 1.5)  # Local cS()=6 produces history (0, 3), sampled at partial tick 0.5.
                bind_texture()
                warning_eye_frame(1.5, 1.5)  # A new frame permits another bind without advancing the same GUI tick.
                bind_texture()
                assert command("gui-tick") == "ok"
                bind_texture()
                warning_eye_frame(1.5, 1.5)  # A second bind remains inert even if the GUI tick advances mid-frame.
                bind_texture()
                warning_eye_frame(3.75, 3.75)  # The next frame's first bind updates history to (3, 4.5).
                assert command("warning-camera 0") == "ok"
                assert command("warning-eye-height 0 1.62") == "ok"

            fireball_settings()
            check_world_raster_cache(version, command, control, swap)
            control("stop")
            clears = int(command("warning-clears"))
            assert warning_frame() == no_warning
            assert int(command("warning-clears")) == clears + (version == "1.21.4")
            assert command("graphics-stop") == "ok"
            print(version, "fireball warning timing, modes, linked list colors, projection and GL state passed WGL checks")

            assert command("trajectory-graphics") == "true"
            assert command("trajectory-scene miss") == "ok"
            assert command("trajectory-steady") == "ok"
            control(f"start {version_id} false")
            control("trajectory-config 69")  # Native line, with HUD drawing disabled.

            def trajectory_frame(kind="trajectory-frame"):
                assert present(kind) == (0.5, 0, 0)
                colors = json.loads(command("trajectory-pixels"))
                assert len(colors) == 2 and min(colors) >= 0, (kind, colors)
                return colors

            no_trajectory = [0, 0]
            assert trajectory_frame("trajectory-frame-no-clear") == no_trajectory
            clears = int(command("trajectory-clears"))
            line = trajectory_frame()
            assert line[0] > 0 and line[1] == 0, line
            assert int(command("trajectory-clears")) == clears + 1
            assert trajectory_frame("trajectory-frame-no-clear") == no_trajectory
            assert int(command("trajectory-clears")) == clears + 1
            assert command("trajectory-shift-player") == "ok"
            assert trajectory_frame() == line  # The previous position stays cached until the GUI tick changes.
            assert command("gui-tick") == "ok"
            assert trajectory_frame() == no_trajectory
            assert command("trajectory-unshift-player") == "ok"
            assert trajectory_frame() == no_trajectory
            assert command("gui-tick") == "ok"
            assert trajectory_frame() == line
            control("trajectory-config 5")  # Screen-space strip.
            ribbon = trajectory_frame()
            assert ribbon[0] > 0 and ribbon[1] == 0, ribbon

            assert command("trajectory-scene block") == "ok"
            assert command("trajectory-steady") == "ok"
            control("trajectory-config 41")
            assert command("gui-tick") == "ok"
            block = trajectory_frame()
            assert block[0] > 0 and block[1] == 0, block
            clips = int(command("trajectory-clip-calls"))
            clears = int(command("trajectory-clears"))
            assert trajectory_frame("trajectory-frame-depth") == block
            assert int(command("trajectory-depth-pixels")) == 0
            assert int(command("trajectory-clip-calls")) == clips + 1
            assert int(command("trajectory-clears")) == clears + 1
            control("trajectory-config 9")
            # The animated rings can briefly fall between pixel centers.
            deadline = time.monotonic() + 2.1
            while True:
                flat = trajectory_frame()
                assert flat[1] == 0, flat
                if flat[0] > 0:
                    break
                assert time.monotonic() < deadline, flat
                time.sleep(0.05)
            assert command("trajectory-scene entity") == "ok"
            assert command("trajectory-steady") == "ok"
            control("trajectory-config 49")
            assert command("gui-tick") == "ok"
            entity = trajectory_frame()
            assert entity[0] == 0 and entity[1] > 0, entity
            assert command("trajectory-shift-target") == "ok"
            assert trajectory_frame() == entity
            assert command("gui-tick") == "ok"
            assert trajectory_frame() == no_trajectory
            assert command("trajectory-unshift-target") == "ok"
            assert trajectory_frame() == no_trajectory
            assert command("gui-tick") == "ok"
            assert trajectory_frame() == entity
            control("trajectory-palette -2", 1)
            control("trajectory-palette 0")
            control("trajectory-config 85")
            colored = trajectory_frame()
            assert colored[0] == 0 and colored[1] > 0, colored
            control("trajectory-palette -1")
            assert trajectory_frame()[0] > 0
            assert command("trajectory-scene empty") == "ok"
            assert command("gui-tick") == "ok"
            assert trajectory_frame() == no_trajectory

            assert command("trajectory-scene flying") == "ok"
            control("trajectory-config 577")  # Cached fireball line with an empty hand.
            assert command("gui-tick") == "ok"
            flying = trajectory_frame()
            assert flying[0] > 0 and flying[1] == 0, flying
            assert command("trajectory-flight-still") == "ok"
            assert trajectory_frame() == flying
            assert command("gui-tick") == "ok"
            assert trajectory_frame("trajectory-frame-no-clear") == no_trajectory
            aged = trajectory_frame()  # The first matching depth clear advances the cache at the observed tick.
            assert 0 < aged[0] < flying[0] and aged[1] == 0, (flying, aged)
            control("trajectory-config 2627")  # Change the color setting while preserving the flight.
            assert trajectory_frame() == aged
            for _ in range(4):
                assert command("gui-tick") == "ok"
                assert trajectory_frame()[0] > 0
            assert command("gui-tick") == "ok"
            assert trajectory_frame() == no_trajectory

            assert command("trajectory-scene flying") == "ok"
            control("trajectory-config 577")
            assert command("trajectory-player-respawn") == "ok"
            assert command("gui-tick") == "ok"
            assert trajectory_frame() == flying
            assert command("trajectory-flight-still") == "ok"
            assert command("position-trail-timers 0 0 0") == "ok"
            assert command("gui-tick") == "ok"
            assert trajectory_frame() == no_trajectory

            control("trajectory-config -1")
            assert command("trajectory-scene entity") == "ok"
            assert command("gui-tick") == "ok"
            control("associated-marker -2", 1)
            control("associated-marker 0")
            control("hud-radar-policy 0 41")
            assert trajectory_frame() == no_trajectory  # The offscreen fixture is still inactive.

            def focused_marker_frame(kind="trajectory-frame"):
                pixels = trajectory_frame(kind)
                if command("trajectory-foreground") != "3":
                    raise MovementFixtureFocusLost("the fixture window lost foreground activation")
                return pixels

            try:
                if command("trajectory-focus") != "true":
                    raise MovementFixtureFocusLost("Windows denied foreground activation")
                deadline = time.monotonic() + 1.0
                while True:
                    pulse = focused_marker_frame("trajectory-frame-cull-all")
                    assert pulse[1] == 0, pulse
                    if pulse[0] > 0:
                        break
                    assert time.monotonic() < deadline, pulse
                    time.sleep(0.05)
                assert focused_marker_frame("trajectory-frame-reverse-blend") == no_trajectory
                assert focused_marker_frame("trajectory-frame-no-clear") == no_trajectory
                control("associated-marker 1")
                assert command("associated-close-view") == "ok"
                assert command("gui-tick") == "ok"  # Refresh the world camera endpoints for the new view.
                rounded = focused_marker_frame()
                assert rounded[0] > 0 and rounded[1] == 0, rounded
                assert focused_marker_frame("trajectory-frame-reverse-blend") == no_trajectory
                assert focused_marker_frame("trajectory-frame-cull-all") == no_trajectory
                bottom = int(command("associated-bottom"))
                # The red/cyan pixel probe only tracks a colored marker; under
                # the default white policy the bottom stays at the sentinel and
                # the score/crouch offset cannot be measured here.
                probe = bottom < 288
                assert command("associated-score") == "ok"
                assert command("gui-tick") == "ok"  # Refresh the scoreboard cache.
                assert focused_marker_frame()[0] > 0
                if probe:
                    assert int(command("associated-bottom")) > bottom
                assert command("associated-crouch") == "ok"
                assert command("gui-tick") == "ok"
                assert focused_marker_frame()[0] > 0
                if probe:
                    assert int(command("associated-bottom")) < bottom
                assert command("associated-normal") == "ok"
                assert command("gui-tick") == "ok"
                assert command("trajectory-shift-target") == "ok"
                assert command("gui-tick") == "ok"
                assert focused_marker_frame() == no_trajectory
                assert command("trajectory-unshift-target") == "ok"
                assert command("gui-tick") == "ok"
                assert focused_marker_frame() == rounded

                assert command("radar-teams shared") == "ok"
                control("hud-radar-policy 18 41")
                assert command("gui-tick") == "ok"
                assert focused_marker_frame() == no_trajectory
                assert int(command("associated-cyan-pixels")) > 0
                control("hud-radar-roster 2")
                control("radar-roster-name true Peer")
                listed = focused_marker_frame()
                assert listed[0] == 0 and listed[1] > 0, listed
                assert int(command("associated-cyan-pixels")) == 0
                assert command("chat-open") == "ok"
                try:
                    assert focused_marker_frame() == no_trajectory
                finally:
                    assert command("chat-close") == "ok"

                control("hud-radar-roster -1")
                control("hud-radar-policy 0 4242")
                assert focused_marker_frame() == no_trajectory
                control("trajectory-config 1")  # Stage 14 uses the freshly published hit without visible trajectory lines.
                assert command("gui-tick") == "ok"
                assert focused_marker_frame() == rounded
                assert command("trajectory-scene empty") == "ok"
                assert command("gui-tick") == "ok"
                assert focused_marker_frame() == no_trajectory
                print(version, "associated marker shapes, foreground, hit priority and color passed WGL checks")
            except MovementFixtureFocusLost as reason:
                print(version, f"associated marker focus cases unavailable because {reason}")
            control("associated-marker -1")
            control("trajectory-config -1")

            control("stop")
            clears = int(command("trajectory-clears"))
            assert trajectory_frame() == no_trajectory
            assert int(command("trajectory-clears")) == clears + 1
            assert command("graphics-stop") == "ok"
            print(version, "held and flying trajectories, collision markers, GUI age and GL state passed WGL checks")

            assert command("panel-count-graphics") == "true"
            control(f"start {version_id} false")
            control("hud-theme 5")
            control("hud-on")

            def panel_count_pixels():
                assert present("panel-count-frame") == (0.5, 0, 0)
                pixels = int(command("panel-count-pixels"))
                assert pixels >= 0, pixels
                return pixels

            assert panel_count_pixels() == 0
            control("hud-panel-count 1 12 1 true")
            assert panel_count_pixels() == 0
            control("hud-unread 0 true true")
            assert panel_count_pixels() == CLIPPED_STATUS_CAPTION
            control("hud-unread 0 false true")
            assert panel_count_pixels() == CLIPPED_STATUS_CAPTION
            control("hud-panel-count -2 12 1 true", 1)
            assert panel_count_pixels() == CLIPPED_STATUS_CAPTION
            for hidden in ("1 12 1 false", "1 0 1 true", "1 -3 1 true", "-1 0 0 false"):
                control(f"hud-panel-count {hidden}")
                assert panel_count_pixels() == 0, hidden
                control("hud-panel-count 1 12 1 true")
                assert panel_count_pixels() == CLIPPED_STATUS_CAPTION, hidden
            control("hud-unread 0 true false")
            assert panel_count_pixels() == 0
            control("hud-unread 0 true true")
            assert panel_count_pixels() == CLIPPED_STATUS_CAPTION
            control("stop")
            assert panel_count_pixels() == 0
            assert command("graphics-stop") == "ok"
            print(version, "open-panel count, right anchor, scissor and visibility passed WGL checks")

            assert command("panel-history-graphics") == "true"
            control(f"start {version_id} false")
            control("hud-theme 5")
            control("hud-on")
            control("hud-unread 0 true false")

            def history_pixels():
                return read_history_pixels(command, present)

            control("hud-panel-record 42 0 1")
            assert history_pixels() == EMPTY_HISTORY
            assert history_pixels() == EMPTY_HISTORY
            control("hud-panel-record -1 0 2")
            control("hud-unread 0 true true")
            bottom = history_pixels()
            assert bottom.red == bottom.badge == 0 and bottom.cyan > 0, bottom
            assert bottom.gray_bands >= 4 and bottom.caption_pixels > 0, bottom

            control("hud-panel-settings -2", 1)
            control("hud-panel-settings 1")  # Only the open panel is visible.
            control("hud-off")
            assert history_pixels() == bottom
            control("hud-unread 0 true false")
            assert history_pixels() == EMPTY_HISTORY
            time.sleep(0.5)
            assert history_pixels() == EMPTY_HISTORY

            control("hud-panel-settings 3")
            assert history_pixels() == EMPTY_HISTORY  # Begin the closed badge's slide-in.
            time.sleep(0.5)
            unread = history_pixels()
            assert unread.badge > 0 and unread.cyan == unread.caption_pixels == 0, unread
            control("hud-unread 0 true true")
            assert history_pixels() == bottom
            control("hud-panel-settings 0")
            assert history_pixels() == EMPTY_HISTORY
            control("hud-on")
            control("hud-unread 0 true true")
            assert history_pixels() == EMPTY_HISTORY
            control("hud-panel-settings 1")
            assert history_pixels() == EMPTY_HISTORY  # Disable closed the panel without marking history read.
            control("hud-panel-settings -1")
            control("hud-unread 0 true true")
            assert history_pixels() == bottom
            print(version, "independent HUD panel and closed badge switches passed WGL checks")

            # Restore the records with the badge entrance clock reset for the scrolling checks.
            control("hud-panel-clear")
            control("hud-unread 0 true false")
            assert history_pixels() == EMPTY_HISTORY
            control("hud-panel-record 42 0 1")
            control("hud-panel-record -1 0 2")
            control("hud-unread 0 true true")
            assert history_pixels() == bottom

            control("hud-panel-text-scale 0", 1)
            control("hud-panel-text-scale NaN", 1)
            assert history_pixels() == bottom
            control("hud-panel-text-scale 1.25")
            larger = history_pixels()
            assert larger.cyan > bottom.cyan and larger.badge == 0, (bottom, larger)
            control("hud-panel-text-scale 1")
            assert history_pixels() == bottom

            control("hud-panel-scroll 120")
            earlier = history_pixels()
            assert earlier.cyan == earlier.badge == 0 and earlier.gray_bands >= 4, earlier
            control("hud-panel-scroll 2147483647")
            top = history_pixels()
            assert top.red > 0 and top.cyan == top.badge == 0, top
            assert top.gray_bands >= 4, top
            control("hud-panel-scroll 2147483647")
            assert history_pixels() == top

            clipped = []
            for _ in range(8):
                control("hud-panel-scroll -4")
                clipped.append(history_pixels())
            assert any(pixels.top == 24 and 0 < pixels.red < top.red for pixels in clipped), (top, clipped)
            control("hud-panel-scroll -2147483648")
            assert history_pixels() == bottom

            control("hud-panel-scroll 2147483647")
            assert history_pixels() == top
            control("hud-unread 0 true false")
            assert history_pixels() == EMPTY_HISTORY
            control("hud-unread 0 true true")
            assert history_pixels() == bottom
            control("hud-panel-clear")
            assert history_pixels() == EMPTY_HISTORY
            control("hud-panel-scroll 2147483647")
            control("hud-panel-record 43 0 2")
            after_clear = history_pixels()
            assert after_clear.red == after_clear.caption_pixels == after_clear.badge == 0 and after_clear.cyan > 0, after_clear
            check_panel_history_markers(command, control, present)
            check_panel_history_text(command, control, present)
            control("stop")
            assert history_pixels() == EMPTY_HISTORY
            assert command("graphics-stop") == "ok"
            print(version, "panel history text, batch capacity, markers, wrapping, scissor, and scrolling passed WGL checks")

            assert check_panel_history_scissor(version, version_id, command, control, present)

            assert command("panel-chrome-graphics") == "true"
            control(f"start {version_id} false")
            assert present("swap") == (0.5,)
            control("hud-theme 5")
            control("hud-on")

            ChromePixels = namedtuple(
                "ChromePixels", "side top bottom body footer caret tint status_red status_green text_shadow"
            )
            empty_chrome = ChromePixels(*((0,) * len(ChromePixels._fields)))

            def chrome_pixels():
                assert present("panel-chrome-frame") == (0.5, 0, 0)
                pixels = ChromePixels(*json.loads(command("panel-chrome-pixels")))
                assert min(pixels) >= 0, pixels
                return pixels

            def panel_editor_command(key, shift=False, ctrl=False, expected=0):
                control(f"hud-panel-edit {key} {str(shift).lower()} {str(ctrl).lower()}", expected)

            control("hud-unread 0 false true")
            backdrop_only = chrome_pixels()
            assert backdrop_only.tint > 0 and backdrop_only == empty_chrome._replace(tint=backdrop_only.tint), backdrop_only
            control("hud-panel-count 1 0 0 true")
            scalar_list = chrome_pixels()
            assert scalar_list[:3] == (1, 1, 1) and scalar_list.body == 0 and scalar_list.footer > 0, scalar_list
            assert 11 <= scalar_list.tint <= 14, scalar_list
            control("hud-theme 9")
            assert chrome_pixels().tint == scalar_list.tint
            control("hud-theme 5")
            control("hud-panel-count -1 0 0 false")
            assert chrome_pixels() == backdrop_only

            for state, color in ((1, 2), (2, 4), (255, 1), (0, 1)):
                control(f"hud-panel-border {state}")
                pixels = chrome_pixels()
                assert pixels[:3] == (color,) * 3 and pixels.body == 0 and pixels.footer > 0, (state, pixels)
                assert (pixels.status_red > 0, pixels.status_green > 0) == (state == 2, state == 1), (state, pixels)
                assert pixels.text_shadow > 0, (state, pixels)
            control("hud-panel-record 58 0 2")
            populated = chrome_pixels()
            assert populated[:3] == (1, 1, 1) and populated.body > 0 and populated.footer > 0, populated

            control("hud-panel-insert false WideDraft123")
            draft = chrome_pixels()
            assert draft.body == populated.body and draft.footer != populated.footer, (populated, draft)
            assert draft.text_shadow > 0, draft
            assert draft.caret > 80, draft
            panel_editor_command(36)  # Home
            at_start = chrome_pixels()
            assert 20 <= at_start.caret < draft.caret, (at_start, draft)
            panel_editor_command(65, ctrl=True)  # Ctrl+A
            assert command("hud-panel-copy -1 true") == "0 13"
            assert command("hud-panel-copy 3 true") == "1 13"
            assert command("hud-panel-copy -1 true") == "0 13"
            assert command("hud-panel-copy 13 false") == "0 13 WideDraft123"
            assert command("hud-panel-copy 13 true") == "0 13 WideDraft123"
            assert command("hud-panel-copy -1 false") == "0 0"
            panel_editor_command(13)  # Enter with nothing to submit.
            assert command("hud-panel-take -1") == "0 0"

            control("hud-panel-insert false   local message  ")
            panel_editor_command(13)
            assert command("hud-panel-take -1") == "0 14"
            assert command("hud-panel-take 7") == "1 14"
            assert command("hud-panel-take -1") == "0 14"
            assert command("hud-panel-take 14") == "0 14 local message"
            assert command("hud-panel-take -1") == "0 0"

            control("hud-panel-insert false unsaved draft")
            panel_editor_command(27)  # Escape
            assert chrome_pixels() == empty_chrome
            control("hud-unread 0 false true")
            reopened = chrome_pixels()
            assert reopened[:3] == (1, 1, 1) and reopened.body == populated.body and reopened.footer > 0, reopened
            panel_editor_command(65, ctrl=True)
            assert command("hud-panel-copy -1 false") == "0 0"
            assert command("hud-panel-take -1") == "0 0"
            control("hud-panel-clear")
            cleared = chrome_pixels()
            assert cleared[:3] == (1, 1, 1) and cleared.body == 0 and cleared.footer > 0, cleared

            queued = [f"item-{index:02}" for index in range(63)]
            for text in queued:
                control(f"hud-panel-insert false {text}")
                panel_editor_command(13)
            panel_editor_command(13)  # A blank draft is still a no-op when the queue is full.
            control("hud-panel-insert false  retry ")
            panel_editor_command(13, expected=6)
            assert command("hud-panel-take -1") == "0 8"
            assert command("hud-panel-take 8") == f"0 8 {queued[0]}"
            panel_editor_command(13)  # The rejected draft remains available to retry.
            for text in queued[1:] + ["retry"]:
                size = len(text) + 1
                assert command("hud-panel-take -1") == f"0 {size}"
                assert command(f"hud-panel-take {size}") == f"0 {size} {text}"
            assert command("hud-panel-take -1") == "0 0"
            control("stop")
            assert chrome_pixels() == empty_chrome
            assert command("graphics-stop") == "ok"
            print(version, "panel border, composer drawing, selection, submission and reopen passed WGL checks")

        else:
            print(version, "WGL pixel check skipped because the fixture lacks an OpenGL 3.3 context")
            control("stop")
            assert swap() == 0.5
    finally:
        proc.stdin.close()
        proc.stdin = None
        try:
            stdout, stderr = proc.communicate(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            stdout, stderr = proc.communicate()
        if stdout or stderr:
            print(stdout, stderr)
        assert proc.returncode == 0
        assert "WARNING in native method" not in stdout + stderr
    print(version, "native load, forwarding, restoration, and restart passed")
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("jdk", type=Path)
    parser.add_argument("dll", type=Path)
    parser.add_argument("fixture", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--bootstrap", dest="mode", action="store_const", const="bootstrap")
    mode.add_argument("--module-controls", dest="mode", action="store_const", const="module_controls")
    mode.add_argument("--local-controls", dest="mode", action="store_const", const="local_controls")
    mode.add_argument("--panel-window", dest="mode", action="store_const", const="panel")
    mode.add_argument("--panel-inbox", dest="mode", action="store_const", const="panel_inbox")
    mode.add_argument("--panel-outbound", dest="mode", action="store_const", const="panel_outbound")
    mode.add_argument("--panel-history-scissor", dest="mode", action="store_const", const="panel_history_scissor")
    mode.add_argument("--module-notices", dest="mode", action="store_const", const="module_notices")
    mode.add_argument("--hud-list-live", dest="mode", action="store_const", const="hud_list_live")
    mode.add_argument("--hud-performance", dest="mode", action="store_const", const="hud_performance")
    mode.add_argument("--hud-clear-cache", dest="mode", action="store_const", const="hud_clear_cache")
    mode.add_argument("--tracked-association", dest="mode", action="store_const", const="tracked")
    mode.add_argument("--view-override", dest="mode", action="store_const", const="view")
    mode.add_argument("--secondary-association", dest="mode", action="store_const", const="secondary")
    mode.add_argument("--bed-labels", dest="mode", action="store_const", const="beds")
    mode.add_argument("--bed-labels-core", dest="mode", action="store_const", const="beds_core")
    mode.add_argument("--trajectory", dest="mode", action="store_const", const="trajectory")
    mode.add_argument("--dropped-items", dest="mode", action="store_const", const="drops")
    mode.add_argument("--block-highlights", dest="mode", action="store_const", const="blocks")
    mode.add_argument("--reach-range", dest="mode", action="store_const", const="reach")
    mode.add_argument("--interaction-delays", dest="mode", action="store_const", const="interaction_delays")
    mode.add_argument("--module38", dest="mode", action="store_const", const="module38")
    mode.add_argument("--module44", dest="mode", action="store_const", const="module44")
    mode.add_argument("--module7", dest="mode", action="store_const", const="module7")
    mode.add_argument("--module33", dest="mode", action="store_const", const="module33")
    mode.add_argument("--module34", dest="mode", action="store_const", const="module34")
    mode.add_argument("--module15", dest="mode", action="store_const", const="module15")
    mode.add_argument("--module36", dest="mode", action="store_const", const="module36")
    mode.add_argument("--module37", dest="mode", action="store_const", const="module37")
    mode.add_argument("--module13", dest="mode", action="store_const", const="module13")
    mode.add_argument("--module14", dest="mode", action="store_const", const="module14")
    mode.add_argument("--module3", dest="mode", action="store_const", const="module3")
    mode.add_argument("--module26", dest="mode", action="store_const", const="module26")
    mode.add_argument("--module1", dest="mode", action="store_const", const="module1")
    mode.add_argument("--module35", dest="mode", action="store_const", const="module35")
    mode.add_argument("--blocking-axe", dest="mode", action="store_const", const="blocking-axe")
    mode.add_argument("--blocking-axe-buckets", dest="mode", action="store_const", const="blocking-axe-buckets")
    mode.add_argument("--blocking-axe-selection", dest="mode", action="store_const", const="blocking-axe-selection")
    mode.add_argument("--blocking-axe-hold", dest="mode", action="store_const", const="blocking-axe-hold")
    mode.add_argument("--mushroom-stew", dest="mode", action="store_const", const="mushroom-stew")
    mode.add_argument("--offhand-totem", dest="mode", action="store_const", const="offhand-totem")
    mode.add_argument("--module39", dest="mode", action="store_const", const="module39")
    mode.add_argument("--player-skeleton", dest="mode", action="store_const", const="player_skeleton")
    mode.add_argument("--player-boxes", dest="mode", action="store_const", const="player_boxes")
    mode.add_argument("--player-model", dest="mode", action="store_const", const="player_model")
    mode.add_argument("--player-tags", dest="mode", action="store_const", const="player_tags")
    mode.add_argument("--player-screen-equipment", dest="mode", action="store_const", const="player_screen_equipment")
    mode.add_argument("--position-trail", dest="mode", action="store_const", const="position_trail")
    mode.add_argument("--native-delays", dest="mode", action="store_const", const="native_delays")
    mode.add_argument("--nio", dest="mode", action="store_const", const="nio")
    mode.add_argument("--nio-delay", dest="mode", action="store_const", const="nio_delay")
    mode.add_argument("--nio-scope", dest="mode", action="store_const", const="nio_scope")
    mode.add_argument("--nio-filter", dest="mode", action="store_const", const="nio_filter")
    mode.add_argument("--nio-pump", dest="mode", action="store_const", const="nio_pump")
    mode.add_argument("--self-status", dest="mode", action="store_const", const="self_status")
    mode.add_argument("--self-status-rows", dest="mode", action="store_const", const="self_status_rows")
    timing = parser.add_argument_group("1.8.9 offline HUD timing (--hud-performance)")
    timing.add_argument("--hud-core42", action="store_true", help="require a 4.2 core context for immediate text")
    timing.add_argument("--hud-size", choices=("1280x720", "1920x1080", "2560x1440", "3840x2160"), default="1280x720")
    timing.add_argument("--hud-solid-scene", action="store_true", help="sample a 1x1 solid source for comparison")
    timing.add_argument("--hud-partial-state", action="store_true", help="omit the host blend, depth and clear caches")
    timing.add_argument("--hud-texture-calls", type=int, default=1, help="fixture texture forwards per frame (1..2048)")
    timing.add_argument("--hud-hz", type=int, default=60, help="target frame rate, 0 for unpaced submissions")
    timing.add_argument("--hud-frames", type=int, default=300)
    timing.add_argument("--hud-warmup", type=int, default=60)
    timing.add_argument("--hud-sync", action="store_true", help="also measure glFinish after each frame")
    timing.add_argument("--hud-gpu", action="store_true", help="record GL timestamps around each fixture swap")
    timing.add_argument("--hud-check-jni", action="store_true", help="enable diagnostic JNI checks during timing")
    args = parser.parse_args()
    if args.hud_hz < 0 or not 1 <= args.hud_frames <= 1_000_000 or not 1 <= args.hud_warmup <= 1_000_000:
        parser.error("HUD timing requires nonnegative Hz and 1..1000000 frames per batch")
    if not 1 <= args.hud_texture_calls <= 2048:
        parser.error("HUD timing requires 1..2048 texture forwards per frame")
    if args.hud_gpu and max(args.hud_frames, args.hud_warmup) > 4096:
        parser.error("GPU timestamp batches support up to 4096 frames")
    jdk, dll, fixture = (path.resolve() for path in (args.jdk, args.dll, args.fixture))
    source = Path(__file__).resolve().parent
    classes = fixture / "classes"
    classes.mkdir(exist_ok=True)
    subprocess.run([jdk / "bin/javac.exe", "-d", classes, *source.rglob("*.java")], check=True)
    versions = ("1.8.9",) if args.mode == "hud_performance" else ("1.8.9", "1.21.4")
    ran = []
    for version in versions:
        for _ in range(3 if args.mode == "module15" else 1):
            completed = run(jdk, dll, fixture, classes, version, args.mode, args)
            if completed:
                break
        ran.append(completed)
    if args.mode == "bootstrap":
        ran += [run(jdk, dll, fixture, classes, version, "bootstrap-delayed") for version in versions]
    if args.mode and not all(ran):
        return 77
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
