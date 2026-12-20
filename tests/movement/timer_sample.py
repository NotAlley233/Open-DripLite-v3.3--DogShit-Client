"""Replay module #37 timer phases against the native state machine."""

import argparse
import sys
from dataclasses import dataclass, replace
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_MXCSR, UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0,
    UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


def bits(value, precision="f"):
    return int.from_bytes(struct.pack("<" + precision, value), "little")


@dataclass(frozen=True)
class Step:
    name: str
    phase: int = 6
    reset: bool = False
    pause_key: int = 70
    movement: bool = False
    falling: bool = False
    hurt_gate: bool = False
    trail_gate: bool = False
    factor: float = 2.0
    interval: int = 0
    player: bool = True
    world: bool = True
    settings: bool = True
    time: int = 1000
    key_down: bool = False
    on_ground: bool = False
    hurt: int = 0
    trail_active: bool = False
    velocity: tuple[float, float, float] = (0.125, -0.125, 0.125)

    def native_line(self):
        fields = (int(self.reset), self.phase, self.pause_key, int(self.movement), int(self.falling),
                  int(self.hurt_gate), int(self.trail_gate), bits(self.factor), self.interval,
                  int(self.player), int(self.world), int(self.settings), self.time, int(self.key_down),
                  int(self.on_ground), self.hurt, int(self.trail_active),
                  *(bits(v, "d") for v in self.velocity))
        return " ".join(map(str, fields))


class Module37Sample(Sample):
    module = Sample.heap
    player = Sample.objects
    world = Sample.objects + 0x200
    settings = Sample.objects + 0x240
    trail = Sample.objects + 0x500
    player_bridge = Sample.vtable + 0x100
    player_slots = Sample.vtable + 0x200
    window_bridge = Sample.vtable + 0x600
    window_slots = Sample.vtable + 0x700
    ref_slots = Sample.vtable + 0xa00
    stage_id = Sample.context + 0x180

    def __init__(self, image, indirect):
        super().__init__(image)
        self.indirect = indirect
        self.set(UC_X86_REG_MXCSR, 0x1f80)
        capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        table = self.get("Q", 0x467948)[0] - capture_base + 0x10
        assert table == 0x46dea8
        self.suffix, self.refresh, self.disable, self.stage = (
            self.get("Q", table + offset)[0] - capture_base for offset in (0x18, 0x20, 0x30, 0x38)
        )
        assert (self.suffix, self.refresh, self.disable, self.stage) == (0xc2a10, 0xc32d0, 0xc2aa0, 0xc2af0)
        self.next_stub = self.exit + 0x500
        self.put("Q", 0x49ed28, self.trail)
        for offset in (0x8, 0x10, 0x18, 0x28):
            self.put("Q", self.context + offset, self.context + 0x100 + offset)
        self.put("Q", self.context + 0x108, self.window)
        for wrapper, bridge, reference in ((self.player, self.player_bridge, 1),
                                            (self.window, self.window_bridge, 2)):
            self.put("3Q", wrapper, bridge, reference, wrapper + 0x200)
            self.put("B", wrapper + 0x20, int(indirect))
            self.put("2Q", wrapper + 0x200, self.ref_slots, reference)
        self.put("Q", self.player_bridge, self.player_slots)
        self.put("Q", self.window_bridge, self.window_slots)
        self.bind(self.ref_slots + 0x20, self.read_reference)
        self.bind(self.window_slots + 0x160, self.read_factor)
        self.bind(self.window_slots + 0x168, self.write_factor)
        for axis, offset in enumerate((0x258, 0x260, 0x268)):
            self.bind(self.player_slots + offset, lambda *_, axis=axis: self.read_velocity(axis))
        self.bind(self.player_slots + 0x140, self.read_ground)
        self.bind(self.player_slots + 0x1a0, self.read_hurt)
        assert self.get("Q", 0x48d9b8) == self.get("Q", 0x10c93e0)
        self.bind(0x48d9b8, self.read_key)
        self.stub(0x4070, lambda *_: self.set(UC_X86_REG_RAX, self.strings))
        self.stub(0x523b0, self.format_suffix)
        self.cpu.hook_add(UC_HOOK_CODE, self.read_trail, begin=0xc2f33, end=0xc2f33)
        self.reset()
        self.put("B3xi", self.config + 0x398, 1, 0x1234)
        self.call(self.refresh, self.module)
        assert self.get("iB", self.module + 0x80) == (0x1234, 1)
        self.put("B3xi", self.config + 0x398, 0, -77)
        self.call(self.refresh, self.module)
        assert self.get("iB", self.module + 0x80) == (-77, 0)

    def reset(self):
        self.put("2I", self.module + 0x8c, 0, 0)
        self.put("Qf2B2xiB", self.module + 0xa8, 0, -1.0, 0, 0, 0, 0)
        self.factor = bits(1.0)

    def bind(self, slot, callback):
        address = self.next_stub
        self.next_stub += 0x10
        self.put("Q", slot, address)
        self.stub(address, callback)

    def call(self, address, rcx, rdx=0, r8=0):
        for register, value in ((UC_X86_REG_RCX, rcx), (UC_X86_REG_RDX, rdx),
                                (UC_X86_REG_R8, r8), (UC_X86_REG_RSP, self.stack)):
            self.set(register, value)
        self.put("Q", self.stack, self.exit)
        self.cpu.emu_start(address, self.exit, count=5000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def read_reference(self, *_):
        assert self.indirect
        self.set(UC_X86_REG_RAX, self.get("Q", self.reg(UC_X86_REG_RCX) + 8)[0])

    def read_factor(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.window_bridge
        self.calls.append("read")
        self.set(UC_X86_REG_XMM0, self.factor)

    def write_factor(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.window_bridge
        assert self.reg(UC_X86_REG_RDX) == 2
        self.factor = self.reg(UC_X86_REG_XMM2) & 0xffffffff
        self.calls.extend(("write", self.factor))

    def read_velocity(self, axis):
        assert self.reg(UC_X86_REG_RCX) == self.player_bridge
        assert self.reg(UC_X86_REG_RDX) == 1
        self.calls.append("xyz"[axis])
        self.set(UC_X86_REG_XMM0, bits(self.step.velocity[axis], "d"))

    def read_ground(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.player_bridge
        assert self.reg(UC_X86_REG_RDX) == 1
        self.calls.append("ground")
        self.set(UC_X86_REG_RAX, int(self.step.on_ground))

    def read_hurt(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.player_bridge
        assert self.reg(UC_X86_REG_RDX) == 1
        self.calls.append("hurt")
        self.set(UC_X86_REG_RAX, self.step.hurt & 0xffffffff)

    def read_key(self, *_):
        assert self.reg(UC_X86_REG_RCX) & 0xffffffff == self.step.pause_key & 0xffffffff
        self.calls.extend(("key", self.step.pause_key))
        self.set(UC_X86_REG_RAX, 0x8000 if self.step.key_down else 1)

    def read_trail(self, *_):
        assert self.reg(UC_X86_REG_RAX) == self.trail
        self.calls.append("trail")

    def format_suffix(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.module + 0x20
        assert self.reg(UC_X86_REG_RDX) == self.strings
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffffffffffff == self.reg(UC_X86_REG_R8)
        self.hud_factor = self.reg(UC_X86_REG_R8)

    def run(self, step):
        self.step = step
        self.calls = []
        if step.reset:
            self.reset()
        self.put("i4Bfi", self.config + 0x3a0, step.pause_key, step.movement, step.falling,
                 step.hurt_gate, step.trail_gate, step.factor, step.interval)
        self.put("Q", self.context + 0x110, self.world if step.world else 0)
        self.put("Q", self.context + 0x118, self.player if step.player else 0)
        self.put("Q", self.context + 0x128, self.settings if step.settings else 0)
        self.put("Q", self.context + 0x50, step.time)
        self.put("3I", self.player + 0x134, *([0x7f7fffff] * 3))
        self.put("B", self.player + 0x195, 0xff)
        self.put("i", self.player + 0xdc, -1)
        self.put("B", self.trail + 0xaf5, step.trail_active)
        if step.phase == 0:
            self.call(self.disable, self.module, self.context)
        else:
            self.put("I", self.stage_id, step.phase)
            self.call(self.stage, self.module, self.context, self.stage_id)
        self.call(self.suffix, self.module)
        state = self.get("QI2B2xiB", self.module + 0xa8)
        colors = self.get("2I", self.module + 0x8c)
        return " ".join(map(str, (*state, *colors, self.hud_factor, self.factor, *self.calls)))


class TimerBridgeSample(Sample):
    bridge = Sample.window
    client_slots = Sample.window + 0x200
    world_wrapper = Sample.objects
    world_bridge = Sample.objects + 0x100
    world_slots = Sample.objects + 0x300
    session = Sample.context + 0x200
    jni = Sample.context + 0x300
    jni_slots = Sample.context + 0x400
    client = 0x11
    timer = 0x22
    world = 0x33
    manager = 0x44
    timer_field = 0x51
    timer_scalar = 0x52
    world_field = 0x53
    manager_field = 0x54
    manager_method = 0x55

    bind = Module37Sample.bind
    call = Module37Sample.call

    def __init__(self, image):
        super().__init__(image)
        self.set(UC_X86_REG_MXCSR, 0x1f80)
        self.next_stub = self.exit + 0x500
        capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        self.put("Q", 0x465210, 0x49e208)
        self.modern = self.get("i", 0x49e208)[0] == 54
        self.getter, self.setter, world_setter = (
            self.get("Q", slot)[0] - capture_base for slot in (0x471d50 + 0x160,
                                                              0x471d50 + 0x168,
                                                              0x471898 + 0x90)
        )
        assert (self.getter, self.setter, world_setter) == (0x2657a0, 0x2657b0, 0x1ad930)
        self.put("2Q", self.bridge, self.client_slots, self.session)
        self.put("2Q", self.world_wrapper, self.world_bridge, self.world)
        self.put("2Q", self.world_bridge, self.world_slots, self.session)
        self.put("Q", self.session + 0x18, self.jni)
        self.put("Q", self.jni, self.jni_slots)
        self.put("Q", self.world_slots + 0x90, world_setter)
        self.bind(self.client_slots + 0x150, self.wrap_world)
        for offset, callback in ((0x2f8, self.read_object), (0x378, self.write_float),
                                 (0xb8, self.delete_local), (0x1f0, self.call_void)):
            self.bind(self.jni_slots + offset, callback)

    def args(self):
        return (self.reg(UC_X86_REG_RCX), self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8))

    def read_object(self, *_):
        jni, obj, field = self.args()
        assert jni == self.jni
        if (obj, field) == (self.client, self.timer_field):
            self.events.append("timer")
            result = self.timer if self.timer_available else 0
        else:
            assert (obj, field) == (self.world, self.manager_field)
            self.events.append("manager")
            result = self.manager if self.manager_available else 0
        self.set(UC_X86_REG_RAX, result)

    def write_float(self, *_):
        assert self.args() == (self.jni, self.timer, self.timer_scalar)
        self.events.append(("scalar", self.reg(UC_X86_REG_XMM3) & 0xffffffff))

    def delete_local(self, *_):
        jni, obj, _ = self.args()
        assert jni == self.jni and obj in (self.timer, self.manager)
        self.events.append(("delete", obj))

    def wrap_world(self, *_):
        out, bridge, obj = self.args()
        assert (bridge, obj) == (self.bridge, self.client)
        self.events.append("world")
        self.put("2Q", out, self.world_wrapper if self.world_available else 0, 0)

    def call_void(self, *_):
        assert self.args() == (self.jni, self.manager, self.manager_method)
        args, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        self.events.append(("rate", self.get("Q", args)[0]))

    def run(self, previous, factor, *, client=True, timer=True, timer_field=True, scalar=True,
            world=True, manager_field=True, manager=True, method=True):
        previous, factor = struct.unpack("<2f", struct.pack("<2f", previous, factor))
        self.events = []
        self.timer_available = timer
        self.world_available = world
        self.manager_available = manager
        self.put("Q", self.bridge + 0x120, self.timer_field if timer_field else 0)
        self.put("Q", self.bridge + 0x140, self.timer_scalar if scalar else 0)
        self.put("f", self.bridge + 0x150, previous)
        self.put("2Q", self.world_bridge + 0x218, self.manager_field if manager_field else 0,
                 self.manager_method if method else 0)
        self.set(UC_X86_REG_XMM2, bits(factor))
        self.call(self.setter, self.bridge, self.client if client else 0)
        self.call(self.getter, self.bridge)
        observed = self.reg(UC_X86_REG_XMM0) & 0xffffffff, self.events

        if previous == factor:
            assert observed == (bits(previous), []), observed
            return
        events = []
        if client and timer_field:
            events.append("timer")
            if timer:
                ticks, = struct.unpack("<f", struct.pack("<f", 20.0 * factor))
                if scalar:
                    value = 1000.0 / ticks if self.modern else factor
                    events.append(("scalar", bits(value)))
                events.append(("delete", self.timer))
                if self.modern:
                    events.append("world")
                    if world and manager_field and method:
                        events.append("manager")
                        if manager:
                            events.extend((("rate", bits(ticks, "d")), ("delete", self.manager)))
        assert observed == (bits(factor), events), observed


def steps():
    basic = Step("basic", reset=True)
    yield basic
    yield replace(basic, name="hold gates all pass", reset=False, movement=True, falling=True,
                  hurt_gate=True, hurt=1, trail_gate=True, trail_active=True)
    yield replace(basic, name="absent player", reset=False, player=False)
    yield replace(basic, name="stage six ignores other references", reset=False, world=False, settings=False)
    yield replace(basic, name="no horizontal movement", movement=True, velocity=(-0.0, -1.0, 1e-50))
    yield replace(basic, name="z movement", movement=True, velocity=(0.0, -1.0, 0.5))
    yield replace(basic, name="x movement short circuit", movement=True, velocity=(0.5, -1.0, 0.0))
    yield replace(basic, name="nan horizontal movement", movement=True, velocity=(float("nan"), 0.0, 0.0))
    yield replace(basic, name="rising", falling=True, velocity=(0.0, 0.5, 0.0))
    yield replace(basic, name="falling on ground", falling=True, on_ground=True)
    yield replace(basic, name="nan y follows falling branch", falling=True, velocity=(0.0, float("nan"), 0.0))
    yield replace(basic, name="not hurt", hurt_gate=True, trail_gate=True)
    yield replace(basic, name="hurt time nonzero but trail inactive", hurt_gate=True, hurt=-9, trail_gate=True)
    yield replace(basic, name="factor maximum", factor=5.0, interval=-1)
    yield replace(basic, name="factor past maximum", factor=5.00001)
    yield replace(basic, name="unordered factor", factor=float("nan"))

    alt = Step("before first interval", reset=True, interval=2, time=99, factor=3.5)
    yield alt
    yield replace(alt, name="first interval", reset=False, time=100)
    yield replace(alt, name="before second interval", reset=False, time=199)
    yield replace(alt, name="second interval", reset=False, time=200)
    yield replace(alt, name="wrapping time", reset=False, time=0)
    yield replace(alt, name="gated interval", reset=False, time=300, hurt_gate=True)
    yield replace(alt, name="after gate before interval", reset=False, time=99)
    yield replace(alt, name="after gate next alternation", reset=False, time=100)
    yield replace(alt, name="maximum signed interval", reset=False, interval=0x7fffffff, time=0xfffffffffffffff0)
    yield replace(alt, name="disable leaves phase state", phase=0, reset=False)

    yield replace(basic, name="set factor before pause", factor=3.25)
    pause = Step("first poll pauses", phase=3, key_down=True, pause_key=0x71)
    yield pause
    yield replace(pause, name="stage six while paused", phase=6, player=False)
    yield replace(pause, name="no pause key preserves polling and pause", pause_key=0, key_down=False)
    yield replace(pause, name="no player preserves polling and pause", player=False, key_down=False)
    for i in range(100):
        yield replace(pause, name=f"held {i}")
    for i in range(100):
        yield replace(pause, name=f"released {i}", key_down=False)
    for i in range(100):
        yield replace(pause, name=f"resume {i}")
    for i in range(100):
        yield replace(pause, name=f"world missing {i}", world=False)
    yield replace(pause, name="paused when settings present again", reset=True)
    for i in range(100):
        yield replace(pause, name=f"settings missing {i}", settings=False)
    yield replace(basic, name="absent player initializes saved factor", player=False)
    yield replace(pause, name="pause uses previous baseline")
    yield replace(pause, name="disabled while paused", phase=0)
    yield replace(basic, name="saved sentinel is also a factor", factor=-1.0)
    yield replace(pause, name="press after writing sentinel")
    for i in range(100):
        yield replace(pause, name=f"unrestorable sentinel {i}", key_down=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native", type=Path)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    cases = tuple(steps())
    native_input = "\n".join(step.native_line() for step in cases) + "\n"
    native = subprocess.run([str(args.native.resolve())], input=native_input, capture_output=True,
                            text=True, check=True).stdout.splitlines()
    assert len(native) == len(cases)
    for path in args.images:
        data = path.read_bytes()
        for indirect in (False, True):
            sample = Module37Sample(data, indirect)
            for i, (step, expected) in enumerate(zip(cases, native)):
                observed = sample.run(step)
                assert observed == expected, (path, indirect, i, step.name, observed, expected)
        bridge = TimerBridgeSample(data)
        for flags in range(256):
            c, t, tf, s, w, mf, m, fn = (bool(flags & (1 << index)) for index in range(8))
            bridge.run(1.0, 1.428571343421936, client=c, timer=t, timer_field=tf, scalar=s,
                       world=w, manager_field=mf, manager=m, method=fn)
        for previous, factor in ((1.0, 1.0), (-0.0, 0.0), (1.0, 0.001), (0.001, 1.0),
                                 (1.0, -1.0), (float("nan"), float("nan"))):
            bridge.run(previous, factor)
        print(f"{path}: {len(cases)} module 37 steps matched with each reference path, "
              "262 timer bridge cases matched")


if __name__ == "__main__":
    main()
