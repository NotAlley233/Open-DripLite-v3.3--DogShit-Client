"""Replay the type 0 screen glyph programs and compare GPU output on a hidden WGL surface."""

import argparse
import sys
from pathlib import Path

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_R8,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import Image, Sample
from tests.visual.item_esp_shaders_sample import PROGRAM_CONSTRUCTORS, run_world_glyph_wgl


COMPUTE_SITE = 0x38F8F2
FRAGMENTS = {
    0x37AB57: "captured-plain.frag",
    0x37FF40: "captured-wave.frag",
    0x38575A: "captured-shadow.frag",
    0x38B7A9: "captured-shadow-wave.frag",
}
IMMEDIATE_FRAGMENTS = {
    0x314009: "captured-immediate-plain.frag",
    0x31DF36: "captured-immediate-shadow.frag",
}


def capture(image):
    sample = Sample(image)
    base = sample.base
    font = sample.type0
    context_stub = sample.memory + 0x48
    sample.put("Q", base + 0x4E77C8, sample.memory + 0x9000)
    sample.put("Q", base + 0x48D700, context_stub)
    sample.stub(context_stub, lambda: sample.result(UC_X86_REG_RAX, 1))
    sample.stub(base + 0x42C758, lambda: None)
    sample.stub(base + 0x4228C0, lambda: sample.result(UC_X86_REG_RAX, 0))
    compute = None
    programs = {}

    def source_at(address):
        data = bytes(sample.cpu.mem_read(address, 0x2000))
        return data[:data.index(b"\0")]

    def program():
        nonlocal compute
        result, first, second, stack = sample.registers(
            UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_RSP,
        )
        site = sample.get("Q", stack)[0] - base - 5
        if site == COMPUTE_SITE:
            compute = source_at(first)
        elif site in FRAGMENTS or site in IMMEDIATE_FRAGMENTS:
            programs[site] = source_at(first), source_at(second)
        sample.put("2Q", result, 0, 0)

    for address in PROGRAM_CONSTRUCTORS:
        sample.stub(base + address, program)

    def stop(cpu, *_):
        sample.result(UC_X86_REG_RIP, sample.stop)
        cpu.emu_stop()

    end = base + COMPUTE_SITE + 5
    sample.cpu.hook_add(UC_HOOK_CODE, stop, begin=end, end=end)
    sample.call(0x30FC90, sample.memory + 0x8000, budget=2_000_000)
    assert compute is not None and b"fontImageSize" in compute
    assert programs.keys() == FRAGMENTS.keys() | IMMEDIATE_FRAGMENTS.keys()
    vertex = programs[0x37AB57][0]
    assert b"linearFiltering" in vertex
    fragments = {}
    for style, (site, filename) in enumerate(FRAGMENTS.items()):
        stage, fragment = programs[site]
        assert stage == vertex, hex(site)
        assert (b"waveBaseColor" in fragment) == bool(style & 1), hex(site)
        assert (b"texCoord+shadowOffset" in fragment) == bool(style & 2), hex(site)
        fragments[filename] = fragment
    immediate_vertex = programs[0x314009][0]
    assert b"textureSize(text,0)" in immediate_vertex and b"textureSize(text,0)" in vertex
    fragments["captured-immediate.vert"] = immediate_vertex
    for site, filename in IMMEDIATE_FRAGMENTS.items():
        stage, fragment = programs[site]
        assert stage == immediate_vertex, hex(site)
        fragments[filename] = fragment
    metrics = b"".join(bytes(sample.cpu.mem_read(font + field, 4)) for field in (0x12884, 0x12998, 0x12880))
    metrics += bytes(sample.cpu.mem_read(font + 0x10100, 256 * 32))
    return {"captured.comp": compute, "captured.vert": vertex, "font.bin": metrics, **fragments}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    first, second = (capture(Image(path)) for path in args.images)
    assert first == second, "The screen glyph shaders or type 0 metrics differ between the images"
    print("Both images supplied matching screen glyph shaders and type 0 metrics", flush=True)
    return run_world_glyph_wgl(args.executable, first, "HUD glyph GPU differential")


if __name__ == "__main__":
    sys.exit(main())
