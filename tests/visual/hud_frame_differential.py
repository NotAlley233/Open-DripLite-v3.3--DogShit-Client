"""Replay the three HUD cache clocks and layer dispatch in each image."""

import argparse
import ctypes as c
from itertools import product
from pathlib import Path
import random
import struct
import sys

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, Uc
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R12, UC_X86_REG_R13, UC_X86_REG_R14, UC_X86_REG_R15,
    UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM2,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.gl_vertex_init_replay import VertexInitReplay
from tests.visual.hud_blur_sample import COLOR_FRAGMENT_CAPABILITIES, CapabilityProbe
from tests.visual.hud_blur_sample import Sample as BlurSample
from tests.visual.notifications_differential import Sample as NativeSample

DEPTH_TEST = 0x0b71
CULL_FACE = 0x0b44
STENCIL_TEST = 0x0b90


class Sample:
    base = 0x2000000
    config = base + 0x1000
    frame = base + 0x2000
    window = base + 0x3000
    phases = base + 0x4000
    cache = base + 0x5000
    targets = base + 0x6000
    stack = base + 0x8000
    dispatch = base + 0x9000
    stubs = base + 0xA000
    end = 0x8fb4
    layers = {0: "combined", 0x10: "elements", 0x20: "foreground", 0x30: "hud",
              0x40: "blur_source", 0x50: "scene_source", 0x120: "scene_effect", 0x130: "blur"}

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.cpu.mem_map(0, (len(image) + 4095) & ~4095)
        self.cpu.mem_write(0, image)
        self.cpu.mem_map(self.base, 0x10000)
        self.put("Q", 0x465688, self.base)
        self.put("Q", self.base, self.config)
        self.put("Q", 0x465208, self.base + 8)
        self.put("Q", self.base + 8, self.base + 0x500)
        self.put("Q", 0x49ea48, self.phases)
        self.put("QQ", self.phases + 0x180, self.phases + 0x200, self.phases + 0x208)
        self.put("Q", self.phases + 0x200, self.base + 0x700)
        self.put("Q", self.frame + 8, self.frame + 0x100)
        self.put("Q", self.frame + 0x100, self.window)
        self.put("Q", self.window, self.window + 0x100)
        self.put("Q", self.window + 8, self.window + 0x100)
        self.put("2Q", self.window + 0x100, self.window + 0x200, self.window + 0x300)
        self.put("Q", self.window + 0x218, self.stubs + 0x60)
        self.put("Q", self.window + 0x2b8, self.stubs + 0x70)
        self.put("Q", self.window + 0x320, self.stubs + 0xb0)
        self.put("Q", self.window + 0x10, self.window + 0x108)
        self.put("QQ", 0x465518 + 0x28, self.stubs, self.stubs + 0x10)
        self.put("Q", self.stack + 0x400, self.base + 0x500)
        self.put("Q", self.stack + 0x1e0, self.base + 0xc000)
        self.put("Q", self.base + 0xc000, self.base + 0xc100)
        self.put("16d", self.base + 0xc100, *(float(index % 5 == 0) for index in range(16)))
        self.put("2Q", self.stack + 0x1f8, 0, 1)
        self.put("3q", 0x49ea68, 0, 0, 0)
        self.put("Q", 0x49ea80, 0)
        self.put("I", 0x49c004, 320)
        for offset in self.layers:
            target = self.targets + offset * 2
            self.put("Q", self.cache + offset, target)
            self.put("II", target + 0x2c, offset + 1, offset + 1)

        callbacks = {
            0x422940: lambda *_: self.write(UC_X86_REG_RAX, self.now * 1_000_000),
            0x422600: lambda *_: self.write(UC_X86_REG_RAX, self.dispatch),
            0x30e990: lambda *_: self.write(UC_X86_REG_RAX, self.cache),
            0x30e910: lambda *_: self.write(UC_X86_REG_RAX, self.base + 0x600),
            self.stubs + 0x60: self.has_external_effect,
            self.stubs + 0x70: self.texture_query,
            self.stubs + 0xb0: self.resolve_window,
            self.stubs + 0x10: self.dispatch_stage,
            self.stubs + 0x20: self.monitor_from_window,
            self.stubs + 0x30: self.monitor_info,
            self.stubs + 0x40: self.display_settings,
            0xd31d0: self.begin,
            0xd1340: lambda *_: self.trace.append(("clear", self.layer())),
            0xd1930: lambda *_: self.trace.append(("blend", self.bound, self.layer(), self.factor)),
            0xd1b10: self.hud_into_combined,
            0x9f40: self.bind_cache,
            0xd8080: self.bind_output,
            0xd8290: lambda *_: self.trace.append(("clear", self.bound)),
            0xaaf0: self.blur,
            0xe0790: self.blur_scene,
            0xd7ed0: self.bind_texture,
            0xdb790: self.copy_texture,
            0x30d970: self.alpha_threshold,
            self.stubs + 0x80: self.stencil_op,
            self.stubs + 0x90: self.stencil_mask,
            self.stubs + 0xa0: self.stencil_func,
            0x18c10: lambda *_: self.trace.append(("text", self.bound)),
            0xe1560: self.blend_factors,
            0x18440: None, 0x18c90: None, 0x18470: None, 0x18940: None,
            self.stubs: None, 0xd1640: None, 0xd1a60: None, 0xe1400: self.enable, 0xdf5a0: None,
            0x30db30: None,
        }
        for offset, stub in ((0x48da28, 0x20), (0x48d9f0, 0x30), (0x48d9a8, 0x40),
                             (0x48d6d0, 0x80), (0x48d6c8, 0x90), (0x48d6c0, 0xa0)):
            self.put("Q", offset, self.stubs + stub)
        for address, callback in callbacks.items():
            self.cpu.mem_write(address, b"\xc3")
            if callback:
                self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def write(self, register, value):
        self.cpu.reg_write(register, value)

    def read(self, register):
        return self.cpu.reg_read(register)

    def layer(self, register=UC_X86_REG_RCX):
        return self.layers[(self.read(register) - self.targets) // 2]

    def has_external_effect(self, *_):
        self.trace.append(("external_effect_query",))
        self.write(UC_X86_REG_RAX, int(self.scene_texture is not None))

    def resolve_window(self, *_):
        assert self.read(UC_X86_REG_RCX) == self.window + 0x108
        self.trace.append(("resolve_window",))
        self.write(UC_X86_REG_RAX, self.window + 0x400)

    def texture_query(self, *_):
        expected = self.window + (0x400 if self.wrapped else 0x100)
        assert self.read(UC_X86_REG_RDX) == expected
        self.trace.append(("texture_query", self.scene_texture))
        self.write(UC_X86_REG_RAX, self.scene_texture & 0xffffffff)

    def dispatch_stage(self, *_):
        selector, = self.get("Q", self.dispatch + 0x18)
        self.trace.append(("stage", selector - 1, self.bound))

    def monitor_from_window(self, *_):
        assert self.read(UC_X86_REG_RCX) == self.hwnd
        assert self.read(UC_X86_REG_RDX) == 2
        self.write(UC_X86_REG_RAX, self.monitor)

    def monitor_info(self, *_):
        assert self.read(UC_X86_REG_RCX) == self.monitor
        assert self.get("I", self.read(UC_X86_REG_RDX)) == (72,)
        if self.monitor:
            self.cpu.mem_write(self.read(UC_X86_REG_RDX) + 0x28, b"test\x00")
        self.write(UC_X86_REG_RAX, int(bool(self.monitor)))

    def display_settings(self, *_):
        if self.monitor:
            assert bytes(self.cpu.mem_read(self.read(UC_X86_REG_RCX), 5)) == b"test\x00"
        assert self.read(UC_X86_REG_RDX) == 0xffffffff
        devmode = self.read(UC_X86_REG_R8)
        assert self.get("H", devmode + 0x24) == (156,)
        self.refresh_queries.append(self.monitor)
        if self.reported_hz > 0:
            self.put("I", devmode + 0x78, self.reported_hz)
        self.write(UC_X86_REG_RAX, int(self.reported_hz > 0))

    def begin(self, *_):
        self.bound = self.layer()
        self.trace.append(("begin", self.bound))

    def hud_into_combined(self, *_):
        source, = self.get("Q", self.read(UC_X86_REG_RSP) + 0x28)
        assert source == self.targets + 0x30 * 2
        assert self.bound == "combined"
        self.trace.append(("blend", self.bound, "hud", self.factor))

    def bind_cache(self, *_):
        self.bound = self.layers[self.read(UC_X86_REG_RDX) - 1]

    def bind_output(self, *_):
        assert self.read(UC_X86_REG_R8) == 0
        self.bound = "present"

    def blend_factors(self, *_):
        assert self.read(UC_X86_REG_R8) == 0x303
        self.factor = self.read(UC_X86_REG_RDX)

    def blur(self, *_):
        assert self.read(UC_X86_REG_RDX) == 0x40 + 1
        assert self.get("I", self.read(UC_X86_REG_R8)) == (0,)
        assert self.read(UC_X86_REG_R9) == 2
        assert self.get("I", self.read(UC_X86_REG_RSP) + 0x28) == (0x3faa3d71,)
        self.trace.append(("blur", self.bound, "blur_source"))

    def bind_texture(self, *_):
        assert self.read(UC_X86_REG_RDX) == 0xde1
        self.bound_texture = self.read(UC_X86_REG_R8)

    def copy_texture(self, *_):
        assert self.bound_texture == self.scene_texture
        self.trace.append(("copy", self.bound, self.bound_texture))

    def alpha_threshold(self, *_):
        assert self.get("I", self.read(UC_X86_REG_RDX)) == (4,)
        bits = self.read(UC_X86_REG_XMM2) & 0xffffffff
        self.trace.append(("alpha_threshold", bits))

    def enable(self, *_):
        capability, on = self.read(UC_X86_REG_RDX), self.read(UC_X86_REG_R8) & 0xff
        if capability in (0xb90, 0xbe2) and self.bound in ("scene_source", "scene_effect"):
            self.trace.append(("enable", capability, on))

    def stencil_op(self, *_):
        self.trace.append(("stencil_op", *(self.read(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))))

    def stencil_mask(self, *_):
        self.trace.append(("stencil_mask", self.read(UC_X86_REG_RCX)))

    def stencil_func(self, *_):
        self.trace.append(("stencil_func", *(self.read(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))))

    def blur_scene(self, *_):
        assert self.read(UC_X86_REG_RDX) == 0x50 + 1
        stack = self.read(UC_X86_REG_RSP)
        assert self.get("I4xI", stack + 0x28) == (2, 0x3faa3d71)
        assert self.bound == "scene_effect"
        self.trace.append(("blur", self.bound, "scene_source"))

    def run(self, now, mode, effects, width, height, listen, monitor=0, reported_hz=320,
            scene_texture=None, wrapped=False, hwnd=None):
        self.now, self.monitor, self.reported_hz = now, monitor, reported_hz
        self.hwnd = monitor if hwnd is None else hwnd
        self.put("Q", 0x4a4ec0, self.hwnd)
        self.scene_texture, self.wrapped = scene_texture, wrapped
        self.trace, self.bound, self.factor = [], "present", 1
        self.refresh_queries = []
        if reported_hz <= 0:
            # Make the existing stack contents deterministic for a failed query.
            self.put("I", self.stack + 0xf8, self.get("I", 0x49c004)[0])
        self.put("i", self.config + 0x6c4, mode)
        self.put("B", self.config + 0x63c, effects)
        self.put("B", self.phases + 0x1d8, listen)
        self.put("B", self.window + 0x20, wrapped)
        self.write(UC_X86_REG_RSP, self.stack)
        self.write(UC_X86_REG_RSI, self.frame)
        self.write(UC_X86_REG_RDI, width)
        self.write(UC_X86_REG_RBX, height)
        self.cpu.emu_start(0x874f, self.end, count=20000)
        assert self.read(UC_X86_REG_RIP) == self.end
        return self.trace, self.get("3q", 0x49ea68), self.get("I", 0x49c004)[0]


class State(c.Structure):
    _fields_ = [("rows", c.c_uint64), ("combined", c.c_uint64), ("elements", c.c_uint64),
                ("display", c.c_size_t), ("hz", c.c_int32)]


class Frame(c.Structure):
    _fields_ = [("size", c.c_uint32), ("now", c.c_uint64), ("width", c.c_int32), ("height", c.c_int32),
                ("mode", c.c_int32), ("effects", c.c_uint8), ("listen", c.c_uint8)]


class Command(c.Structure):
    _fields_ = [("action", c.c_int), ("destination", c.c_int), ("source", c.c_int), ("straight", c.c_uint8)]


Execute = c.CFUNCTYPE(c.c_int, c.c_void_p, c.POINTER(Command))
Display = c.CFUNCTYPE(c.c_size_t, c.c_void_p)
Refresh = c.CFUNCTYPE(c.c_int32, c.c_void_p, c.c_size_t)


class Target(c.Structure):
    _fields_ = [("size", c.c_uint32), ("context", c.c_void_p), ("execute", Execute),
                ("display", Display), ("hz", Refresh)]


class Client:
    layers = ("present", "hud", "elements", "foreground", "combined", "blur_source", "blur", "scene_effect")
    selectors = {"hud": 0x68, "elements": 0x58, "combined": 0x60}

    def __init__(self, dll):
        self.dll = c.CDLL(str(dll.resolve()))
        self.compose = self.dll.opendrip_hud_compose_frame
        self.compose.argtypes = [c.POINTER(State), c.POINTER(Frame), c.POINTER(Target)]
        self.state = State()
        self.target = Target(c.sizeof(Target), None, Execute(self.execute),
                             Display(lambda _: self.monitor), Refresh(self.refresh))

    def refresh(self, _, display):
        assert display and display == self.monitor
        self.refresh_queries.append(display)
        return self.reported_hz

    def execute(self, _, pointer):
        action, dest, source, straight = (getattr(pointer.contents, field)
                                         for field in ("action", "destination", "source", "straight"))
        destination = self.layers[dest]
        if action == 0:
            verb = "clear" if destination in ("blur", "blur_source", "scene_effect") else "begin"
            self.trace.append((verb, destination))
        elif action == 1:
            self.trace.append(("stage", self.selectors[destination], destination))
        elif action == 2:
            self.trace.append(("text", destination))
        elif action == 3:
            self.trace.append(("blend", destination, self.layers[source], 0x302 if straight else 1))
        elif action == 4:
            self.trace.append(("blur", destination, self.layers[source]))
        elif action == 5:
            self.trace.extend((("external_effect_query",), ("clear", destination)))
        else:
            return 0
        return self.failed_action != action

    def run(self, now, mode, effects, width, height, listen, monitor=0, reported_hz=320, failed_action=None):
        self.monitor, self.reported_hz = monitor, reported_hz
        self.trace, self.failed_action = [], failed_action
        self.refresh_queries = []
        frame = Frame(c.sizeof(Frame), now, width, height, mode, effects, listen)
        status = self.compose(c.byref(self.state), c.byref(frame), c.byref(self.target))
        assert status == (0 if failed_action is None else 4)
        return self.trace, (self.state.rows, self.state.combined, self.state.elements), self.state.hz or 320


def cases():
    for now in range(24):
        yield now, 0, 1, 181, 92, 1
    for now in (24, 25, 31, 32, 33, 39, 40, 47, 48, 49, 54, 55, 60, 65, 80, 81):
        yield now, 0, now % 2, 181, 92, 1, 1, 60
    rng = random.Random(0x8470)
    now = 81
    for _ in range(280):
        now += rng.choice((0, 0, 1, 2, 3, 8, 15, 16))
        yield (now, rng.choice((0, 1, -3)), rng.randrange(2), rng.choice((4, 5, 80, 81)),
               rng.choice((4, 5, 56, 70)), rng.randrange(2), rng.choice((0, 1, 2, 3)),
               rng.choice((60, 144, 240, 320, 1001)))


def test_retry(dll):
    client = Client(dll)
    args = (32, 0, 1, 80, 60, 1)
    _, clocks, _ = client.run(*args, failed_action=5)
    assert clocks == (0, 32, 32)
    trace, clocks, _ = client.run(*args)
    assert clocks == (32, 32, 32) and trace[0] == ("begin", "hud")
    assert ("begin", "combined") not in trace


def test_display_cache(sample, client):
    cases = (
        # now, monitor, reported Hz, cached monitor, effective Hz, frequency queries
        (15, 1, 240, 0, 320, []),
        (16, 1, 0, 1, 320, [1]),
        (32, 1, 240, 1, 320, []),
        (48, 2, 240, 2, 240, [2]),
        (64, 3, 0, 3, 240, [3]),
        (80, 3, 144, 3, 240, []),
        (96, 0, 320, 3, 240, []),
        (112, 2, 60, 2, 60, [2]),
        (128, 3, 144, 3, 144, [3]),
        (144, 3, 360, 3, 144, []),
    )
    for now, monitor, reported, display, hz, queries in cases:
        args = now, 0, 1, 181, 92, 1, monitor, reported
        expected, actual = sample.run(*args), client.run(*args)
        assert expected == actual and expected[2] == hz, (args, expected, actual)
        assert sample.get("Q", 0x49ea80) == (display,) and client.state.display == display, args
        assert sample.refresh_queries == queries and client.refresh_queries == queries, args


def test_monitor_lookup_failure(sample, client):
    frames = (
        # Time, window, monitor, reported Hz, cached monitor, effective Hz, mode queries, elements refresh.
        (16, 41, 8, 240, 8, 240, [8], True),
        (32, 0, 0, 0, 8, 240, [], True),
        (48, 41, 0, 0, 0, 240, [0], True),
        (64, 41, 8, 60, 8, 60, [8], True),
        (68, 41, 8, 60, 8, 60, [], False),
    )
    for now, hwnd, monitor, reported_hz, cached, hertz, queries, elements in frames:
        args = now, 1, 0, 181, 92, 1, monitor, reported_hz
        trace, _, actual_hz = sample.run(*args, hwnd=hwnd)
        assert sample.get("Q", 0x49ea80) == (cached,), args
        assert (actual_hz, sample.refresh_queries) == (hertz, queries), args
        assert (("begin", "elements") in trace) == elements, args

        # The public callback still uses zero to indicate that no display was observed.
        _, _, public_hz = client.run(*args)
        assert (client.state.display, public_hz) == (8, 240), args
        assert client.refresh_queries == ([8] if now == 16 else []), args


def test_scene(sample):
    def effect_events(now, texture, mode=0, wrapped=False, expect_query=True):
        trace, _, _ = sample.run(now, mode, 0, 181, 92, 1, scene_texture=texture, wrapped=wrapped)
        if not expect_query:
            assert ("external_effect_query",) not in trace
            return [event for event in trace if event[0] == "clear"]
        start = trace.index(("external_effect_query",))
        end = trace.index(("blend", "present", "elements", 0x302))
        return trace[start:end]

    def expected(texture, wrapped=False):
        trace = [("external_effect_query",)]
        if wrapped:
            trace.append(("resolve_window",))
        trace.append(("texture_query", texture))
        return trace + [
            ("enable", 0xbe2, 0), ("copy", "scene_source", texture), ("enable", 0xbe2, 1),
            ("blend", "scene_source", "elements", 1), ("begin", "scene_effect"),
            ("enable", 0xb90, 1), ("stencil_op", 0x1e00, 0x1e00, 0x1e01),
            ("stencil_mask", 0xff), ("stencil_func", 0x207, 1, 0xff),
            ("alpha_threshold", 0x3ea8f5c3), ("blend", "scene_effect", "combined", 1),
            ("alpha_threshold", 0), ("stencil_mask", 0), ("stencil_func", 0x202, 1, 0xff),
            ("stencil_op", 0x1e00, 0x1e00, 0x1e00), ("blur", "scene_effect", "scene_source"),
            ("stencil_mask", 0xff), ("stencil_func", 0x207, 0, 0xff), ("enable", 0xb90, 0),
        ]

    assert effect_events(8, 77, expect_query=False) == []
    assert effect_events(16, 77) == expected(77)
    assert effect_events(24, 78, expect_query=False) == []
    assert effect_events(32, -1) == [("external_effect_query",), ("texture_query", -1), ("clear", "scene_effect")]
    assert effect_events(48, 79, wrapped=True) == expected(79, wrapped=True)
    assert effect_events(64, 80, mode=1, expect_query=False) == [("clear", "scene_effect")]
    assert effect_events(80, 0) == [("external_effect_query",), ("texture_query", 0), ("clear", "scene_effect")]


class FrameBlendSample(Sample):
    state = Sample.stack + 0x2d8

    def __init__(self, image):
        super().__init__(image)
        version, = struct.unpack_from("<i", image, 0x49e208)
        self.put("Q", 0x465210, self.base + 0x400)
        self.put("i", self.base + 0x400, version)
        for start, end in ((0xe1400, 0xe153c), (0xe1560, 0xe157f), (0xd82d0, 0xd82e9)):
            self.cpu.mem_write(start, image[start:end])

        for index, (slot, operation) in enumerate(((0x48d620, "enable"), (0x48d600, "disable"),
                                                   (0x48d5a0, "factors"))):
            callback = self.stubs + 0x200 + index * 0x10
            self.put("Q", slot, callback)
            self.cpu.mem_write(callback, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, op=operation: self.record_gl(op),
                              begin=callback, end=callback)

        for address in (0x90fe, 0x9122, 0x91cb, 0x926f):
            self.cpu.hook_add(UC_HOOK_CODE, self.scene_submission, begin=address, end=address)
        for address in (0x8ebc, 0x8ef0, 0x8f0a, 0x8f52, 0x8f6e, 0x8f90):
            self.cpu.hook_add(UC_HOOK_CODE, self.present_submission, begin=address, end=address)
        self.cpu.hook_add(UC_HOOK_CODE, self.finish, begin=0xdf5a0, end=0xdf5a0)

    def cached_blend(self):
        return (*self.get("i", self.state + 0x44), *self.get("2i", self.state + 0x58))

    def record_gl(self, operation):
        args = (self.read(UC_X86_REG_RCX),)
        if operation == "factors":
            args += (self.read(UC_X86_REG_RDX),)
        self.bridge.append((self.bound, operation, *args))

    def scene_submission(self, _, address, *_args):
        self.scene_draws.append((address, self.bound, self.cached_blend()))

    def present_submission(self, *_):
        self.present_draws.append((self.layer(), self.cached_blend()))

    def finish(self, *_):
        assert self.read(UC_X86_REG_RCX) + 0x130 == self.state
        self.terminal.append(self.cached_blend())

    def replay(self, mode, effects, clocks, blend_enabled, *, scene_texture=None, physical=(181, 92), wrapped=False):
        self.bridge, self.scene_draws, self.present_draws, self.terminal = [], [], [], []
        self.put("3q", 0x49ea68, *clocks)
        # The frame replay starts after the native context constructor.
        self.put("i", self.state + 0x44, blend_enabled)
        self.put("2i", self.state + 0x58, -1, -1)
        self.run(16, mode, effects, *physical, 1, scene_texture=scene_texture, wrapped=wrapped)


def test_scene_gl_blend(image):
    sample = FrameBlendSample(image)
    full_clocks = (0, 0, 0)
    sparse_clocks = (0, 14, 14)
    for clocks, blend_enabled in ((full_clocks, False), (sparse_clocks, False), (sparse_clocks, True)):
        # Only the rows clock expires in the sparse case. The fixture supplies an empty rows callback.
        sparse = clocks == sparse_clocks
        sample.replay(0, 0, clocks, blend_enabled, scene_texture=77)
        scene_gl = [call for call in sample.bridge if call[0] in ("scene_source", "scene_effect")]
        expected = []
        if blend_enabled or not sparse:
            expected.append(("scene_source", "disable", 0xbe2))
        expected.extend((("scene_source", "enable", 0xbe2), ("scene_effect", "enable", 0xb90)))
        if sparse:
            expected.append(("scene_effect", "factors", 1, 0x303))
        expected.append(("scene_effect", "disable", 0xb90))
        assert scene_gl == expected, (clocks, blend_enabled, scene_gl)
        factors = (-1, -1) if sparse else (1, 0x303)
        assert sample.scene_draws == [
            (0x90fe, "scene_source", (0, *factors)), (0x9122, "scene_source", (1, *factors)),
            (0x91cb, "scene_effect", (1, *factors)), (0x926f, "scene_effect", (1, 1, 0x303)),
        ], (clocks, blend_enabled, sample.scene_draws)


def test_warm_frame_blend(image):
    sample = FrameBlendSample(image)
    premultiplied = (1, 1, 0x303)
    straight = (1, 0x302, 0x303)
    for mode, effects, blend_enabled in product((0, 1), (False, True), (False, True)):
        sample.replay(mode, effects, (15, 15, 15), blend_enabled)
        assert not sample.scene_draws
        assert all(call[0] == "present" for call in sample.bridge), sample.bridge
        expected = [] if blend_enabled else [("present", "enable", 0xbe2)]
        expected.append(("present", "factors", *premultiplied[1:]))
        if mode == 0:
            expected.extend((("present", "factors", *straight[1:]), ("present", "factors", *premultiplied[1:])))
            draws = [("elements", straight), ("scene_effect", straight)]
            if effects:
                draws.append(("blur", straight))
            draws.append(("foreground", straight))
        else:
            draws = [("elements", premultiplied)]
        draws.append(("combined", premultiplied))
        assert sample.bridge == expected, (mode, effects, blend_enabled, sample.bridge)
        assert sample.present_draws == draws, (mode, effects, blend_enabled, sample.present_draws)
        assert sample.terminal == [premultiplied], sample.terminal


class SceneStencilSample(FrameBlendSample):
    def replay_stencil(self, mode, clocks, incoming, *, scene_texture, physical, wrapped=False, blend_enabled=False):
        self.stencil_enabled, self.faces = incoming
        self.stencil_calls, self.scene_states, self.scene_clears = [], {}, []
        self.put("i", self.state + 0x28, -1)
        self.put("i", self.state + 0x54, -1)
        self.replay(mode, 0, clocks, blend_enabled, scene_texture=scene_texture, physical=physical, wrapped=wrapped)

    def stencil_state(self):
        return self.stencil_enabled, self.faces

    def record_gl(self, operation):
        super().record_gl(operation)
        if operation in ("enable", "disable") and self.read(UC_X86_REG_RCX) == STENCIL_TEST:
            self.stencil_enabled = operation == "enable"
            self.stencil_calls.append(("enable", STENCIL_TEST, int(self.stencil_enabled)))

    def set_stencil_fields(self, offset):
        call = self.trace[-1]
        values = call[1:]
        self.faces = tuple((*face[:offset], *values, *face[offset + len(values):]) for face in self.faces)
        self.stencil_calls.append(call)

    def stencil_func(self, *_):
        super().stencil_func()
        self.set_stencil_fields(0)

    def stencil_mask(self, *_):
        super().stencil_mask()
        self.set_stencil_fields(3)

    def stencil_op(self, *_):
        super().stencil_op()
        self.set_stencil_fields(4)

    def begin(self, *_):
        super().begin()
        if self.bound == "scene_effect":
            self.scene_clears.append(self.stencil_state())

    def scene_submission(self, cpu, address, *_args):
        super().scene_submission(cpu, address)
        self.scene_states[address] = self.stencil_state()


def test_scene_stencil_handoff(image):
    sample = SceneStencilSample(image)
    keep, replace = 0x1e00, 0x1e01
    always, equal = 0x207, 0x202
    front = (0x201, 3, 0x3c, 0x0f, replace, keep, 0x1e02)
    back = (0x205, 5, 0xc3, 0xf0, keep, 0x1e03, replace)
    mask = (always, 1, 0xff, 0xff, keep, keep, replace)
    filter_mask = (equal, 1, 0xff, 0, keep, keep, keep)
    terminal = (always, 0, 0xff, 0xff, keep, keep, keep)
    expected_calls = [
        ("enable", STENCIL_TEST, 1),
        ("stencil_op", keep, keep, replace), ("stencil_mask", 0xff), ("stencil_func", always, 1, 0xff),
        ("stencil_mask", 0), ("stencil_func", equal, 1, 0xff), ("stencil_op", keep, keep, keep),
        ("stencil_mask", 0xff), ("stencil_func", always, 0, 0xff),
        ("enable", STENCIL_TEST, 0),
    ]
    for enabled in (False, True):
        incoming = (enabled, (front, back))
        sample.replay_stencil(0, (0, 0, 0), incoming, scene_texture=77, physical=(181, 92))
        assert sample.scene_clears == [incoming], sample.scene_clears
        assert sample.scene_states == {
            0x90fe: incoming, 0x9122: incoming, 0x91cb: (True, (mask, mask)), 0x926f: (True, (filter_mask, filter_mask)),
        }, sample.scene_states
        assert sample.stencil_calls == expected_calls, sample.stencil_calls
        assert sample.stencil_state() == (False, (terminal, terminal)), sample.stencil_state()
        assert sample.terminal

        cases = (
            (0, (0, 0, 0), None, (181, 92)),  # Host scene unavailable.
            (0, (0, 0, 0), 0, (181, 92)),
            (0, (0, 0, 0), -1, (181, 92)),
            (1, (0, 0, 0), 77, (181, 92)),  # Nonzero mode skips the query.
            (0, (15, 15, 15), 77, (181, 92)),  # Warm rows skip the query.
            (0, (0, 0, 0), 77, (4, 92)),
            (0, (0, 0, 0), 77, (181, 4)),
        )
        for mode, clocks, source, physical in cases:
            sample.replay_stencil(mode, clocks, incoming, scene_texture=source, physical=physical)
            assert not sample.stencil_calls and not sample.scene_states, (mode, clocks, source, physical, sample.trace)
            assert sample.stencil_state() == incoming
            assert bool(sample.terminal) == (min(physical) >= 5)


class SceneTextureSample(SceneStencilSample):
    render = Sample.stack + 0x1a8
    scene_framebuffer, filter_framebuffer, external_framebuffer = 181, 182, 61
    filter_textures = (901, 902)
    initial_binding = 83
    invalid_operation = 0x502

    def __init__(self, image):
        super().__init__(image)
        # Retain the real bind, quad, filter and phase suffix. Substitute driver and host calls.
        for entry in (0xd7ed0, 0xdb790, 0xe0790, 0xdf5a0):
            self.cpu.mem_write(entry, image[entry:entry + 1])
        self.cpu.mem_write(0x30c10, b"\x31\xc0\xc3")  # The host does not request the default framebuffer.
        for entry in (0x30d940, 0xd7d00, 0xd7e00, 0xd7ea0, 0xd8120, 0xd8220):
            self.cpu.mem_write(entry, b"\xc3")
        graphics, functions, work, host = (self.base + offset for offset in (0xc300, 0xc500, 0xc600, 0xc700))
        self.put("Q", 0x4a4e70, functions)
        self.put("Q", 0x4a4e80, graphics)
        self.put("I", graphics + 0x10, 73)
        self.put("2I", graphics + 0x98, *self.filter_textures)
        self.put("Q", self.cache + 0xa0, work)
        self.put("I", work + 0x2c, self.filter_framebuffer)
        self.put("Q", self.frame + 0x30, host)
        self.put("3Q", host, host + 8, host + 0x10, host + 0x18)
        for slot in (0x18, 0x28, 0x38, 0x48, 0x58, 0x68, 0x88, 0x98):
            self.put("Q", host + 0x18 + slot, self.stubs)

        # Both driver aliases are copied from the original imports in each sample.
        for alias, iat in ((0x48d598, 0x10c9008), (0x48d648, 0x10c90b8)):
            assert self.get("Q", alias) == self.get("Q", iat)
        for index, (slots, callback) in enumerate((
            ((0x48d598, 0x10c9008), self.driver_bind), ((0x48d648, 0x10c90b8), self.driver_get_error),
            ((functions + 0x60,), self.driver_active_texture), ((0x48d618,), self.driver_draw),
            ((0x48d5f8,), lambda *_: None),
        )):
            entry = self.stubs + 0x500 + index * 0x10
            for slot in slots:
                self.put("Q", slot, entry)
            self.cpu.mem_write(entry, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=entry, end=entry)

    def bind_texture(self, *_):
        pass  # Preserve the inherited entry's hook while the native tail jump reaches the driver.

    def copy_texture(self, *_):
        pass  # The native quad reaches driver_draw below.

    def alpha_threshold(self, *_):
        caller, = self.get("Q", self.read(UC_X86_REG_RSP))
        if caller in (0x91c2, 0x91f2):
            super().alpha_threshold()

    def bind_output(self, *_):
        assert self.read(UC_X86_REG_RDX) == 0x8d40
        caller, = self.get("Q", self.read(UC_X86_REG_RSP))
        if caller == 0x8e5c:
            super().bind_output()
        self.live_framebuffer = self.read(UC_X86_REG_R8)

    def driver_bind(self, *_):
        target, name = (self.read(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX))
        assert target == 0xde1
        caller, = self.get("Q", self.read(UC_X86_REG_RSP))
        if caller == 0x90e3:
            self.trace.append(("scene bind", self.unit, name))
            self.scene_driver.append(("bind", self.cached_blend()[0]))
            if self.reject_bind:
                self.error = self.invalid_operation
                return
        self.textures[self.unit] = name

    def record_gl(self, operation):
        super().record_gl(operation)
        if self.bound == "scene_source" and operation == "disable" and self.read(UC_X86_REG_RCX) == 0xbe2:
            self.scene_driver.append(("disable blend",))

    def driver_get_error(self, *_):
        self.error_reads += 1
        self.write(UC_X86_REG_RAX, self.error)
        self.error = 0

    def driver_active_texture(self, *_):
        self.unit = self.read(UC_X86_REG_RCX) - 0x84c0
        if self.bound == "present":
            self.suffix_units.append(self.unit)

    def driver_draw(self, *_):
        assert tuple(self.read(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)) == (
            5, 4, 0x1403, 0,
        )
        binding = self.textures[self.unit]
        if self.bound == "scene_source":
            self.trace.append(("copy", self.bound, binding))
            self.scene_driver.append(("copy", self.error))
        elif self.bound == "scene_effect":
            self.filter_draws.append((self.live_framebuffer, binding, self.error))

    def replay_texture(self, texture, *, reject_bind=False, wrapped=False, warm=False):
        self.error, self.error_reads, self.reject_bind = 0, 0, reject_bind
        self.unit, self.textures = 4, {4: self.initial_binding}
        self.live_framebuffer = self.scene_framebuffer
        self.scene_driver, self.filter_draws, self.suffix_units = [], [], []
        physical = (181, 92)
        # Seed cached filter targets and the framebuffer stack. Filter reads width and height from the context.
        queue = self.base + 0xc200
        self.put("Q", queue, self.base + 0xe000)
        self.put("2Q", self.render + 0xa0, queue, queue + 8)
        self.put("2Q", self.render + 0xb8, 0, 0)
        self.put("4i", self.render + 0xcc, 0, 0, *physical)
        self.put("3i", self.render + 0x118, self.scene_framebuffer, 0, self.initial_binding)
        self.put("4i", self.state + 0xa0, 41, 42, 43, 44)
        self.put("i", self.state + 0xe4, 4)
        self.put("i", self.state + 0x108, self.external_framebuffer)
        self.put("2f", self.render + 0x250, *physical)
        self.put("2f2i", 0x4a4e88, 135.75, 69, *physical)
        incoming_face = (0x201, 3, 0x3c, 0x0f, 0x1e01, 0x1e00, 0x1e02)
        self.replay_stencil(0, (15, 15, 15) if warm else (0, 0, 0), (False, (incoming_face, incoming_face)),
                            scene_texture=texture, physical=physical, wrapped=wrapped, blend_enabled=True)


def test_scene_texture_bounds(image):
    sample = SceneTextureSample(image)
    int_max = 2**31 - 1
    sources = [(value, False) for value in (-(2**31), -2, -1, 0, 1, int_max)] + [(int_max, True)]
    cases = [(wrapped, source, reject_bind, False) for wrapped, (source, reject_bind) in product((False, True), sources)]
    cases.extend(((False, None, False, False), (False, int_max, True, True)))
    for case in cases:
        wrapped, source, reject_bind, warm = case
        sample.replay_texture(source, reject_bind=reject_bind, wrapped=wrapped, warm=warm)
        assert sample.error_reads == 0, case
        assert sample.suffix_units == [4, 5, 6, 7, 0], (case, sample.suffix_units)
        assert sample.textures == {4: 41, 5: 42, 6: 43, 7: 44}, (case, sample.textures)
        assert sample.live_framebuffer == sample.external_framebuffer, (case, sample.live_framebuffer)
        assert sample.terminal == [(1, 1, 0x303)], (case, sample.terminal)
        if warm:
            assert ("external_effect_query",) not in sample.trace and ("clear", "scene_effect") not in sample.trace
            assert not sample.scene_driver and not sample.scene_states and not sample.filter_draws, case
            assert sample.error == 0, case
            continue

        start = sample.trace.index(("external_effect_query",))
        end = sample.trace.index(("blend", "present", "elements", 0x302))
        trace = sample.trace[start:end]
        query = [("external_effect_query",)]
        if wrapped:
            query.append(("resolve_window",))
        if source is not None:
            query.append(("texture_query", source))
        assert trace[:len(query)] == query, (case, trace)
        if source is None or source <= 0:
            assert trace[len(query):] == [("clear", "scene_effect")], (case, trace)
            assert not sample.scene_driver and not sample.scene_states and not sample.filter_draws, case
            assert sample.error == 0, case
            continue

        sampled = sample.initial_binding if reject_bind else source
        error = sample.invalid_operation if reject_bind else 0
        assert sample.scene_driver == [("bind", 1), ("disable blend",), ("copy", error)], (case, sample.scene_driver)
        assert trace[len(query):len(query) + 5] == [
            ("scene bind", 4, source), ("enable", 0xbe2, 0), ("copy", "scene_source", sampled),
            ("enable", 0xbe2, 1), ("blend", "scene_source", "elements", 1),
        ], (case, trace)
        assert sample.scene_states[0x91cb][0] and sample.scene_states[0x926f][0], (case, sample.scene_states)
        assert ("blur", "scene_effect", "scene_source") in trace, (case, trace)
        assert trace[-3:] == [("stencil_mask", 0xff), ("stencil_func", 0x207, 0, 0xff),
                              ("enable", STENCIL_TEST, 0)], (case, trace)
        first, second = sample.filter_textures
        fbo = sample.filter_framebuffer
        assert sample.filter_draws == [(fbo, 0x51, error), (fbo, first, error), (fbo, second, error),
                                       (sample.scene_framebuffer, first, error)], (case, sample.filter_draws)
        assert sample.error == error, case


class RasterizerDiscardProbe:
    def __init__(self, sample):
        self.sample = sample
        self.reset()
        for slot, enabled in ((0x48d620, True), (0x48d600, False)):
            entry, = sample.get("Q", slot)
            sample.cpu.hook_add(UC_HOOK_CODE, self.change, user_data=enabled, begin=entry, end=entry)

    def reset(self):
        self.enabled = True
        self.changes = []
        self.draws = []

    def change(self, cpu, _address, _size, enabled):
        if cpu.reg_read(UC_X86_REG_RCX) == 0x8c89:  # GL_RASTERIZER_DISCARD
            self.enabled = enabled
            self.changes.append(enabled)

    def watch_draw(self, slot):
        entry, = self.sample.get("Q", slot)
        self.sample.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.draws.append(self.enabled), begin=entry, end=entry)

    def verify(self, count):
        assert not self.changes and self.enabled, self.changes
        assert self.draws == [True] * count, (count, self.draws)


def color_capability_probe(sample, states, *draw_slots):
    probe = CapabilityProbe(sample, COLOR_FRAGMENT_CAPABILITIES)
    probe.begin(states)
    for slot in draw_slots:
        probe.watch_draw(slot)
    return probe


def test_present_blend(image, native=None, *, fragment_state=None, watched=COLOR_FRAGMENT_CAPABILITIES):
    frame = Sample(image)
    if native is None:
        native = NativeSample(image)
    renderer, programs, program, layer, quad, functions = (
        native.heap + offset for offset in (0, 0x400, 0x800, 0xc00, 0x1000, 0x1200)
    )
    native.put("B", renderer + 0x260, 1)
    native.put("Q", programs + 0x88, program)
    native.put("IB", program + 0x340, 18, 1)
    native.put("Q", 0x4a4e80, quad)
    native.put("I", quad + 0x10, 73)
    native.put("Q", 0x4a4e70, functions)
    native.stub(0x30e910, lambda *_: native.set(UC_X86_REG_RAX, programs))

    gl_calls = []
    for index, (slot, name, registers) in enumerate((
        (0x48d5a0, "factors", (UC_X86_REG_RCX, UC_X86_REG_RDX)),
        (functions + 0x68, "program", (UC_X86_REG_RCX,)),
        (0x48d598, "texture", (UC_X86_REG_RCX, UC_X86_REG_RDX)),
        (functions + 0x38, "vertex array", (UC_X86_REG_RCX,)),
        (0x48d618, "draw", (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)),
        (0x48d620, "enable", (UC_X86_REG_RCX,)),
        (0x48d600, "disable", (UC_X86_REG_RCX,)),
    )):
        address = native.exit + 0x100 + 16 * index
        native.put("Q", slot, address)
        native.stub(address, lambda *_, name=name, registers=registers:
                    gl_calls.append((name, *(native.reg(register) for register in registers))))
    discard = RasterizerDiscardProbe(native)
    discard.watch_draw(0x48d618)
    capabilities = None
    if fragment_state is not None:
        capabilities = CapabilityProbe(native, watched)
        capabilities.begin(fragment_state)
        capabilities.watch_draw(0x48d618)

    def invoke(address, rcx, rdx, r8=0):
        native.put("Q", native.stack, native.exit)
        for register, value in ((UC_X86_REG_RSP, native.stack), (UC_X86_REG_RCX, rcx),
                                (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8)):
            native.set(register, value)
        native.cpu.emu_start(address, native.exit, count=4000)
        assert native.reg(UC_X86_REG_RIP) == native.exit

    straight = 0x302
    destination = 0x303
    mode0 = [("elements", straight), ("scene_effect", straight), ("foreground", straight), ("combined", 1)]
    mode1 = [("elements", 1), ("combined", 1)]
    frames = ((0, 0, mode0), (0, 1, [*mode0[:2], ("blur", straight), *mode0[2:]]),
              (1, 0, mode1), (1, 1, mode1))
    for mode, effects, expected_layers in frames:
        trace, *_ = frame.run(1000, mode, effects, 800, 600, 1)
        presented = [event[2:] for event in trace if event[:2] == ("blend", "present")]
        assert presented == expected_layers, (mode, effects, presented)
        gl_calls.clear()
        for slot in (0x90, 0x11c, 0x120):
            native.put("I", renderer + slot, 0)
        native.put("2I", renderer + 0x188, 0, 0)
        previous_factor = 0
        expected_calls = []
        for index, (_, factor) in enumerate(presented):
            texture = 59 + index
            native.put("I", layer + 0x30, texture)
            invoke(0xe1560, renderer + 0x130, factor, destination)
            invoke(0xd1930, layer, renderer)
            if factor != previous_factor:
                expected_calls.append(("factors", factor, destination))
            if index == 0:
                expected_calls.append(("program", 18))
            expected_calls.append(("texture", 0xde1, texture))
            if index == 0:
                expected_calls.append(("vertex array", 73))
            expected_calls.append(("draw", 5, 4, 0x1403, 0))
            previous_factor = factor
        # The blend wrapper and texture draw update only the GL calls captured here.
        assert gl_calls == expected_calls, (mode, effects, gl_calls)
    count = sum(len(layers) for _, _, layers in frames)
    discard.verify(count)
    if capabilities is not None:
        capabilities.verify(count)
    return count


class ViewportTrace:
    registers = (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
    incoming = (7, 11, 53, 29)

    def __init__(self):
        self.reset()

    def reset(self):
        self.live = self.incoming
        self.writes = []

    def install(self, sample, image, callback, *, image_base=0):
        assert struct.unpack_from("<Q", image, 0x48d6f8) == struct.unpack_from("<Q", image, 0x10c9168)
        sample.cpu.mem_write(image_base + 0xd8220, image[0xd8220:0xd8237])
        sample.put("Q", image_base + 0x48d6f8, callback)
        sample.cpu.mem_write(callback, b"\xc3")
        sample.cpu.hook_add(UC_HOOK_CODE, self.set_viewport, begin=callback, end=callback)

    def set_viewport(self, cpu, *_):
        self.live = tuple(cpu.reg_read(register) for register in self.registers)
        self.writes.append(self.live)


def test_stage16_viewport(image):
    # The allocation fixture also reuses the frame helpers in this module.
    from tests.visual.hud_stage16_size_sample import RenderTargetsSample

    class PresentSample(Sample):
        def copy_texture(self, *_):
            pass  # Final composition reaches the original quad and driver below.

    viewport = ViewportTrace()
    targets = RenderTargetsSample(image)
    viewport.install(targets, image, targets.base + 0x13c0)
    phases, bucket, subscriber, bindings = (
        targets.graphics_state + offset for offset in (0x400, 0x700, 0x740, 0x1000)
    )
    targets.put("Q", 0x49ea48, phases)
    targets.put("B", phases + 0x1d8, 1)
    targets.put("2Q", phases + 0x180, bucket, bucket + 8)
    targets.put("Q", bucket, subscriber)
    stages = []

    def stage(cpu, *_):
        context = cpu.reg_read(UC_X86_REG_R9)
        callback = cpu.reg_read(UC_X86_REG_RCX)
        selector, = targets.get("Q", callback + 0x18)
        stages.append((selector, targets.bound_framebuffer, viewport.live, targets.get("4i", context + 0xcc)))

    callback = targets.base + 0x13d0
    targets.put("Q", 0x465518 + 0x30, callback)
    targets.cpu.mem_write(callback, b"\xc3")
    targets.cpu.hook_add(UC_HOOK_CODE, stage, begin=callback, end=callback)

    frame = PresentSample(image)
    viewport.install(frame, image, frame.stubs + 0x400)
    frame.put("Q", 0x4a4e80, frame.base + 0xf000)
    frame.put("I", frame.base + 0xf010, 73)
    for entry in (0xd1640, 0xd1930, 0xdb790, 0xd8080):
        frame.cpu.mem_write(entry, image[entry:entry + 1])
    for entry in (0x30da70, 0x30d9f0, 0xd7e00):
        frame.cpu.mem_write(entry, b"\xc3")
    draws = []
    framebuffer_binds = []
    screen_matrices = {}
    framebuffer_table = frame.base + 0xf200
    frame.put("Q", 0x4a4e70, framebuffer_table)
    frame.put("Q", framebuffer_table + 0x90, frame.stubs + 0x420)

    def bind_framebuffer(cpu, *_):
        target, name = (cpu.reg_read(register) for register in (UC_X86_REG_RCX, UC_X86_REG_RDX))
        assert (target, name) == (0x8d40, 0)
        framebuffer_binds.append(name)

    bind_driver = frame.stubs + 0x420
    frame.cpu.mem_write(bind_driver, b"\xc3")
    frame.cpu.hook_add(UC_HOOK_CODE, bind_framebuffer, begin=bind_driver, end=bind_driver)

    def read_screen_matrix(cpu, *_):
        uniform, data = (cpu.reg_read(register) for register in (UC_X86_REG_RDX, UC_X86_REG_R8))
        slot, = frame.get("I", uniform)
        screen_matrices[slot] = frame.get("16d", data)

    frame.cpu.hook_add(UC_HOOK_CODE, read_screen_matrix, begin=0x30da70, end=0x30da70)

    def draw(cpu, *_):
        assert frame.bound == "present" and framebuffer_binds == [0]
        assert tuple(cpu.reg_read(register) for register in viewport.registers) == (5, 4, 0x1403, 0)
        projection, model = (screen_matrices[index] for index in (0, 1))
        for x, y in ((-1, 1), (1, 1), (1, -1), (-1, -1)):
            assert abs(projection[0] * (model[0] * x + model[12]) + projection[12] - x) < 3e-7
            assert abs(projection[5] * (model[5] * y + model[13]) + projection[13] + y) < 3e-7
        draws.append((frame.bound_texture, viewport.live))

    driver = frame.stubs + 0x410
    frame.put("Q", 0x48d618, driver)
    frame.cpu.mem_write(driver, b"\xc3")
    frame.cpu.hook_add(UC_HOOK_CODE, draw, begin=driver, end=driver)

    for width, rebuilt in ((96, True), (96, False), (97, True), (97, False)):
        physical = (0, 0, width, 64)
        expected = physical if rebuilt else viewport.incoming
        expected_writes = [physical] * 20 if rebuilt else []
        viewport.reset()
        stages.clear()

        # Begin after 0x8734 has constructed the context with a physical cached rectangle.
        context = targets.stack + 0x1a8
        targets.put("4i", context + 0xcc, *physical)
        targets.stage16_targets(width, 64, rebuilt)
        assert viewport.live == expected and viewport.writes == expected_writes
        cache, = targets.get("Q", 0x4a5078)
        targets.put("2Q", context + 0xa0, bindings, bindings + 8)
        targets.put("Q", bindings, bindings + 0x100)
        targets.put("Q", context + 0xc0, 0)
        targets.put("i", context + 0x118, 0)
        targets.put("Q", targets.stack + 0x48, cache)
        targets.cpu.reg_write(UC_X86_REG_RSI, targets.context)
        targets.cpu.reg_write(UC_X86_REG_R15, 1)
        targets.execute(0x8a0a, 0x8abe, count=2000)
        elements, = targets.get("Q", cache + 0x10)
        assert stages == [(0x59, targets.get("I", elements + 0x2c)[0], expected, physical)], stages

        # The rows-to-combined compositor compares the physical cache, independent of live GL state.
        for register, value in ((UC_X86_REG_RCX, elements), (UC_X86_REG_RDX, context),
                                (UC_X86_REG_R8, width), (UC_X86_REG_R9, 64)):
            targets.cpu.reg_write(register, value)
        targets.execute(0x8dd6, 0xd1b98)
        assert viewport.live == expected and viewport.writes == expected_writes

        # Reuse the observed live viewport for actual default-framebuffer layer submissions.
        context = frame.stack + 0x1a8
        frame.put("2Q", frame.stack + 0x48, frame.cache, frame.cache)
        frame.put("2i", frame.targets + 0x20, width, 64)
        for mode, effects, textures in ((0, 0, (0x11, 0x121, 0x21, 1)),
                                        (0, 1, (0x11, 0x121, 0x131, 0x21, 1)),
                                        (1, 0, (0x11, 1))):
            frame.cpu.mem_write(context, bytes(0x268))
            for slot, storage in ((8, frame.base + 0xd000), (0x38, frame.base + 0xe000)):
                frame.put("2Q", context + slot, storage, storage + 8)
                frame.put("Q", storage, storage + 0x100)
            frame.put("16d", frame.base + 0xd100, *(int(index % 5 == 0) for index in range(16)))
            frame.put("16d", frame.base + 0xe100, 2.0 / width, 0, 0, 0, 0, -2.0 / 64, 0, 0,
                      0, 0, 1, 0, -1, 1, 0, 1)
            frame.put("4i", context + 0xcc, *physical)
            frame.put("i", context + 0x214, 4)
            frame.put("B", frame.config + 0x63c, effects)
            frame.trace = []
            frame.bound = "elements"
            draws.clear()
            framebuffer_binds.clear()
            screen_matrices.clear()
            for register, value in ((UC_X86_REG_RSP, frame.stack), (UC_X86_REG_R13, width), (UC_X86_REG_RBX, 64),
                                    (UC_X86_REG_R12, frame.cache), (UC_X86_REG_R15, mode)):
                frame.write(register, value)
            frame.cpu.emu_start(0x8e4a, 0x8f95, count=3000)
            assert frame.read(UC_X86_REG_RIP) == 0x8f95
            assert framebuffer_binds == [0]
            assert draws == [(texture, expected) for texture in textures], (mode, effects, draws)
            assert viewport.writes == expected_writes, viewport.writes


def test_stage16_filter_viewport(image):
    for call, entry in ((0x8ca9, 0xaaf0), (0xab30, 0xe0790), (0x926f, 0xe0790)):
        opcode, displacement = struct.unpack_from("<Bi", image, call)
        assert opcode == 0xe8 and call + 5 + displacement == entry

    sample = BlurSample(image)
    viewport = ViewportTrace()
    viewport.install(sample, image, sample.exit + 0x220)
    draws = []
    driver = sample.exit + 0x28
    sample.cpu.hook_add(UC_HOOK_CODE, lambda *_: draws.append((sample.framebuffer, viewport.live)),
                        begin=driver, end=driver)

    physical = (0, 0, 97, 65)
    work = 41
    sample.run(physical[2:], 0, 1.25, work, cached_viewport=physical)
    assert not draws and not viewport.writes and viewport.live == viewport.incoming

    sample.run(physical[2:], 2, 1.25, work, cached_viewport=physical)
    reduced = (0, 0, 72, 48)
    assert draws == [(work, reduced)] * 3 + [(sample.original_framebuffer, physical)], draws
    assert viewport.writes == [reduced, physical] and viewport.live == physical, viewport.writes


def test_stage16_viewport_return(path):
    from tests.visual.hud_stage16_size_sample import Image, WindowTextureSample

    image = Image(path)
    sample = WindowTextureSample(image)
    viewport = ViewportTrace()
    viewport_driver = sample.stop + 0x500
    viewport.install(sample, image.data, viewport_driver, image_base=sample.base)
    sample.put("Q", sample.base + 0x10c9168, viewport_driver)
    timer = sample.memory + 0x4900
    sample.put("Q", sample.base + 0x49eb08, timer)
    sample.put("Q", timer, timer + 0x40)
    sample.put("Q", timer + 0x50, sample.stop + 0x510)
    sample.stub(sample.stop + 0x510, lambda: None)
    # Provide the external stage 3 subscribers and host reference cleanup as stand-ins.
    sample.stub(sample.base + 0x58f0, lambda: None)
    sample.stub(sample.base + 0x30e70, lambda: None)

    wrapper_return, swap_target = (0x32a35, 0x49eb68) if sample.legacy else (0x3567c, 0x49eb90)
    swap = sample.memory + 0x4a00
    sample.put("Q", sample.base + swap_target, swap)
    sample.put("Q", swap + 0x18, sample.stop)
    main_return = sample.stack - 8 + 0x458 + 6 * 8
    sample.put("Q", main_return, sample.base + wrapper_return)

    # Allocation and filter replays above establish the live rectangles passed to this suffix.
    for physical, carried in (((96, 64), viewport.incoming), ((96, 64), (0, 0, 96, 64)),
                              ((97, 64), (0, 0, 97, 64)), ((97, 65), (0, 0, 97, 65)),
                              ((4, 64), viewport.incoming)):
        viewport.reset()
        viewport.live = carried
        sample.verify_window(physical)
        assert not viewport.writes and viewport.live == carried

        # Continue from the native main-frame suffix through the exchange wrapper's tail jump.
        sample.cpu.emu_start(sample.base + 0x2ebe4, sample.stop, count=500)
        assert sample.cpu.reg_read(UC_X86_REG_RIP) == sample.stop
        assert not viewport.writes and viewport.live == carried


def test_present_alpha(image, version):
    for mode, count in ((0, 0), (0, 1), (1, 0), (1, 1)):
        frame = Sample(image)
        frame.cpu.mem_map(frame.base + 0x10000, 0x5000)
        frame.put("Q", 0x465210, frame.base + 0x60)
        frame.put("I", frame.base + 0x60, version)
        frame.put("Q", frame.base + 0x500 + 0x12988, count)
        context = frame.stack + 0x1a8
        alpha = context + 0x130
        frame.put("B", context + 0x12c, 1)
        if version > 36:
            frame.put("I", alpha + 0x3c, 1)
            frame.put("I4xf", alpha + 0x74, 0x0200, 0.5)  # A modern host's GL_NEVER.
        for rva in (0xe1400, 0x18940):
            frame.cpu.mem_write(rva, image[rva:rva + 1])
        for index, slot in enumerate((0x48d620, 0x48d600, 0x48d590)):
            target = frame.stubs + 0xc0 + 16 * index
            frame.put("Q", slot, target)
            frame.cpu.mem_write(target, b"\xc3")

        # The real type-2 entry changes state. Keep the setup and skip the texture draw before returning.
        frame.cpu.hook_add(UC_HOOK_CODE, lambda *_: frame.write(UC_X86_REG_RIP, 0x18c00),
                           begin=0x189dc, end=0x189dc)
        presented = []

        def capture(*_):
            if frame.bound == "present":
                assert frame.read(UC_X86_REG_RDX) == context
                enabled, = frame.get("I", alpha + 0x3c)
                comparison, reference = frame.get("I4xI", alpha + 0x74)
                presented.append((frame.layer(), enabled, comparison, reference))

        frame.cpu.hook_add(UC_HOOK_CODE, capture, begin=0xd1930, end=0xd1930)
        frame.run(1000, mode, 0, 800, 600, 1)
        layers = ("elements", "scene_effect", "foreground", "combined") if mode == 0 else ("elements", "combined")
        expected = (0, 0, 0)
        if version > 36:
            expected = (1, 0x0200, 0x3f000000)
        elif count:
            expected = (1, 0x0204, 0x3dcccccd)
        assert presented == [(layer, *expected) for layer in layers], (version, mode, count, presented)


def test_main_hud_scissor(image, scissor_enabled, sample=None, *, fragment_state=None):
    if sample is None:
        sample = NativeSample(image)
    (renderer, programs, rectangle, composite, functions, mesh, targets, mask, framebuffers,
     transform_map, projection_map, instances, rows) = (sample.heap + offset * 0x400 for offset in range(13))
    frame = sample.stack - 8
    module = sample.objects
    output_fbo, mask_fbo = 37, 57
    sample.put("Q", 0x4a4e70, functions)
    sample.put("Q", 0x4a4e80, mesh)
    sample.put("I", mesh + 0x10, 73)
    sample.put("2I", mesh + 0x90, 74, 75)
    sample.put("Q", targets + 0xf0, mask)
    sample.put("Q", mask + 0x10, functions)
    sample.put("2I", mask + 0x2c, mask_fbo, 59)
    sample.put("I", renderer + 0x118, output_fbo)
    sample.put("I", renderer + 0x120, 61)
    sample.put("I", renderer + 0x214, 2)
    sample.put("2Q", renderer + 0xa0, framebuffers, framebuffers + 8)
    sample.put("Q", framebuffers, framebuffers + 0x80)
    sample.put("Q", renderer + 0x240, functions)
    sample.put("2f", renderer + 0x250, 320, 180)
    sample.put("4i", renderer + 0xcc, 0, 0, 320, 180)
    sample.put("B", renderer + 0x260, 1)
    sample.put("3Q", renderer + 0x100, instances, instances, instances + 124 * 4)
    for slot, storage, depth in ((8, transform_map, 2), (0x38, projection_map, 1)):
        sample.put("5Q", renderer + slot, storage, storage + 8, 0, 0, depth)
        sample.put("Q", storage, storage + 0x80)
    sample.put("2Q", module + 0xe0, rows, rows + 0x20)
    for index in range(2):
        row = rows + 0x40 + index * 0x80
        sample.put("Q", rows + index * 16, row)
        sample.put("5f2B", row + 0x18, 1 + index, 2, 20, 10, 2, 1, 1)
        sample.put("B", row + 0x39, index)  # One mask row followed by one post-color row.
        sample.put("4f", row + 0x3c, 0.25, 0.5, 0.75, 0.5)
    for slot, program, handle in ((0x88, composite, 18), (0xa8, rectangle, 17)):
        sample.put("Q", programs + slot, program)
        sample.put("IB", program + 0x340, handle, 1)
    version = sample.heap + 0x3500
    sample.put("Q", 0x465210, version)
    sample.put("i", version, *sample.get("i", 0x49e208))
    sample.stub(0x30e910, lambda *_: sample.set(UC_X86_REG_RAX, programs))
    for address in (0x30da70, 0x30d9f0, 0xa1b0, 0x802d0):
        sample.stub(address, lambda *_: None)

    events = []
    texture_events = []
    viewport = ViewportTrace()
    viewport.install(sample, image, sample.exit + 0x450)
    bound = output_fbo
    initial_box = scissor_box = (5, 8, 91, 37)
    active = scissor_enabled

    def bind():
        nonlocal bound
        assert sample.reg(UC_X86_REG_RCX) == 0x8d40
        bound = sample.reg(UC_X86_REG_RDX)
        events.append(("bind", bound))

    def capability(enabled):
        nonlocal active
        if sample.reg(UC_X86_REG_RCX) == 0x0c11:
            active = enabled
            events.append(("scissor enable", enabled))

    def set_box():
        nonlocal scissor_box
        scissor_box = tuple(sample.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        events.append(("scissor box", scissor_box))

    def draw(instanced):
        args = tuple(sample.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        if instanced:
            args += sample.get("I", sample.reg(UC_X86_REG_RSP) + 0x28)
        else:
            texture_events.append(("draw", *sample.get("I", renderer + 0x214), *sample.get("I", renderer + 0x120)))
        events.append(("draw", bound, active, scissor_box, *args))

    def clear():
        events.append(("clear", bound, active, scissor_box, sample.reg(UC_X86_REG_RCX)))

    def select_texture_unit():
        texture_events.append(("active", sample.reg(UC_X86_REG_RCX)))

    def bind_texture():
        texture_events.append(("bind", sample.reg(UC_X86_REG_RCX), sample.reg(UC_X86_REG_RDX)))

    callbacks = ((functions + 0x90, bind), (0x48d5a8, clear), (functions + 0x70, lambda: draw(True)),
                 (0x48d618, lambda: draw(False)), (0x48d620, lambda: capability(True)),
                 (0x48d600, lambda: capability(False)), (0x48d6b0, set_box),
                 (functions + 0x60, select_texture_unit), (0x48d598, bind_texture))
    other_slots = (functions + 0x38, functions + 0x68, functions + 0x20, functions + 0x18,
                   0x48d5a0)
    for index, (slot, callback) in enumerate((*callbacks, *((slot, None) for slot in other_slots))):
        address = sample.exit + 0x300 + index * 0x10
        sample.put("Q", slot, address)
        sample.stub(address, lambda *_, fn=callback: fn() if fn is not None else None)
    discard = RasterizerDiscardProbe(sample)
    discard.watch_draw(0x48d618)
    discard.watch_draw(functions + 0x70)
    depth = CapabilityProbe(sample, (DEPTH_TEST,))
    sample.put("i", renderer + 0x178, 1)
    depth.begin((True,))
    depth.watch_draw(functions + 0x70)
    depth.watch_draw(0x48d618)
    capabilities = None
    if fragment_state is not None:
        capabilities = color_capability_probe(sample, fragment_state, 0x48d618, functions + 0x70)

    def run(start, end):
        sample.set(UC_X86_REG_RSP, frame)
        sample.cpu.emu_start(start, end, count=9000)
        assert sample.reg(UC_X86_REG_RIP) == end

    for register, value in ((UC_X86_REG_RAX, targets), (UC_X86_REG_R15, targets), (UC_X86_REG_RBP, module),
                            (UC_X86_REG_RSI, renderer), (UC_X86_REG_R14, renderer + 0x130)):
        sample.set(register, value)
    run(0x897f3, 0x8992c)  # Clear, populate and composite the main row mask, then restore the previous texture.
    sample.put("Q", frame + 0x80, module)
    run(0x89f4e, 0x8a05e)  # Resume at the color loop with the same GL state.
    quad = (5, 4, 0x1403, 0)
    assert events == [("bind", mask_fbo), ("clear", mask_fbo, scissor_enabled, initial_box, 0x4000),
                      ("draw", mask_fbo, scissor_enabled, initial_box, *quad, 1), ("bind", output_fbo),
                      ("draw", output_fbo, scissor_enabled, initial_box, *quad),
                      ("draw", output_fbo, scissor_enabled, initial_box, *quad, 1)], events
    assert sample.get("Q", renderer + 0x108) == (instances,)
    assert texture_events == [("active", 0x84c4), ("bind", 0xde1, 59),
                              ("draw", 4, 59), ("bind", 0xde1, 61)], texture_events
    assert viewport.live == viewport.incoming and not viewport.writes
    discard.verify(3)
    assert depth.draws == [(True,), (False,), (False,)], depth.draws
    assert depth.changes == [(DEPTH_TEST, False)], depth.changes
    if capabilities is not None:
        capabilities.verify(3)


def test_scene_color_capabilities(image, states, watched=COLOR_FRAGMENT_CAPABILITIES):
    class SceneDrawSample(Sample):
        def copy_texture(self, *_):
            caller, = self.get("Q", self.read(UC_X86_REG_RSP))
            if caller == 0x9103:
                super().copy_texture()

    scene_calls = {0x9103: "scene_source", 0x9127: "scene_source", 0x91d0: "scene_effect"}
    for mode, texture in ((0, 77), (0, 0), (1, 77)):
        sample = SceneDrawSample(image)
        sample.put("B", sample.stack + 0x1a8 + 0x260, 1)
        sample.put("Q", 0x4a4e80, sample.base + 0xc800)
        sample.put("I", sample.base + 0xc810, 73)
        sample.put("Q", sample.base + 0x688, sample.base + 0xcc00)
        # Restore the actual textured submissions while retaining the synthetic host textures and targets.
        for start, end in ((0xd1930, 0xd1a30), (0xdb790, 0xdb7dc), (0xd82d0, 0xd82e9), (0xe1400, 0xe153c)):
            sample.cpu.mem_write(start, image[start:end])
        sample.cpu.mem_write(0xd7e00, b"\xc3")
        for index, slot in enumerate((0x48d620, 0x48d600, 0x48d618)):
            entry = sample.stubs + 0x300 + 0x10 * index
            sample.put("Q", slot, entry)
            sample.cpu.mem_write(entry, b"\xc3")

        probe = CapabilityProbe(sample, watched)
        probe.begin(states)
        draws = []

        def draw(*_):
            caller, = sample.get("Q", sample.read(UC_X86_REG_RSP))
            if caller in scene_calls:
                args = tuple(sample.read(register) for register in
                             (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
                assert args == (5, 4, 0x1403, 0)
                draws.append((caller, sample.bound, probe.states))

        driver, = sample.get("Q", 0x48d618)
        sample.cpu.hook_add(UC_HOOK_CODE, draw, begin=driver, end=driver)
        sample.run(16, mode, 0, 181, 92, 1, scene_texture=texture)
        expected = [(caller, layer, states) for caller, layer in scene_calls.items()] if mode == 0 and texture else []
        assert draws == expected, (mode, texture, states, draws)
        probe.verify(0)  # The scene callsites above own the draw assertions for this scope.


def test_stage16_color_capabilities(image):
    for states in product((False, True), repeat=len(COLOR_FRAGMENT_CAPABILITIES)):
        assert test_present_blend(image, fragment_state=states) == 13
        for scissor_enabled in (False, True):
            test_main_hud_scissor(image, scissor_enabled, fragment_state=states)
        test_scene_color_capabilities(image, states)

    for states in product((False, True), repeat=3):
        test_present_blend(image, fragment_state=states, watched=(DEPTH_TEST, CULL_FACE, STENCIL_TEST))
    for states in product((False, True), repeat=2):
        test_scene_color_capabilities(image, states, watched=(DEPTH_TEST, CULL_FACE))


def test_rows_merge_raster(image):
    opcode, target = struct.unpack_from("<Bi", image, 0x8dd6)
    assert opcode == 0xe8 and 0x8dd6 + 5 + target == 0xd1b10
    sample = Sample(image)
    context = sample.stack + 0x1a8
    source = sample.targets + 0x60
    driver = sample.stubs + 0x450
    end = sample.stubs + 0x460
    sample.put("Q", 0x48d5f8, driver)
    sample.put("3i", source + 0x20, 64, 64, 0)
    sample.put("I", context + 0x214, 4)
    sample.bound = "combined"
    for entry in (driver, 0xdb7e0, 0x1c810, 0xd3320):
        sample.cpu.mem_write(entry, b"\xc3")

    def capability(cpu, *_):
        name = cpu.reg_read(UC_X86_REG_RDX)
        if name in (DEPTH_TEST, CULL_FACE, STENCIL_TEST):
            events.append((name, cpu.reg_read(UC_X86_REG_R8) & 0xff))

    def depth_mask(cpu, *_):
        events.append(("write", cpu.reg_read(UC_X86_REG_RCX) & 0xff))

    def submit(*_):
        events.append(("draw", sample.get("B", context + 0x1a0)[0]))

    for entry, observer in ((0xe1400, capability), (driver, depth_mask), (0xdb7e0, submit)):
        sample.cpu.hook_add(UC_HOOK_CODE, observer, begin=entry, end=entry)
    for write in (0, 1):
        events, sample.trace = [], []
        sample.put("B", context + 0x1a0, write)
        sample.put("Q", sample.stack, end)
        for register, value in ((UC_X86_REG_RSI, context), (UC_X86_REG_RDI, source), (UC_X86_REG_RSP, sample.stack)):
            sample.write(register, value)
        sample.cpu.emu_start(0xd1cf5, 0xd1e04, count=1000)
        assert sample.read(UC_X86_REG_RIP) == 0xd1e04
        # This replay seeded the function body registers and did not execute its prologue.
        sample.cpu.emu_start(0xd1e18, end, count=80)
        assert sample.read(UC_X86_REG_RIP) == end
        expected = [(DEPTH_TEST, 0)]
        if write:
            expected.append(("write", 0))
        expected.extend((("draw", 0), ("write", 1)))
        assert events == expected, (write, events)


def test_rectangle_vertex_initialization(image, version):
    sample = VertexInitReplay(image)
    sample.put("Q", 0x465210, sample.heap)
    sample.put("i", sample.heap, version)
    host_bindings = {0x85b5: 31, 0x8894: 32, 0x8895: 33}

    def get_integer():
        key = sample.reg(UC_X86_REG_RCX)
        sample.calls.append(("query", key))
        sample.put("I", sample.reg(UC_X86_REG_RDX), host_bindings[key])

    for index, (slot, callback) in enumerate((
        (0x48d658, get_integer),
        (0x48d628, lambda: sample.record("enable client array", UC_X86_REG_RCX)),
        (0x48d608, lambda: sample.record("disable client array", UC_X86_REG_RCX)),
        (sample.context + 0x58, lambda: sample.record("divisor", UC_X86_REG_RCX, UC_X86_REG_RDX)),
    )):
        address = sample.exit + 0x400 + index * 0x10
        sample.put("Q", slot, address)
        sample.stub(address, lambda *_, fn=callback: fn())

    client_arrays = (0x8074, 0x8078, 0x8076) if version <= 36 else ()
    expected = [("query", key) for key in host_bindings]
    expected.extend(("enable client array", array) for array in client_arrays)
    assert sample.run(0xd8385, 0xd8422) == expected, sample.calls

    sample.calls.clear()
    sample.run(0xd8422, 0xd85c6)
    shared_index, = sample.get("I", sample.objects + 4)
    assert sample.calls[-3:] == [("generate buffer", shared_index), ("bind buffer", 0x8893, shared_index),
                                 ("upload", 0x8893, 8, 0x88e4)]
    assert sample.get("4H", sample.frame + 0x178) == (0, 1, 3, 2)

    vertex_uploads = []
    upload, = sample.get("Q", sample.context + 0x10)

    def record_quad(*_):
        if sample.reg(UC_X86_REG_RDX) == 64:
            vertex_uploads.append(sample.get("16f", sample.reg(UC_X86_REG_R8)))

    sample.cpu.hook_add(UC_HOOK_CODE, record_quad, begin=upload, end=upload)

    def quad(vao, vertices):
        return [("generate VAO", vao), ("bind VAO", vao), ("generate buffer", vertices),
                ("bind buffer", 0x8892, vertices), ("upload", 0x8892, 64, 0x88e4),
                ("enable attribute", 0), ("attribute", 0, 2, 0x1406, 0, 16, 0),
                ("enable attribute", 1), ("attribute", 1, 2, 0x1406, 0, 16, 8)]

    bind_indices = ("bind buffer", 0x8893, shared_index)
    for start, end, layout_slot, vao, vertices in ((0xd85c6, 0xd8751, 0x10, 103, 104),
                                                   (0xd8751, 0xd88dc, 0x18, 105, 106)):
        sample.calls.clear()
        assert sample.run(start, end) == [*quad(vao, vertices), bind_indices], (hex(start), sample.calls)
        assert sample.get("2I", sample.objects + layout_slot - 4) == (vertices, vao)
    assert vertex_uploads == [
        (-1, 1, 0, 0, 1, 1, 1, 0, 1, -1, 1, 1, -1, -1, 0, 1),
        (-1, 1, 0, 1, 1, 1, 1, 1, 1, -1, 1, 0, -1, -1, 0, 0),
    ]

    sample.calls.clear()
    expected = quad(107, 108) + [("generate buffer", 109), ("bind buffer", 0x8892, 109),
                                ("upload", 0x8892, 128 * 124, 0x88e8)]
    components = (4, 4, 4, 4, 2, 4, 4, 4, 1)
    offsets = (0, 16, 32, 48, 64, 72, 88, 104, 120)
    for index, (size, offset) in enumerate(zip(components, offsets, strict=True), 2):
        expected.extend((("enable attribute", index), ("attribute", index, size, 0x1406, 0, 124, offset),
                         ("divisor", index, 1)))
    expected.append(bind_indices)
    assert sample.run(0xda7c1, 0xdac9b, max_instructions=1000) == expected, sample.calls
    assert sample.get("3I", sample.objects + 0x8c) == (108, 107, 109)

    sample.calls.clear()
    sample.run(0xd9d89, 0xd9da6)  # Reload the saved host bindings from the initialization frame.
    expected = [("bind VAO", 31), ("bind buffer", 0x8892, 32), ("bind buffer", 0x8893, 33)]
    expected.extend(("disable client array", array) for array in client_arrays)
    assert sample.run(0xdac9b, 0xdacf4) == expected, sample.calls


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    test_retry(args.dll)
    for image in args.images:
        data = image.read_bytes()
        sample, client = Sample(data), Client(args.dll)
        count = 0
        for count, inputs in enumerate(cases(), 1):
            expected, actual = sample.run(*inputs), client.run(*inputs)
            assert expected == actual, (image, count, inputs, expected, actual)
        print(f"{image}: {count} matching HUD frame schedules")
        test_display_cache(Sample(data), Client(args.dll))
        print(f"{image}: ten monitor cache traces matched")
        test_monitor_lookup_failure(Sample(data), Client(args.dll))
        print(f"{image}: five window/monitor lookup frames matched and public zero keeps the cache")
        test_scene(Sample(data))
        test_scene_gl_blend(data)
        print(f"{image}: seven scene effect traces and three scene blend traces matched")
        test_scene_stencil_handoff(data)
        print(f"{image}: sixteen scene, warm and small-frame stencil traces matched")
        test_scene_texture_bounds(data)
        print(f"{image}: sixteen signed scene texture, binding error and skipped scene traces matched")
        test_warm_frame_blend(data)
        print(f"{image}: eight warm frames matched GL blend requests and the terminal cache")
        print(f"{image}: {test_present_blend(data)} native presentation draws matched")
        test_stage16_viewport(data)
        test_stage16_filter_viewport(data)
        test_stage16_viewport_return(image)
        print(f"{image}: HUD viewports matched through drawing, native frame return and the exchange tail jump")
        for version in (36, 37):
            test_present_alpha(data, version)
            test_rectangle_vertex_initialization(data, version)
        print(f"{image}: eight glyph-alpha presentation cases matched")
        print(f"{image}: three cold HUD vertex layouts and host binding restoration matched at both version gates")
        for enabled in (False, True):
            test_main_hud_scissor(data, enabled)
        print(f"{image}: main HUD inherited scissor and composited its mask with the unit-4 texture binding")
        test_stage16_color_capabilities(data)
        test_rows_merge_raster(data)
        print(f"{image}: logic op and both sample alpha capabilities inherited across HUD presentation, row and scene draws")
        print(f"{image}: row depth-write handoff, cached presentation and scene depth/cull states matched")


if __name__ == "__main__":
    main()
