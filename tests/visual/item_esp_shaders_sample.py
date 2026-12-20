"""Compare world rendering programs and replay the world glyph submissions in both images."""

import argparse
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI,
    UC_X86_REG_RSP, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R13, UC_X86_REG_R14, UC_X86_REG_XMM1, UC_X86_REG_XMM2,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import Image, Sample, bits, f32


PROGRAMS = {
    0x314009: (b"linearFiltering", b"fragThickness"),
    0x31DF36: (b"linearFiltering", b"fragThickness", b"shadowOffset"),
    0x327D4F: (b"modelView", b"distanceScale"),
    0x32B258: (b"modelView", b"viewportSize", b"distanceScale"),
    0x32CABF: (b"projection*modelView", b"fragTexCoord=texCoord"),
    0x32E398: (b"modelView", b"width", b"radius"),
    0x33A8E1: (b"vUV", b"dimensions", b"outlineWidth"),
    0x33E22E: (b"modelView", b"frustum1", b"frustum6", b"cameraPos", b"caves"),
    0x344786: (b"iteration", b"horizontal", b"texOffset"),
    0x34A787: (b"scene,post", b"colorBlend"),
    0x34D37C: (b"outlineWidth", b"outlineOnly"),
    0x350D82: (b"outlineWidth", b"outlineOnly", b".227027", b"dot(d.xyz,d.xyz)"),
    0x37AB57: (b"baseInstance", b"texCoord"),
    0x37FF40: (b"baseInstance", b"waveBaseColor"),
    0x38575A: (b"shadowOffset", b"texCoord"),
    0x38B7A9: (b"shadowOffset", b"waveBaseColor"),
    0x3977B1: (b"eyeHeight", b"partialTick", b"cameraYaw"),
    0x39B369: (b"glintTexture", b"waveOffset"),
    0x39E9A3: (b"instanceMatrix", b"glintTexture"),
}
UNIFORMS = {
    0x327D4F: {0: b"projection", 1: b"modelView", 2: b"color", 3: b"distantColor", 64: b"distanceScale"},
    0x344786: {11: b"horizontal", 5: b"scene", 4: b"iteration", 25: b"scale"},
    0x34A787: {2: b"colorBlend", 5: b"scene", 6: b"post"},
    0x34D37C: {0: b"projection", 1: b"modelView", 18: b"resolution", 5: b"scene", 25: b"outlineWidth",
               26: b"outlineOnly", 21: b"alphaScale", 4: b"alpha"},
    0x350D82: {0: b"projection", 1: b"modelView", 18: b"resolution", 5: b"scene", 25: b"outlineWidth",
               26: b"outlineOnly"},
}
PROGRAM_CONSTRUCTORS = (
    0x3A25C0, 0x3A27B0, 0x3A2A40, 0x3A2C90, 0x3A2E30, 0x3A3070, 0x3A3380,
    0x3A3660, 0x3A3860, 0x3A3BF0, 0x3A3E80, 0x3A3FF0, 0x3A42C0,
)


def capture(image):
    sample = Sample(image)
    programs = {}
    init = sample.memory + 0x8000
    resource = sample.memory + 0x9000
    context_stub = sample.memory + 0x48
    sample.put("Q", sample.base + 0x4E77C8, resource)
    sample.put("Q", sample.base + 0x48D700, context_stub)
    sample.stub(context_stub, lambda: sample.result(UC_X86_REG_RAX, 1))
    sample.stub(sample.base + 0x42C758, lambda: None)
    sample.stub(sample.base + 0x4228C0, lambda: sample.result(UC_X86_REG_RAX, 0))

    def string(address, limit):
        source = bytes(sample.cpu.mem_read(address, limit))
        return source[:source.index(b"\0")]

    def program():
        result, first, second, first_id, stack = sample.registers(
            UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP)
        site = sample.get("Q", stack)[0] - sample.base - 5
        if site in PROGRAMS:
            stages = (string(first, 0x3000), string(second, 0x3000))
            assert all(any(name in stage for stage in stages) for name in PROGRAMS[site]), hex(site)
            programs[site] = stages
            if site in UNIFORMS:
                entries = [(first_id, sample.get("Q", stack + 0x28)[0])]
                entries += [sample.get("2Q", stack + offset)
                            for offset in range(0x30, 0x30 + 0x10 * (len(UNIFORMS[site]) - 1), 0x10)]
                names = {sample.get("i", ident)[0]: string(sample.get("Q", name)[0], 32)
                         for ident, name in entries}
                assert names == UNIFORMS[site], (hex(site), names)
        sample.put("2Q", result, 0, 0)

    for address in PROGRAM_CONSTRUCTORS:
        sample.stub(sample.base + address, program)

    def stop(cpu, *_):
        sample.result(UC_X86_REG_RIP, sample.stop)
        cpu.emu_stop()

    end = sample.base + max(PROGRAMS) + 5
    sample.cpu.hook_add(UC_HOOK_CODE, stop, begin=end, end=end)
    sample.call(0x30FC90, init, budget=2_000_000)
    assert programs.keys() == PROGRAMS.keys()
    return programs


def check_world_glyph_stages(programs):
    for style, site in enumerate((0x37AB57, 0x37FF40, 0x38575A, 0x38B7A9)):
        vertex, fragment = programs[site]
        assert vertex == programs[0x37AB57][0], hex(site)
        assert (b"waveBaseColor" in fragment) == bool(style & 1), hex(site)
        assert (b"texCoord+shadowOffset" in fragment) == bool(style & 2), hex(site)
    for site in (0x314009, 0x31DF36):
        _, fragment = programs[site]
        assert b"discard" not in fragment and b"fwidth(texCoord)" in fragment
    batch_vertex, _ = programs[0x37AB57]
    equipment_vertex, _ = programs[0x39E9A3]
    assert b"r.z+=.005" in batch_vertex
    assert b"gl_Position=projection*modelView*instanceMatrix*vec4(vertex,0,1);" in equipment_vertex


def check_world_strip_stages(programs):
    for site in (0x32CABF, 0x34D37C, 0x350D82):
        vertex, _ = programs[site]
        assert b"gl_Position=projection*modelView*vec4(vertex,0,1)" in vertex
        assert b"fragTexCoord=texCoord" in vertex and b"fragTexCoord.y=" not in vertex
    for site in (0x344786, 0x34A787):
        vertex, _ = programs[site]
        assert b"gl_Position=vec4(vertex,0,1)" in vertex
        assert b"fragTexCoord.y=1.-fragTexCoord.y" in vertex


def check_hud_arrow_stages(programs):
    vertex, fragment = programs[0x33A8E1]
    assert b"gl_Position=projection*modelView*vec4(vertex,0,1);" in vertex
    assert b"vUV=uv;" in vertex
    assert b"(vUV*2.-1.)*dimensions" in fragment
    assert b"mix(f,outlineColor,1.-smoothstep(v,min(v+2.,0.),r))" in fragment


def check_block_projection(vertex):
    assert b"projection*modelView*f(instancePosition)*v(instanceScale)*vec4(vertexPosition,1)" in vertex
    # An identity model view is translated by the negative camera position before upload.
    for origin in (0.0, 16_777_218.0, -16_777_218.0):
        for projection_scale, extent in ((0.5, 1.0), (1.0, 0.5)):
            clip_center = f32(f32(projection_scale * -origin) + f32(projection_scale * origin))
            local_scale = f32(projection_scale * extent)
            endpoints = tuple(f32(f32(local_scale * vertex) + clip_center) for vertex in (-0.5, 0.5))
            assert endpoints == (-0.25, 0.25), (origin, projection_scale, extent, endpoints)
            if origin:
                rounded_world = tuple(f32(origin + vertex * extent) for vertex in (-0.5, 0.5))
                assert rounded_world == (origin, origin), (origin, extent, rounded_world)


def check_world_glyph_submission(image, *, prior_players=False, prior_boxes=False, prior_tags=False):
    sample = Sample(image)
    base = sample.base
    render, programs, matrix_map, matrix, yaw, pitch, frustum = (
        sample.memory + offset for offset in (0x8200, 0x9000, 0x9800, 0x9900, 0x9980, 0x9990, 0xAA00)
    )
    protocol, = sample.get("i", sample.get("Q", base + 0x465210)[0])
    state = render + 0x130
    sample.put("B", render + 0x12C, 1)
    sample.put("I", state + 0x68, 0x207)  # GL_ALWAYS as the inherited depth comparison.
    sample.put("Q", base + 0x4A5070, programs)
    for index, slot in enumerate((0x1C8, 0x1D8, 0x1E8, 0x1F8, 0x218, 0x1A8), 1):
        sample.put("Q", programs + slot, index)
    sample.put("Q", matrix_map, matrix)
    sample.put("16d", matrix, *(float(index % 5 == 0) for index in range(16)))
    for queue in (render, render + 0x30):
        sample.put("Q", queue + 8, matrix_map)
        sample.put("2Q", queue + 0x20, 0, 1)
    sample.put("2d", yaw, 30, 30)
    sample.put("2d", pitch, -10, -10)
    sample.put("f", sample.stack + 0x28, 1.6)
    sample.put("f", sample.stack + 0x30, -1.0)
    sample.put("f", sample.stack + 0x38, 0.5)

    events = []
    glint_events = []
    eye_events = []
    filetime_offset = 0
    cull_face = 0x404  # GL_FRONT from the host.
    expected_face = 0x405 if prior_boxes else cull_face
    expected_depth_write = int(prior_players or prior_tags)

    def record(name, *registers):
        return lambda: events.append((name, *sample.registers(*registers)))

    def draw(with_base_instance):
        mode, count, indices, stack = sample.registers(UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP)
        assert (mode, count, indices) == (4, 6, 0x1403)  # GL_TRIANGLES, GL_UNSIGNED_SHORT.
        assert cull_face == expected_face
        assert sample.get("B", state + 0x70) == (expected_depth_write,)
        instances, first = sample.get("I4xI", stack + 0x30)
        events.append(("draw", instances, first if with_base_instance else 0))
        if not with_base_instance:
            glint_events.append(("draw",))

    def set_cull_face():
        nonlocal cull_face
        cull_face, = sample.registers(UC_X86_REG_RCX)

    def read_filetime():
        output, = sample.registers(UC_X86_REG_RCX)
        sample.put("Q", output, 116_444_736_000_000_000 + filetime_offset)
        glint_events.append(("clock",))

    def scalar_uniform():
        address, value = sample.registers(UC_X86_REG_RDX, UC_X86_REG_XMM2)
        slot, = sample.get("I", address)
        if slot in (57, 58):
            glint_events.append((slot, value & 0xffffffff))
        if slot in (35, 38, 39):
            eye_events.append((slot, value & 0xffffffff))

    rcx, rdx, r8 = UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8
    # Keep the native state cache and stop the actual GL calls at their captured function slots.
    gl_calls = (
        (0x48D620, record("enable", rcx)), (0x48D600, record("disable", rcx)),
        (0x48D5A0, record("blend", rcx, rdx)), (0x48D590, record("alpha", rcx, UC_X86_REG_XMM1)),
        (0x48D5D8, set_cull_face), (0x48D5F8, lambda: None),
        (0x49EA98, record("bind_storage", rcx, rdx, r8)), (0x49EA88, record("dispatch", rcx, rdx, r8)),
        (0x49EA90, record("barrier", rcx)),
    )
    for index, (slot, callback) in enumerate(gl_calls):
        address = sample.memory + 0xA000 + 0x10 * index
        sample.put("Q", base + slot, address)
        sample.stub(address, callback)
    for rva in (0x30D940, 0x30D9A0, 0x30DA30, 0x30DA70, 0x30DD30,
                0xD7D00, 0xD7EB0, 0xD7ED0, 0xDB660):
        sample.stub(base + rva, lambda: None)
    sample.stub(base + 0xD3440, lambda: sample.result(UC_X86_REG_RAX, frustum))
    clock_stub = sample.memory + 0xA0C0
    sample.put("Q", base + 0x4A5DA0, clock_stub)
    sample.stub(clock_stub, read_filetime)
    sample.stub(base + 0x30D970, scalar_uniform)
    sample.stub(base + 0x30DB30, record("program", rcx))
    sample.stub(base + 0xD7E30, lambda: draw(False))
    sample.stub(base + 0xD7E60, lambda: draw(True))

    def phase14(start, end, register, value):
        sample.result(UC_X86_REG_RSP, sample.stack - 8)
        sample.result(register, value)
        sample.cpu.emu_start(base + start, base + end, count=1000)
        assert sample.cpu.reg_read(UC_X86_REG_RIP) == base + end

    if prior_players:
        phase14(0xAC75F, 0xAC769, UC_X86_REG_R13, state)
    if prior_boxes:
        sample.stub(base + 0xAEF70, lambda: None)
        phase14(0xADAF4, 0xADB22, UC_X86_REG_RSI, render)
    if prior_tags:
        phase14(0xA2077, 0xA2081, UC_X86_REG_R14, state)

    for font, kind, counts in ((sample.type1, 2, (2, 0, 0, 0)), (sample.type0, 0, (1, 2, 62, 4))):
        sample.put("B", font + 0x12994, kind)
        sample.put("2I", font + 0x12890, 45, 46)
        sample.put("2I", font + 0x128AC, 20 + kind, 12 + kind)
        sample.put("I", font + 0x128B8, 1)
        sample.put("I", font + 0x128E8, 1)
        sample.put("I", font + 0x12938, 30 + kind)
        sample.put("Q", font + 0x12940, sum(counts))
        sample.put("4Q", font + 0x12950, *counts)
        sample.call(0x18EC0, font, render, yaw, pitch)
        sample.call(0x18C50, font, render)

    state_operations = ("enable", "disable", "alpha", "blend")
    state_events = [event for event in events if event[0] in state_operations]
    expected_state = [("enable", 0xB71), ("enable", 0xB44), ("enable", 0xBE2), ("blend", 1, 0x303)]
    if protocol <= 36:
        expected_state += [("enable", 0xDE1), ("enable", 0xBC0), ("alpha", 0x204, bits(0.1)), ("enable", 0xDE1)]
    assert state_events == expected_state, state_events
    assert sample.get("I", state + 0x68) == (0x207,)
    assert sample.get("B", state + 0x70) == (expected_depth_write,)

    operations = [event for event in events if event[0] not in state_operations]
    assert operations == [
        ("bind_storage", 0x90D2, 0, 22), ("bind_storage", 0x90D2, 3, 32), ("bind_storage", 0x90D2, 2, 14),
        ("program", 6), ("dispatch", 1, 1, 1), ("barrier", 0x2000),
        ("bind_storage", 0x90D2, 2, 14), ("program", 5), ("draw", 2, 0),
        ("bind_storage", 0x90D2, 0, 20), ("bind_storage", 0x90D2, 3, 30), ("bind_storage", 0x90D2, 2, 12),
        ("program", 6), ("dispatch", 2, 1, 1), ("barrier", 0x2000),
        ("bind_storage", 0x90D2, 2, 12),
        ("program", 1), ("draw", 1, 0), ("program", 2), ("draw", 2, 1),
        ("program", 3), ("draw", 62, 3), ("program", 4), ("draw", 4, 65),
    ], operations

    assert eye_events == [(35, bits(0.5)), (38, bits(1.6)), (39, bits(1.6))] * 2, eye_events
    for font in (sample.type1, sample.type0):
        for previous in (0.75, 0.0, -0.75):
            eye_events.clear()
            sample.put("f", sample.stack + 0x30, previous)
            sample.call(0x18EC0, font, render, yaw, pitch)
            assert eye_events == [(35, bits(0.5)), (38, bits(1.6)), (39, bits(previous))], eye_events

    assert glint_events == [("clock",), (57, bits(0.0)), (58, bits(0.0)), ("draw",)], glint_events
    for filetime_offset in (9_999, 10_000, 29_999_999, 30_000_000, 48_729_999, 48_730_000,
                            -9_999, -10_000, -48_729_999):
        glint_events.clear()
        sample.call(0x18C50, sample.type1, render)
        sign = -1 if filetime_offset < 0 else 1
        millis = abs(filetime_offset) // 10_000
        assert glint_events == [
            ("clock",), (57, bits(sign * (millis % 3000) / 3000)),
            (58, bits(sign * (millis % 4873) / 4873)), ("draw",),
        ], (filetime_offset, glint_events)
    phase14(0x7e87, 0x7e91, UC_X86_REG_RDI, state)
    assert sample.get("B", state + 0x70) == (1,)


def run_world_glyph_wgl(executable, sources, label):
    with TemporaryDirectory(prefix="opendrip-world-glyph-") as directory:
        for name, source in sources.items():
            Path(directory, name).write_bytes(source)
        result = subprocess.run([executable.resolve(), *sources], cwd=directory, text=True, capture_output=True)
    if result.returncode == 77:
        print(f"{label} skipped because the WGL context cannot run the shaders")
        return 77
    if result.returncode:
        raise RuntimeError(result.stderr or f"{label} exited {result.returncode}")
    print(result.stdout.rstrip())
    return 0


def run_block_bloom_wgl(executable, image, programs):
    """Keep the captured programs and cube data in the test process's temporary directory."""
    selection, = image.unpack("i", 0x49E208)
    assert selection in (15, 54)
    with TemporaryDirectory(prefix="opendrip-block-bloom-") as directory:
        for name, site in (("block", 0x33E22E), ("outline", 0x34D37C), ("blur", 0x344786), ("post", 0x34A787)):
            vertex, fragment = programs[site]
            Path(directory, name + ".vert").write_bytes(vertex)
            Path(directory, name + ".frag").write_bytes(fragment)
        # The constructor appends the last four indices from an immediate.
        Path(directory, "cube.bin").write_bytes(
            image.read(0x468F50, 24 * 16) + image.read(0x4690D0, 32 * 2) + image.read(0x6A563, 4 * 2))
        status = 0
        for profile in ("compat", "core"):
            result = subprocess.run([executable.resolve(), "--block-bloom", str(selection), profile],
                                    cwd=directory, text=True, capture_output=True)
            if result.returncode == 77:
                print(f"Block bloom {selection} {profile} skipped because WGL is unavailable")
                status = 77
            else:
                if result.returncode:
                    raise RuntimeError(result.stderr or f"Block bloom exited {result.returncode}")
                print(result.stdout.rstrip())
        return status


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--wgl", type=Path, help="Run the direct world glyph compute and vertex differential")
    parser.add_argument("--fragment-wgl", type=Path, help="Compare world text and equipment fragment pixels")
    parser.add_argument("--block-bloom-wgl", type=Path, help="Compare the Block ESP pipeline with captured shaders")
    args = parser.parse_args()
    images = [Image(path) for path in args.images]
    first, second = map(capture, images)
    assert first == second
    check_world_glyph_stages(first)
    check_world_strip_stages(first)
    check_hud_arrow_stages(first)
    check_block_projection(first[0x33E22E][0])
    for image in images:
        check_world_glyph_submission(image)
        for prior_boxes, prior_tags in ((False, False), (True, False), (False, True), (True, True)):
            check_world_glyph_submission(image, prior_players=True, prior_boxes=prior_boxes, prior_tags=prior_tags)
    print(f"Both images supplied {len(first)} matching programs and verified block projection, world strips, "
          "world glyph state, eye history and glint clock")
    statuses = [0]
    if args.block_bloom_wgl:
        for image, programs in zip(images, (first, second)):
            statuses.append(run_block_bloom_wgl(args.block_bloom_wgl, image, programs))
    if args.wgl:
        statuses.append(run_world_glyph_wgl(args.wgl, {
            "captured.comp": first[0x3977B1][0],
            "captured-text.vert": first[0x37AB57][0],
            "captured-icon.vert": first[0x39B369][0],
        }, "World glyph GPU trace"))
    if args.fragment_wgl:
        statuses.append(run_world_glyph_wgl(args.fragment_wgl, {
            "captured-plain.frag": first[0x37AB57][1],
            "captured-shadow.frag": first[0x38575A][1],
            "captured-equipment.frag": first[0x39B369][1],
            "captured-immediate-plain.frag": first[0x314009][1],
            "captured-immediate-shadow.frag": first[0x31DF36][1],
        }, "World glyph fragment pixel differential"))
    return max(statuses)


if __name__ == "__main__":
    sys.exit(main())
