"""Replay player-skeleton coordinates and compare the skeleton and model GPU paths."""

import argparse
import sys
import math
from pathlib import Path
import re
from struct import pack, unpack
import subprocess
from tempfile import TemporaryDirectory

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM1, UC_X86_REG_XMM2,
    UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import Image
import tests.visual.item_esp_shaders_sample as shaders
from tests.visual.player_esp_skeleton_sample import IDENTITY, SkeletonSample


PROJECTION = (1.25, 0, 0, 0, 0, 1.5, 0, 0, 0, 0, -1.015625, -1, 0, 0, -0.125, 0)
LEGACY_VIEW = (*IDENTITY[:12], 0.125, -0.25, 0.5, 1)
PARTIAL_TICK = 0.25
PREVIOUS_EYE_HEIGHT = 1.25
EYE_HEIGHT = 1.625
PITCH = 10.0
YAW = 15.0


def close_vector(actual, expected):
    assert all(math.isclose(a, b, rel_tol=2e-7, abs_tol=2e-7)
               for a, b in zip(actual, expected, strict=True)), (actual, expected)


def transform(matrix, v):
    return tuple(sum(matrix[col * 4 + row] * v[col] for col in range(4)) for row in range(4))


class CameraSample(SkeletonSample):
    camera = SkeletonSample.base + 0x20000
    camera_ref = camera + 0x300
    options = camera_ref + 0x100
    options_ref = options + 0x300
    version = options_ref + 0x100
    eyes = version + 0x100
    phase_table = eyes + 0x200
    callback_table = phase_table + 0x300
    matrix_tables = callback_table + 0x100
    matrix_blocks = matrix_tables + 0x200
    fb_table = matrix_blocks + 0x1000
    override_module = fb_table + 0x1000
    client_matrix_callback = SkeletonSample.exit + 0x210
    ignore = SkeletonSample.exit + 0x220

    def __init__(self, image):
        super().__init__(image)
        self.next_alloc = self.heap
        for slot, value in ((0x465210, self.version), (0x49EA48, self.phase_table),
                            (0x4A4ED0, self.eyes), (0x465480, 0x9970),
                            (0x48D628, self.ignore), (0x4A4E78, self.override_module)):
            self.put("Q", slot, value)
        self.put("Q", self.module, self.callback_table)
        self.put("Q", self.callback_table + 0x40, 0xAC070)
        self.put("3Q", self.phase_table + 0x150, self.phase_table + 0x200,
                 self.phase_table + 0x208, self.phase_table + 0x208)
        self.put("Q", self.phase_table + 0x200, self.module)
        self.put("B", self.phase_table + 0x1D6, 1)
        self.put("4Q", self.context + 0x10, self.options_ref, self.camera_ref,
                 self.camera_ref, self.options_ref)
        self.put("Q", self.camera_ref, self.camera)
        self.put("Q", self.options_ref, self.options)
        self.put("3Q", self.window + 0x50, self.options_ref, 0, self.options_ref)
        self.put("Q", self.window + 0x70, self.options_ref)
        self.put("2i", self.window + 0xD4, 600, 800)
        self.put("2d", self.window + 0xE0, 800, 600)
        self.put("Q", self.window + 0x320, self.client_matrix_callback)
        self.put("2f", self.eyes + 0xA8, EYE_HEIGHT, PREVIOUS_EYE_HEIGHT)
        self.put("B", self.config + 0x264, 1)
        self.put("B", self.config + 0x295, 1)
        self.put("i", self.config + 0x6C4, 1)
        self.stub(self.ignore, lambda *_: None)
        self.stub(self.client_matrix_callback, self.legacy_projection)
        self.stub(0xB0D0, self.modern_projection)
        self.stub(0xA010, lambda *_: self.float_result(YAW))
        self.stub(0xC130, self.allocate_matrix_stack)
        self.stub(0xDF1D0, self.initialize_gl_state)
        self.stub(0xB7C0, self.allocate_target_stack)
        self.stub(0x3E4D0, lambda *_: self.set(UC_X86_REG_RAX, self.override_module))
        self.stub(0x3E5F0, lambda *_: self.set(UC_X86_REG_RAX, self.override_module))
        self.stub(0xE15A0, lambda *_: None)
        self.stub(0xE15C0, lambda *_: None)
        for address, callback in ((0x7A61, self.read_camera), (0xD34A0, self.read_box)):
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def legacy_projection(self, *_):
        self.put("16f", self.reg(UC_X86_REG_RDX), *LEGACY_VIEW)
        self.put("16f", self.reg(UC_X86_REG_R8), *PROJECTION)
        self.set(UC_X86_REG_RAX, 1)

    def modern_projection(self, *_):
        self.put("16f", self.reg(UC_X86_REG_RDX), *PROJECTION)

    def allocate_matrix_stack(self, *_):
        stack = self.reg(UC_X86_REG_RCX)
        index = ((stack - self.wrapper_render) // 0x30)
        table = self.matrix_tables + index * 8
        self.put("Q", table, self.matrix_blocks + index * 0x800)
        self.put("3Q", stack + 8, table, table + 8, table + 8)

    def allocate_target_stack(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.wrapper_render + 0x98
        self.put("3Q", self.wrapper_render + 0xA0, self.fb_table, self.fb_table + 8, self.fb_table + 8)
        self.put("Q", self.fb_table, self.fb_table + 8)

    def initialize_gl_state(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.wrapper_render + 0x130
        self.put("I", self.wrapper_render + 0x90, 4)

    def read_camera(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        assert self.reg(UC_X86_REG_RSI) == self.context
        self.observed_origin = self.get("3d", stack + 0x160)
        self.observed_model_view = self.get("16d", self.matrix_blocks)
        self.observed_projection = self.get("16d", self.matrix_blocks + 0x800)

    def read_box(self, *_):
        def double(register):
            return unpack("<d", pack("<Q", self.reg(register) & 0xFFFFFFFFFFFFFFFF))[0]

        self.culling_boxes.append((double(UC_X86_REG_XMM1), double(UC_X86_REG_XMM2),
                                   double(UC_X86_REG_XMM3), *self.get("3d", self.reg(UC_X86_REG_RSP) + 0x28)))

    def render_frame(self, version, compute, current_view, previous_view, current_player, previous_player):
        self.put("i", self.version, version)
        self.put("i", 0x49E224, int(compute))
        self.put("6d", self.camera + 0x140, *current_view, *previous_view)
        self.put("4f", self.camera + 0x11C, YAW, YAW, PITCH, PITCH)
        self.put("f", self.camera + 0x130, PITCH)
        self.put("f", self.camera + 0x108, 1.5)
        self.put("f", self.context + 0x58, PARTIAL_TICK)
        staged = self.stage_coordinates(current_view, previous_view, current_player, previous_player, 25)
        self.put("8d", self.record + 0x70, *staged)
        self.put("5f", self.record + 0xB0, 180, 180, 0, 0, 0)
        self.effects = []
        self.draws = []
        self.culling_boxes = []
        self.wrapper_render = self.stack - 0x5E8 - 8 * 8 + 0x240
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.context)
        self.set(UC_X86_REG_RDX, 0)
        self.cpu.emu_start(0x6250, 0x7AC0, count=100000)
        assert self.reg(UC_X86_REG_RIP) == 0x7AC0
        assert self.get("B", self.wrapper_render + 0x12C) == (compute,)
        return staged


def check_frame(sample, version, shift, compute):
    legacy = version == 15
    previous_view = (shift + 0.25, shift - 0.5, shift)
    current_view = (shift + 1.25, shift + 0.5, shift + 0.5)
    z = -6 if legacy else 6
    previous_player = (shift + 0.75, shift, shift + z)
    current_player = (shift + 2, shift + 0.75, shift + z + 1)
    staged = sample.render_frame(version, compute, current_view, previous_view, current_player, previous_player)
    eye = PREVIOUS_EYE_HEIGHT + (EYE_HEIGHT - PREVIOUS_EYE_HEIGHT) * PARTIAL_TICK
    origin = (shift + 0.5, shift - 0.25 + (0 if legacy else eye), shift + 0.125)
    close_vector(sample.observed_origin, origin)
    close_vector(sample.observed_projection, PROJECTION)
    if legacy:
        view = LEGACY_VIEW
    else:
        cx, sx = math.cos(math.radians(PITCH)), math.sin(math.radians(PITCH))
        cy, sy = math.cos(math.radians(YAW + 180)), math.sin(math.radians(YAW + 180))
        view = (cy, sx * sy, -cx * sy, 0, 0, cx, sx, 0, sy, -sx * cy, cx * cy, 0, 0, 0, 0, 1)
    close_vector(sample.observed_model_view, view)

    if compute:
        assert sample.effects == ["compute"] and not sample.draws and not sample.culling_boxes
        return

    center = tuple((now - old) * PARTIAL_TICK + old - camera
                   for now, old, camera in zip(staged[:3], staged[3:6], origin, strict=True))
    assert len(sample.culling_boxes) == 1
    close_vector(sample.culling_boxes[0], (center[0] - 0.3, center[1], center[2] - 0.3,
                                          center[0] + 0.3, center[1] + 1.8, center[2] + 0.3))
    if shift:
        assert not sample.draws
        return

    assert len(sample.draws) == 7
    thickness = unpack("<f", pack("<f", 0.01))[0]
    torso = (center[0] - thickness, center[1] + 0.8, center[2] - thickness, 1)
    close_vector(sample.draws[0][0][12:], transform(view, torso))


def check_shaders(images):
    shaders.PROGRAMS = {
        0x327D4F: (b"gl_Position=projection*v", b"v=modelView*vec4(vertex,1)"),
        0x350D82: (b"outlineOnly", b".227027"),
        0x3549E0: (b"projectionMatrix*viewMatrix*l", b"gl_InstanceID*7+part", b"gl_InstanceID*6+part",
                   b".0051", b"1e-4*gl_InstanceID"),
        0x36CC29: (b"local_size_x=64", b"prevPosition.xyz+(i.position.xyz-i.prevPosition.xyz)*partialTick",
                   b"d.y-=prevEyeHeight+(eyeHeight-prevEyeHeight)*partialTick", b"dot(vec4(v,1),f)<=-2.",
                   b"dot(d,d)/16.", b"u[b*7+s]=r", b"i[b*6+s]=d", b"v.attackAnim-v.prevAttackAnim"),
    }
    shaders.UNIFORMS = {}
    first, second = (shaders.capture(Image(path)) for path in images)
    assert first == second
    print("Both images supply identical CPU, postprocess, instanced and compute shader sources", flush=True)
    return first


def restored_shader_sources():
    root = Path(__file__).resolve().parents[2]
    restored = {}
    sources = (
        "src/render/visual/player_esp_skeleton_gpu.cpp",
        "src/render/visual/player_esp_compute.hpp",
    )
    for source in sources:
        restored.update(re.findall(r'constexpr char (\w+)\[\] = R"glsl\((.*?)\)glsl";',
                                   (root / source).read_text(encoding="utf-8"), re.S))
    return restored


def check_gpu_trace(executable, original):
    restored = restored_shader_sources()
    with TemporaryDirectory(prefix="opendrip-skeleton-") as directory:
        files = {
            "original.comp": original[0x36CC29][0],
            "restored.comp": restored["player_compute"].encode(),
            "restored.vert": restored["skeleton_vertex"].encode(),
            "restored.frag": restored["skeleton_fragment"].encode(),
            "original.vert": original[0x3549E0][0],
            "original.frag": original[0x3549E0][1],
        }
        for name, shader in files.items():
            (Path(directory) / name).write_bytes(shader)
        # Use relative source paths so the native harness needs only ASCII command-line names.
        for draw in ((), ("original.vert", "original.frag", "model")):
            result = subprocess.run([str(executable.resolve()), "original.comp", "restored.comp", "restored.vert",
                                     "restored.frag", *draw], cwd=directory)
            if result.returncode == 77:
                print("GPU traces skipped because no OpenGL 4.3 WGL context was available")
                return 77
            result.check_returncode()
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--gpu-trace", type=Path)
    args = parser.parse_args()
    for path in args.images:
        image = path.read_bytes()
        assert unpack("<i", image[0x49E224:0x49E228]) == (1,)
        sample = CameraSample(image)
        for version in (15, 54):
            for shift in (0, 512):
                for compute in (False, True):
                    check_frame(sample, version, shift, compute)
        print(f"{path.parent}: 8 camera-origin, world-matrix and CPU/GPU-dispatch cases")
    original_shader = check_shaders(args.images)
    if args.gpu_trace:
        return check_gpu_trace(args.gpu_trace, original_shader)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
