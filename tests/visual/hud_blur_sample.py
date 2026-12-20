"""Check resize and blur submissions by executing each original CPU path."""

import argparse
from itertools import product
from pathlib import Path
import struct

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, Uc
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RBX, UC_X86_REG_RCX,
    UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM2,
)


COLOR_FRAGMENT_CAPABILITIES = (0x0bf2, 0x809e, 0x809f)  # Logic op, sample alpha to coverage and to one.


class CapabilityProbe:
    def __init__(self, sample, capabilities):
        self.sample = sample
        self.capabilities = tuple(capabilities)
        # The scope already supplies GL stand-ins through the aliases. Observe direct IAT calls too.
        for alias, iat, enabled in ((0x48d620, 0x10c9090, True), (0x48d600, 0x10c9070, False)):
            address, = sample.get("Q", alias)
            sample.put("Q", iat, address)
            sample.cpu.hook_add(UC_HOOK_CODE, self.change, enabled, begin=address, end=address)

    def begin(self, states):
        self.incoming = tuple(states)
        self.current = dict(zip(self.capabilities, self.incoming, strict=True))
        self.changes, self.draws = [], []

    @property
    def states(self):
        return tuple(self.current[capability] for capability in self.capabilities)

    def change(self, cpu, _address, _size, enabled):
        capability = cpu.reg_read(UC_X86_REG_RCX)
        if capability in self.current:
            self.current[capability] = enabled
            self.changes.append((capability, enabled))

    def watch_draw(self, slot):
        address, = self.sample.get("Q", slot)
        self.sample.cpu.hook_add(UC_HOOK_CODE, self.record_draw, begin=address, end=address)

    def record_draw(self, *_):
        self.draws.append(self.states)

    def verify(self, count):
        assert not self.changes and self.states == self.incoming, self.changes
        assert self.draws == [self.incoming] * count, (self.incoming, count, self.draws)


class StencilProbe:
    def __init__(self, sample):
        self.sample = sample
        for slot, enabled in ((0x48d620, True), (0x48d600, False)):
            address, = sample.get("Q", slot)
            sample.cpu.hook_add(UC_HOOK_CODE, self.toggle, enabled, begin=address, end=address)
        # Trap both the renderer aliases and the corresponding OpenGL import slots.
        for index, (slot, iat) in enumerate(((0x48d6c0, 0x10c9130),  # glStencilFunc
                                            (0x48d6c8, 0x10c9138),  # glStencilMask
                                            (0x48d6d0, 0x10c9140))):  # glStencilOp
            assert sample.get("Q", slot) == sample.get("Q", iat)
            address = sample.exit + 0xd00 + index * 0x10
            sample.put("Q", slot, address)
            sample.put("Q", iat, address)
            sample.cpu.mem_write(address, b"\xc3")
            sample.cpu.hook_add(UC_HOOK_CODE, self.set_stencil, slot, begin=address, end=address)

    def begin(self, render, enabled):
        self.render = render
        self.enabled, self.changes, self.draws = enabled, [], []
        self.sample.put("I", self.render + 0x184, enabled)

    def toggle(self, cpu, _address, _size, enabled):
        if cpu.reg_read(UC_X86_REG_RCX) == 0xb90:  # GL_STENCIL_TEST
            self.enabled = enabled
            self.changes.append(("enable", enabled))

    def set_stencil(self, _cpu, _address, _size, slot):
        self.changes.append(("stencil state", slot))

    def watch_draw(self, slot):
        address, = self.sample.get("Q", slot)
        self.sample.cpu.hook_add(UC_HOOK_CODE, self.draw, begin=address, end=address)

    def draw(self, cpu, *_):
        self.draws.append((cpu.reg_read(UC_X86_REG_RCX), self.enabled))

    def verify(self, enabled, modes):
        assert not self.changes and self.enabled == enabled, self.changes
        assert self.sample.get("I", self.render + 0x184) == (enabled,)
        assert self.draws == [(mode, enabled) for mode in modes], self.draws


class Sample:
    base = 0x2000000
    context = base + 0x1000
    cache = base + 0x2000
    programs = base + 0x3000
    graphics = base + 0x4000
    functions = base + 0x5000
    original_framebuffer = 40
    source_texture = 50
    textures = (51, 52)
    stack = base + 0xB008
    exit = base + 0xF000

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.cpu.mem_map(0, (len(image) + 4095) & ~4095)
        self.cpu.mem_write(0, image)
        self.cpu.mem_map(self.base, 0x10000)
        self.put("Q", 0x4a4e70, self.functions)
        self.put("Q", 0x4a4e80, self.graphics)
        self.put("Q", 0x465210, self.base)
        self.put("I", self.base, 37)
        self.put("Q", self.cache + 0xa0, self.cache + 0x800)
        self.put("2Q", self.cache + 0x60, self.cache + 0x500, self.cache + 0x600)
        self.put("I", self.cache + 0x530, self.source_texture)
        self.put("I", self.cache + 0x630, 53)
        self.put("Q", self.programs + 0x128, self.programs + 0x800)
        self.put("Q", self.programs + 0x168, self.programs + 0xb00)
        self.put("4f", self.programs + 0xc00, 1, 1, 1, 1)
        self.put("I", self.graphics + 0x10, 1)
        self.put("QQ", self.context + 0xa0, self.context + 0x800, self.context + 0x810)
        self.put("Q", self.context + 0x800, self.context + 0x900)
        for iat_offset in (0x48d618, 0x48d5a0, 0x48d5f8):
            self.put("Q", iat_offset, self.exit + 0x10 + (iat_offset & 0xff))
        self.put("Q", self.functions + 0x60, self.exit + 0x150)

        callbacks = {
            0x30e990: lambda *_: self.write(UC_X86_REG_RAX, self.cache),
            0x30e910: lambda *_: self.write(UC_X86_REG_RAX, self.programs),
            0x30d970: self.float_uniform, 0x30d940: self.int_uniform,
            0xd7ec0: self.create_texture, 0xd7ed0: self.bind_texture,
            0xd7f70: self.allocate_texture, 0xd7f00: self.texture_parameters,
            0xd8080: self.bind_framebuffer, 0xd8120: self.attach,
            0xd8220: self.viewport, self.exit + 0x28: self.draw,
            0x30db30: None, 0x30d9f0: None, 0xd7e00: None, 0xd82d0: None, 0xd82e0: None,
            self.exit + 0x150: self.activate_texture,
            self.exit + 0xB0: None, self.exit + 0x108: None,
        }
        for address, callback in callbacks.items():
            self.cpu.mem_write(address, b"\xc3")
            if callback:
                self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def write(self, reg, value):
        self.cpu.reg_write(reg, value)

    def read(self, reg):
        return self.cpu.reg_read(reg)

    def stack_args(self, fmt):
        return self.get(fmt, self.read(UC_X86_REG_RSP) + 0x28)

    def create_texture(self, *_):
        index = (self.read(UC_X86_REG_R8) - (self.graphics + 0x98)) // 4
        self.put("I", self.graphics + 0x98 + 4 * index, self.textures[index])

    def activate_texture(self, *_):
        self.active_unit = self.read(UC_X86_REG_RCX)
        self.texture_activations.append(self.active_unit)

    def bind_texture(self, *_):
        assert self.read(UC_X86_REG_RDX) == 0xde1
        self.texture = self.read(UC_X86_REG_R8)

    def allocate_texture(self, *_):
        assert self.read(UC_X86_REG_R9) == 0x881a
        width, height, border, pixel_format, pixel_type, pointer = self.stack_args("I4x" * 5 + "Q")
        assert (border, pixel_format, pixel_type, pointer) == (0, 0x1908, 0x1406, 0)
        self.allocations.append((self.texture, width, height))

    def texture_parameters(self, *_):
        assert (self.read(UC_X86_REG_RDX), self.read(UC_X86_REG_R8), self.read(UC_X86_REG_R9),
                self.stack_args("I")[0]) == (0x2601, 0x2601, 0x812f, 0x812f)
        self.params.append(self.texture)

    def bind_framebuffer(self, *_):
        assert self.read(UC_X86_REG_RDX) == 0x8d40
        self.framebuffer = self.read(UC_X86_REG_R8)
        self.bindings.append(self.framebuffer)

    def attach(self, *_):
        assert self.framebuffer == self.work_framebuffer
        assert self.read(UC_X86_REG_RDX) == 0x8ce0
        assert self.read(UC_X86_REG_R9) == 0
        self.attachment = self.read(UC_X86_REG_R8)
        self.attachments.append(self.attachment)

    def viewport(self, *_):
        assert self.read(UC_X86_REG_RDX) == self.read(UC_X86_REG_R8) == 0
        self.area = (self.read(UC_X86_REG_R9), self.stack_args("I")[0])

    def int_uniform(self, *_):
        assert self.get("I", self.read(UC_X86_REG_RDX))[0] == 0xb
        self.expanded = self.read(UC_X86_REG_R8) != 0

    def float_uniform(self, *_):
        key, = self.get("I", self.read(UC_X86_REG_RDX))
        value = struct.unpack("<f", struct.pack("<I", self.read(UC_X86_REG_XMM2) & 0xffffffff))[0]
        if key == 0x19:
            self.scale = value
        else:
            assert key == 4
            self.level = int(value)

    def draw(self, *_):
        assert self.read(UC_X86_REG_RCX) == 5 and self.read(UC_X86_REG_RDX) == 4
        if self.framebuffer == self.original_framebuffer:
            destination = None
        else:
            assert self.framebuffer == self.work_framebuffer
            destination = self.attachment
        assert self.scale == self.expected_scale
        self.draw_units.append(self.active_unit)
        self.draws.append((self.expanded, self.level, self.texture, destination, self.area))

    def run(self, size, passes, scale, work_framebuffer, *, world=False, cached_viewport=None, depth_write=False):
        self.allocations, self.params, self.draws = [], [], []
        self.bindings, self.attachments = [], []
        self.texture_activations, self.draw_units = [], []
        self.active_unit = 0x84c2
        self.put("I", self.context + 0x214, self.active_unit - 0x84c0)
        self.work_framebuffer = work_framebuffer
        self.put("I", self.cache + 0x82c, work_framebuffer)
        self.framebuffer = self.original_framebuffer
        self.expected_scale = scale
        self.area = tuple(int(n * 2) + 1 for n in size)
        self.put("4I", self.context + 0xcc, *(cached_viewport or (0, 0, *self.area)))
        self.put("3I", self.context + 0x118, self.original_framebuffer, 0, 0)
        self.put("B", self.context + 0x1a0, depth_write)
        self.put("2f", self.context + 0x250, *size)
        self.put("Q", self.stack, self.exit)
        self.write(UC_X86_REG_RSP, self.stack)
        self.write(UC_X86_REG_RCX, self.context)
        if world:
            self.put("f4xQ", self.stack + 0x28, scale, self.programs + 0xc00)
            self.write(UC_X86_REG_RDX, self.cache + 0x70)
            self.write(UC_X86_REG_R8, self.cache + 0x60)
            self.write(UC_X86_REG_R9, passes)
        else:
            self.put("I", self.stack + 0x28, passes)
            self.put("f", self.stack + 0x30, scale)
            self.write(UC_X86_REG_RDX, self.source_texture)
        self.cpu.emu_start(0xdfbe0 if world else 0xe0790, self.exit, count=10000)
        assert self.read(UC_X86_REG_RIP) == self.exit
        assert self.framebuffer == self.original_framebuffer
        assert self.get("Q", self.context + 0xc0) == (0,)
        return self.allocations, self.params, self.draws


def verify(sample):
    last_texture_size = None
    last_frame_size = None
    work_framebuffer = sample.original_framebuffer
    for size, passes in (((28, 32), 0), ((28, 32), 1), ((28.75, 32.5), 2), ((29, 32), 4),
                         ((40, 21), 3), ((40, 21), 0), ((40, 21), 2), ((28, 32), 1)):
        dimensions = tuple(map(int, size))
        if dimensions != last_frame_size:
            work_framebuffer += 1
            last_frame_size = dimensions
        allocations, params, trace = sample.run(size, passes, 1.25, work_framebuffer)
        if not passes:
            assert (allocations, params, trace) == ([], [], [])
            assert not sample.bindings and not sample.attachments
            assert not sample.texture_activations
            continue
        reduced = tuple(n * 3 // 4 for n in dimensions)
        assert allocations == ([(image, *reduced) for image in sample.textures]
                               if last_texture_size != dimensions else [])
        assert params == (list(sample.textures) if last_texture_size is None else [])
        last_texture_size = dimensions
        sequence = [(True, k) for k in range(passes)]
        sequence.extend((False, k) for k in range(passes - 1, 0, -1))
        textures = [sample.textures[k % 2] for k in range(len(sequence))]
        assert sample.bindings == [work_framebuffer, sample.original_framebuffer]
        assert sample.attachments == textures
        expected = [(expanded, k, source, destination, reduced)
                    for (expanded, k), source, destination in zip(sequence, [sample.source_texture] + textures,
                                                                  textures)]
        expected.append((False, int(passes > 1), textures[-1], None, tuple(int(n * 2) + 1 for n in size)))
        assert trace == expected, (passes, trace, expected)
        assert sample.texture_activations == [0x84c4]
        assert sample.draw_units == [0x84c4] * len(expected)


def verify_shared_work(sample):
    cases = (
        # World entry, input width, cached framebuffer name, upload both work textures.
        (False, 40, 41, True), (True, 40, 41, False), (True, 41, 42, True),
        (False, 41, 42, False), (False, 40, 43, True), (True, 40, 43, False),
    )
    for index, (world, width, work, upload) in enumerate(cases):
        allocations, params, draws = sample.run((width, 32), 2, 1.25, work, world=world)
        assert allocations == ([(name, 30, 24) for name in sample.textures] if upload else [])
        assert params == (list(sample.textures) if index == 0 else [])
        assert sample.bindings == [work, sample.original_framebuffer]
        assert sample.attachments == list((sample.textures * 2)[:4 if world else 3])
        expected_levels = [(True, 0), (True, 1), (False, 1)]
        expected_levels.extend(((False, 0), (False, 0)) if world else ((False, 1),))
        assert [draw[:2] for draw in draws] == expected_levels
        assert draws[-1][3] is None


def verify_world_viewport(sample):
    # The live viewport can differ from the cached stage rectangle at entry.
    for cached in ((0, 0, 96, 64), (7, 11, 193, 129)):
        _, _, draws = sample.run((96, 64), 2, 1.0, 41, world=True, cached_viewport=cached)
        assert [draw[-1] for draw in draws] == [(72, 48)] * 4 + [cached[2:]], (cached, draws)
        assert sample.get("4I", sample.context + 0xcc) == (0, 0, *cached[2:])


class BlendSample(Sample):
    def draw(self, *args):
        super().draw(*args)
        enabled, = self.get("i", self.context + 0x174)
        factors = self.get("2I", self.context + 0x188)
        self.commands.append(("draw", self.framebuffer, enabled, *factors))


def verify_hud_blend_bridge(image):
    for call, target in ((0x8ca9, 0xaaf0), (0xab30, 0xe0790), (0x926f, 0xe0790)):
        opcode, displacement = struct.unpack_from("<Bi", image, call)
        assert opcode == 0xe8 and call + 5 + displacement == target

    sample = BlendSample(image)
    sample.commands = []
    sample.cpu.mem_write(0xd82d0, image[0xd82d0:0xd82e9])

    def record(operation):
        args = (sample.read(UC_X86_REG_RCX),)
        if operation == "factors":
            args += (sample.read(UC_X86_REG_RDX),)
        sample.commands.append((operation, *args))

    slots = ((0x48d620, "enable"), (0x48d600, "disable"), (0x48d5a0, "factors"))
    for index, (slot, operation) in enumerate(slots):
        callback = sample.exit + 0x300 + index * 0x10
        sample.put("Q", slot, callback)
        sample.cpu.mem_write(callback, b"\xc3")
        sample.cpu.hook_add(UC_HOOK_CODE, lambda *_, op=operation: record(op), begin=callback, end=callback)

    sample.put("i", sample.context + 0x174, 1)
    sample.put("2I", sample.context + 0x188, 0x302, 0x303)
    work = 77
    sample.run((40, 30), 2, 1.25, work)
    expected = [("disable", 0xbe2)] + [("draw", work, 0, 0x302, 0x303)] * 3
    expected += [("enable", 0xbe2), ("factors", 1, 0x303), ("draw", sample.original_framebuffer, 1, 1, 0x303)]
    assert sample.commands == expected, sample.commands


def verify_world_scissor_bridge(image, enabled):
    for call, entry in ((0x7b4a, 0xdfbe0), (0x87a22, 0xdfbe0), (0xadc90, 0xd2500),
                        (0xae0fd, 0xd2500), (0xae200, 0xd2500), (0x87697, 0xd2500), (0x878a9, 0xd2500)):
        opcode, displacement = struct.unpack_from("<Bi", image, call)
        assert opcode == 0xe8 and call + 5 + displacement == entry
    sample = Sample(image)
    sample.put("i", sample.base, *sample.get("i", 0x49e208))
    sample.cpu.mem_write(0xd82d0, image[0xd82d0:0xd82e9])
    for offset in (0x174, 0x178, 0x17c, 0x168, 0x16c):
        sample.put("I", sample.context + offset, 1)

    incoming = (enabled, (7, 9, 29, 31))
    scissor = incoming
    changes, draws = [], []

    def record(operation):
        nonlocal scissor
        if operation is None:
            box = tuple(sample.read(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
            scissor = (scissor[0], box)
        elif sample.read(UC_X86_REG_RCX) == 0xc11:
            scissor = (operation, scissor[1])
        else:
            return
        changes.append(scissor)

    slots = ((0x48d620, True), (0x48d600, False), (0x48d6b0, None))
    for index, (slot, operation) in enumerate(slots):
        address = sample.exit + 0x300 + index * 0x10
        sample.put("Q", slot, address)
        sample.cpu.mem_write(address, b"\xc3")
        sample.cpu.hook_add(UC_HOOK_CODE, lambda *_, op=operation: record(op), begin=address, end=address)
    driver_draw = sample.exit + 0x28
    sample.cpu.hook_add(UC_HOOK_CODE, lambda *_: draws.append((sample.framebuffer, scissor)),
                        begin=driver_draw, end=driver_draw)
    work = 77
    sample.run((96, 64), 2, 1.0, work, world=True)
    assert draws == [(work, incoming)] * 4 + [(sample.original_framebuffer, incoming)]

    draws.clear()
    for register, value in ((UC_X86_REG_RSP, sample.stack - 8), (UC_X86_REG_RBX, sample.context + 0x130),
                            (UC_X86_REG_RSI, sample.context), (UC_X86_REG_RDI, sample.cache + 0x500)):
        sample.write(register, value)
    sample.cpu.emu_start(0xd281e, 0xd28c6, count=1000)
    assert sample.read(UC_X86_REG_RIP) == 0xd28c6
    assert draws == [(sample.original_framebuffer, incoming)], draws
    assert not changes, changes


def verify_world_filter_stencil(image):
    opcode, displacement = struct.unpack_from("<Bi", image, 0x7b4a)
    assert opcode == 0xe8 and 0x7b4a + 5 + displacement == 0xdfbe0
    sample = Sample(image)
    sample.put("i", sample.base, *sample.get("i", 0x49e208))
    sample.cpu.mem_write(0xd82d0, image[0xd82d0:0xd82e9])
    for index, slot in enumerate((0x48d620, 0x48d600)):
        address = sample.exit + 0x300 + index * 0x10
        sample.put("Q", slot, address)
        sample.cpu.mem_write(address, b"\xc3")
    probe = StencilProbe(sample)
    probe.watch_draw(0x48d618)
    for enabled in (False, True):
        probe.begin(sample.context, enabled)
        _, _, draws = sample.run((96, 64), 2, 1.0, 77, world=True)
        probe.verify(enabled, (5,) * 5)
        assert [draw[3] for draw in draws] == [51, 52, 51, 52, None], draws


def verify_filter_capabilities(image):
    for call, entry in ((0x8ca9, 0xaaf0), (0xab30, 0xe0790), (0x926f, 0xe0790), (0x7b4a, 0xdfbe0)):
        opcode, displacement = struct.unpack_from("<Bi", image, call)
        assert opcode == 0xe8 and call + 5 + displacement == entry

    sample = Sample(image)
    sample.put("i", sample.base, *sample.get("i", 0x49e208))
    sample.cpu.mem_write(0xd82d0, image[0xd82d0:0xd82e9])
    for index, slot in enumerate((0x48d620, 0x48d600)):
        address = sample.exit + 0x300 + index * 0x10
        sample.put("Q", slot, address)
        sample.cpu.mem_write(address, b"\xc3")
    probe = CapabilityProbe(sample, COLOR_FRAGMENT_CAPABILITIES)
    probe.watch_draw(0x48d618)

    probe.begin((False,) * len(COLOR_FRAGMENT_CAPABILITIES))
    for capability in COLOR_FRAGMENT_CAPABILITIES:
        for bridge in (0xd82d0, 0xd82e0):
            sample.put("Q", sample.stack, sample.exit)
            sample.write(UC_X86_REG_RSP, sample.stack)
            sample.write(UC_X86_REG_RDX, capability)
            sample.cpu.emu_start(bridge, sample.exit, count=32)
            assert sample.read(UC_X86_REG_RIP) == sample.exit
    assert probe.changes == [(capability, enabled) for capability in COLOR_FRAGMENT_CAPABILITIES
                             for enabled in (True, False)]

    for states in product((False, True), repeat=len(COLOR_FRAGMENT_CAPABILITIES)):
        for passes, expected_draws in ((0, 0), (2, 4)):
            probe.begin(states)
            sample.run((96, 64), passes, 1.25, 41)
            probe.verify(expected_draws)
        probe.begin(states)
        _, _, draws = sample.run((96, 64), 2, 1.25, 41, world=True)
        probe.verify(5)
        assert [draw[3] for draw in draws] == [*sample.textures, *sample.textures, None], draws

    cull, depth, stencil = 0x0b44, 0x0b71, 0x0b90
    raster = CapabilityProbe(sample, (cull, depth, stencil))
    raster.watch_draw(0x48d618)
    depth_mask_changes, depth_mask_at_draw = [], []

    def record_depth_mask(cpu, *_):
        depth_mask_changes.append(cpu.reg_read(UC_X86_REG_RCX) & 0xff)

    def record_depth_mask_at_draw(*_):
        depth_mask_at_draw.append(sample.get("B", sample.context + 0x1a0)[0])

    depth_mask, = sample.get("Q", 0x48d5f8)
    draw, = sample.get("Q", 0x48d618)
    sample.cpu.hook_add(UC_HOOK_CODE, record_depth_mask, begin=depth_mask, end=depth_mask)
    sample.cpu.hook_add(UC_HOOK_CODE, record_depth_mask_at_draw, begin=draw, end=draw)
    for states in product((False, True), repeat=3):
        for depth_write in (False, True):
            for offset, enabled in zip((0x17c, 0x178, 0x184), states, strict=True):
                sample.put("i", sample.context + offset, enabled)
            raster.begin(states)
            depth_mask_changes.clear()
            depth_mask_at_draw.clear()
            sample.run((96, 64), 2, 1.25, 41, depth_write=depth_write)
            assert raster.draws == [(False, False, states[2])] * 4, raster.draws
            assert raster.changes == [(flag, False) for flag, was in zip((cull, depth), states) if was], raster.changes
            assert depth_mask_at_draw == [0] * 4, depth_mask_at_draw
            assert depth_mask_changes == ([0, 1] if depth_write else [1]), depth_mask_changes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs="+")
    for image in parser.parse_args().images:
        data = image.read_bytes()
        verify(Sample(data))
        verify_shared_work(Sample(data))
        verify_world_viewport(Sample(data))
        verify_hud_blend_bridge(data)
        for enabled in (False, True):
            verify_world_scissor_bridge(data, enabled)
        verify_world_filter_stencil(data)
        verify_filter_capabilities(data)
        print(f"{image}: blur texture reuse, resize, work framebuffer reattachment, draw sequence "
              "and six shared HUD/world calls matched; HUD filter blend and texture unit, "
              "world filter scissor and viewports matched")


if __name__ == "__main__":
    main()
