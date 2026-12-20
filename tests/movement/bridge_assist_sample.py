"""Replay module #13 stage 1 against both original memory captures."""

import argparse
import sys
from dataclasses import dataclass, replace
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_MXCSR, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


FLOAT_MAX = float.fromhex("0x1.fffffep+127")
DOUBLE_MAX = float.fromhex("0x1.fffffffffffffp+1023")
VIRTUAL_KEYS = {42: 0xa0, 54: 0xa1, 57: 0x20, 157: 0xa3, 197: 0x13, 1001: 0x7c}
EXTENDED_SCANS = {157: 0xe01d, 197: 0xe11d, 1001: 0}
BLOCK_KEYS = (0, 0x5f0e1ebb33324a17, 0xc25d1cdb18a7beee, 0x1234)
SUPPRESSED_ITEM_IDS = {15: 0x105, 54: 0x3d4}
MISSING, AIR, EMPTY, SOLID = range(4)
OTHER_HAND, BLOCK_HAND, SUPPRESS_OFFHAND, NO_STACK = range(4)


def int32(value):
    return struct.unpack("<i", struct.pack("<I", value & 0xffffffff))[0]


@dataclass(frozen=True)
class Step:
    name: str
    reset: bool = False
    operation: int = 0
    references: int = 7
    interactive: bool = True
    mode: int = 1
    require_physical: bool = False
    require_ground: bool = False
    delay: int = 0
    edge: float = 0.0
    physical: int = 1
    key: int = 42
    ground: bool = True
    pitch: float = 70.0
    main_hand: int = BLOCK_HAND
    offhand_block: bool = False
    binding: bool = False
    movement: int = 0
    sneaking: bool = False
    speed: float = 0.1
    yaw: float = 0.0
    position: tuple[float, float, float] = (0.5, 65.0, 0.5)
    velocity: tuple[float, float] = (0.0, 0.0)
    bounds_min_y: float = 65.0
    default_block: int = AIR
    blocks: tuple[tuple[int, int, int, int], ...] = ()
    cold: bool = True
    draws: int | None = None

    def native_line(self):
        fields = [
            int(self.reset), self.operation, self.references, int(self.interactive), self.mode,
            int(self.require_physical), int(self.require_ground), self.delay, self.edge, self.physical,
            self.key, int(self.ground), self.pitch, self.main_hand, int(self.offhand_block),
            int(self.binding), self.movement, int(self.sneaking), self.speed, self.yaw,
            *self.position, *self.velocity, self.bounds_min_y, self.default_block, len(self.blocks),
        ]
        for block in self.blocks:
            fields.extend(block)
        return " ".join(map(str, fields))


class Module13Sample(Sample):
    module = Sample.heap
    references = Sample.context + 0x200
    wrappers = Sample.heap + 0x2000
    player, world, settings, inventory, main, offhand, main_item, offhand_item, bounds, block = range(
        wrappers, wrappers + 10 * 0x600, 0x600)
    bridges = Sample.heap + 0x6000
    (player_bridge, world_bridge, settings_bridge, inventory_bridge, stack_bridge, item_bridge,
     bounds_bridge, block_bridge, window_bridge, reference_slots) = range(bridges, bridges + 10 * 0x400, 0x400)
    owners = Sample.heap + 0x9000
    block_owner = owners + 0xc0
    owner_slots = owners + 0x200
    body = {0: 0x78770, 1: 0x78890, 2: 0x79c30}

    def __init__(self, image, seed, indirect):
        super().__init__(image)
        self.seed = seed
        self.indirect = indirect
        self.set(UC_X86_REG_MXCSR, 0x1f80)
        self.capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        self.put("Q", 0x465210, 0x49e208)
        self.revision, = self.get("i", 0x49e208)
        route_token, route_flag = self.get("IB", 0x49e210)
        self.window_route = route_token == 0x473aecb8 and route_flag == 0
        assert (self.revision, self.window_route) in ((15, False), (54, True))
        vtable = self.get("Q", 0x4678f8)[0] - self.capture_base + 0x10
        for offset, operation in ((0x38, 0), (0x30, 2)):
            assert self.get("Q", vtable + offset)[0] - self.capture_base == self.body[operation]

        for index, offset in enumerate((0x18, 0x10, 0x28, 0x08)):
            self.put("Q", self.context + offset, self.references + 8 * index)
        self.put("Q", self.references + 0x18, self.window)
        self.put("Q", self.window, self.window_bridge)
        self.put("2Q", 0x4a4ec0, 0x1111, 0x2222)

        self.next_stub = self.exit + 0x500
        self.bind(self.reference_slots + 0x20, self.read_reference)
        self.bind(0x48d9b8, self.key_state)
        self.bind(0x48d990, self.window_proc)
        self.bind(0x48da18, self.map_virtual_key)
        self.put("Q", self.block_owner, self.owner_slots)
        self.bind(self.owner_slots + 0x10, self.destroy_block_owner)
        self.bind(self.owner_slots + 0x20, self.free_block_owner)
        assert self.get("Q", 0x48cd48)[0] - self.capture_base == 0x42c790
        self.put("Q", 0x48cd48, 0x42c790)

        wrappers = (
            (self.player, self.player_bridge), (self.world, self.world_bridge),
            (self.settings, self.settings_bridge), (self.inventory, self.inventory_bridge),
            (self.main, self.stack_bridge), (self.offhand, self.stack_bridge),
            (self.main_item, self.item_bridge), (self.offhand_item, self.item_bridge),
            (self.bounds, self.bounds_bridge), (self.block, self.block_bridge),
        )
        self.wrapper_handles = {}
        self.reference_handles = {}
        for index, (wrapper, bridge) in enumerate(wrappers, 1):
            reference = wrapper + 0x500
            handle = index + 0x40 if indirect else index
            self.put("3Q", wrapper, bridge, index, reference)
            self.put("B", wrapper + 0x20, indirect)
            self.put("2Q", reference, self.reference_slots, handle)
            self.wrapper_handles[wrapper] = handle
            self.reference_handles[reference] = handle

        for bridge, offset, callback in (
            (self.window_bridge, 0x30, self.refresh_window),
            (self.settings_bridge, 0x50, self.read_key),
            (self.settings_bridge, 0x58, self.write_binding),
            (self.settings_bridge, 0x68, self.read_binding),
            (self.player_bridge, 0x60, self.read_inventory),
            (self.player_bridge, 0x68, self.read_offhand),
            (self.player_bridge, 0x70, self.read_bounds),
            (self.player_bridge, 0x130, self.read_sneaking),
            (self.player_bridge, 0x140, self.read_ground),
            (self.player_bridge, 0x190, self.read_speed),
            (self.player_bridge, 0x258, self.read_velocity_x),
            (self.player_bridge, 0x268, self.read_velocity_z),
            (self.player_bridge, 0x2c8, self.read_x),
            (self.player_bridge, 0x2d8, self.read_y),
            (self.player_bridge, 0x2e8, self.read_z),
            (self.player_bridge, 0x318, self.read_yaw),
            (self.player_bridge, 0x328, self.read_pitch),
            (self.inventory_bridge, 0x18, self.read_inventory_slot),
            (self.inventory_bridge, 0x58, self.read_selected_slot),
            (self.stack_bridge, 0x10, self.read_item),
            (self.item_bridge, 0x10, self.read_item_id),
            (self.item_bridge, 0x80, self.read_is_block),
            (self.bounds_bridge, 0x58, self.read_min_y),
            (self.world_bridge, 0x80, self.read_block),
            (self.block_bridge, 0x10, self.read_block_id),
            (self.block_bridge, 0x18, self.read_block_key),
        ):
            self.put("Q", bridge, bridge + 8)
            self.bind(bridge + 8 + offset, callback)

        self.reset()
        rng_vtable, = self.get("Q", self.module + 0xc8)
        assert rng_vtable == 0x467628
        for offset, entry in ((0, 0x493c0), (0x10, 0x49570)):
            assert self.get("Q", rng_vtable + offset)[0] - self.capture_base == entry
            self.put("Q", rng_vtable + offset, entry)
        self.cpu.hook_add(UC_HOOK_CODE, self.check_random, begin=0x49570, end=0x49570)

    def bind(self, slot, callback):
        self.put("Q", slot, self.next_stub)
        self.stub(self.next_stub, callback)
        self.next_stub += 0x10

    def args(self):
        return tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))

    def result(self, value):
        self.set(UC_X86_REG_RAX, value & 0xffffffffffffffff)

    def double_result(self, value):
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", value))[0])

    def read_reference(self, *_):
        reference = self.args()[0]
        assert self.indirect and reference in self.reference_handles
        self.result(self.reference_handles[reference])

    def assert_read(self, wrapper):
        bridge, handle, *rest = self.args()
        assert (bridge, handle) == (self.get("Q", wrapper)[0], self.wrapper_handles[wrapper])
        return rest

    def assert_pointer_read(self, wrapper):
        output, bridge, handle, argument = self.args()
        assert (bridge, handle) == (self.get("Q", wrapper)[0], self.wrapper_handles[wrapper])
        assert self.stack - 0x1000 <= output < self.stack and output % 8 == 0
        return output, int32(argument)

    def pointer_result(self, output, target, owner_offset):
        owner = self.owners + owner_offset
        # A stored wrapper owns one reference. A block query returns a temporary owner.
        self.put("i", owner + 8, 0)
        self.put("2Q", output, target, owner if target else 0)
        self.result(output)

    def destroy_block_owner(self, *_):
        assert self.args()[0] == self.block_owner and self.get("i", self.block_owner + 8) == (-1,)
        self.destroyed_blocks += 1

    def free_block_owner(self, *_):
        assert self.args()[0] == self.block_owner and self.get("i", self.block_owner + 8) == (-1,)
        self.freed_blocks += 1

    def key_state(self, *_):
        assert int32(self.args()[0]) == VIRTUAL_KEYS[self.step.key]
        self.host_calls.append("physical")
        self.result(self.step.physical)

    def map_virtual_key(self, *_):
        key, mode = map(int32, self.args()[:2])
        if mode == 3:
            assert key == self.step.key and key in (1000, 1001)
            self.result(VIRTUAL_KEYS.get(key, 0))
            return
        assert self.window_route
        assert (key, mode) == (VIRTUAL_KEYS[self.step.key], 4)
        self.result(EXTENDED_SCANS.get(self.step.key, self.step.key))

    def window_proc(self, *_):
        procedure, window, message, key = self.args()
        assert self.window_route and (procedure, window, key) == (0x2222, 0x1111, 0)
        assert message in (0x100, 0x101)
        down = int(message == 0x100)
        payload, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        scan = EXTENDED_SCANS.get(self.step.key, self.step.key)
        expected = int32((scan << 16) | 1) | (0 if down else 0xc0000000)
        assert payload == expected & 0xffffffffffffffff
        self.events.extend(("key", down))
        self.host_calls.append("window")

    def refresh_window(self, *_):
        assert self.window_route and self.args()[0] == self.window_bridge
        self.host_calls.append("refresh")

    def read_key(self, *_):
        slot, _ = self.assert_read(self.settings)
        assert int32(slot) == 7
        self.host_calls.append("key-id")
        self.result(self.step.key)

    def write_binding(self, *_):
        slot, down = self.assert_read(self.settings)
        assert not self.window_route and int32(slot) == 7 and int32(down) in (0, 1)
        self.events.extend(("key", int32(down)))
        self.host_calls.append("write-binding")

    def read_binding(self, *_):
        slot, _ = self.assert_read(self.settings)
        slot = int32(slot)
        assert slot in (2, 3, 4, 5, 7)
        self.host_calls.append(f"binding-{slot}")
        self.result(self.step.binding if slot == 7 else bool(self.step.movement & (1 << (slot - 2))))

    def read_inventory(self, *_):
        output, _ = self.assert_pointer_read(self.player)
        self.host_calls.append("inventory")
        self.pointer_result(output, self.inventory, 0x00)

    def read_selected_slot(self, *_):
        self.assert_read(self.inventory)
        self.host_calls.append("selected-slot")
        self.result(2)

    def read_inventory_slot(self, *_):
        output, index = self.assert_pointer_read(self.inventory)
        assert index == 2
        self.host_calls.append("main-stack")
        target = 0 if self.step.main_hand == NO_STACK else self.main
        self.pointer_result(output, target, 0x20)

    def read_offhand(self, *_):
        output, _ = self.assert_pointer_read(self.player)
        self.host_calls.append("offhand-stack")
        self.pointer_result(output, self.offhand, 0x40)

    def read_item(self, *_):
        handle = self.args()[2]
        assert handle in (self.wrapper_handles[self.main], self.wrapper_handles[self.offhand])
        main = handle == self.wrapper_handles[self.main]
        output, _ = self.assert_pointer_read(self.main if main else self.offhand)
        self.host_calls.append("main-item" if main else "offhand-item")
        self.pointer_result(output, self.main_item if main else self.offhand_item, 0x60 if main else 0x80)

    def read_item_id(self, *_):
        self.assert_read(self.main_item)
        self.host_calls.append("main-id")
        self.result(SUPPRESSED_ITEM_IDS[self.revision] if self.step.main_hand == SUPPRESS_OFFHAND else 1)

    def read_is_block(self, *_):
        handle = self.args()[1]
        assert handle in (self.wrapper_handles[self.main_item], self.wrapper_handles[self.offhand_item])
        main = handle == self.wrapper_handles[self.main_item]
        self.assert_read(self.main_item if main else self.offhand_item)
        self.host_calls.append("main-is-block" if main else "offhand-is-block")
        self.result(self.step.main_hand == BLOCK_HAND if main else self.step.offhand_block)

    def read_player_field(self, name, value, result):
        self.assert_read(self.player)
        self.host_calls.append(name)
        result(value)

    def read_sneaking(self, *_):
        self.read_player_field("sneaking", self.step.sneaking, self.result)

    def read_ground(self, *_):
        self.read_player_field("ground", self.step.ground, self.result)

    def read_speed(self, *_):
        self.read_player_field("speed", self.step.speed, self.float_result)

    def read_yaw(self, *_):
        self.read_player_field("yaw", self.step.yaw, self.float_result)

    def read_pitch(self, *_):
        self.read_player_field("pitch", self.step.pitch, self.float_result)

    def read_x(self, *_):
        self.read_player_field("x", self.step.position[0], self.double_result)

    def read_y(self, *_):
        self.read_player_field("y", self.step.position[1], self.double_result)

    def read_z(self, *_):
        self.read_player_field("z", self.step.position[2], self.double_result)

    def read_velocity_x(self, *_):
        self.read_player_field("vx", self.step.velocity[0], self.double_result)

    def read_velocity_z(self, *_):
        self.read_player_field("vz", self.step.velocity[1], self.double_result)

    def read_bounds(self, *_):
        output, _ = self.assert_pointer_read(self.player)
        self.host_calls.append("bounds")
        self.pointer_result(output, self.bounds, 0xa0)

    def read_min_y(self, *_):
        self.assert_read(self.bounds)
        self.host_calls.append("min-y")
        self.double_result(self.step.bounds_min_y)

    def read_block(self, *_):
        output, x = self.assert_pointer_read(self.world)
        y, z = self.get("i4xi", self.reg(UC_X86_REG_RSP) + 0x28)
        self.events.extend(("block", x, y, z))
        self.material = self.blocks.get((x, y, z), self.step.default_block)
        self.present_blocks += int(self.material != MISSING)
        if self.step.cold:
            self.put("i", self.block + 0x28, -1)
            self.put("Q", self.block + 0x30, 0xffffffffffffffff)
            self.put("B", self.block + 0x3c, 0xff)
        else:
            self.put("B", self.block + 0x3c, self.material in (AIR, EMPTY))
        self.pointer_result(output, self.block if self.material else 0, 0xc0)

    def read_block_id(self, *_):
        self.assert_read(self.block)
        assert self.revision == 15 and self.material in (AIR, EMPTY, SOLID)
        self.host_calls.append("block-id")
        self.result(1 if self.material == SOLID else 0)

    def read_block_key(self, *_):
        self.assert_read(self.block)
        assert self.revision == 54 and self.material in (AIR, EMPTY, SOLID)
        self.host_calls.append("block-key")
        self.result(BLOCK_KEYS[self.material])

    def check_random(self, *_):
        assert self.args()[0] == self.module + 0xc8
        self.host_calls.append("random")

    def reset(self):
        # Seed the numeric constructor tail with deterministic entropy.
        self.put("I", self.module + 0xd8, self.seed)
        for register, value in ((UC_X86_REG_RAX, self.seed), (UC_X86_REG_RCX, 1),
                                (UC_X86_REG_RDX, 0x38), (UC_X86_REG_RSI, self.module)):
            self.set(register, value)
        self.cpu.emu_start(0x42a40, 0x42ae7, count=10000)
        assert self.reg(UC_X86_REG_RIP) == 0x42ae7

    def prepare(self, step):
        self.step = step
        self.events = []
        self.host_calls = []
        self.present_blocks = 0
        self.destroyed_blocks = 0
        self.freed_blocks = 0
        self.blocks = {(x, y, z): material for x, y, z, material in step.blocks}
        self.put("B", self.context + 0x64, step.interactive)
        for index, wrapper in enumerate((self.player, self.world, self.settings)):
            self.put("Q", self.references + 8 * index, wrapper if step.references & (1 << index) else 0)
        self.put("i2B2xif", self.config + 0x16c, step.mode, step.require_physical,
                 step.require_ground, step.delay, step.edge)
        self.put("i", self.settings + 0x40, -1 if step.cold else step.key)
        self.put("4BxB", self.settings + 0x226, *[0xff if step.cold else bool(step.movement & (1 << k))
                                                  for k in range(4)], 0xff if step.cold else step.binding)
        self.put("B", self.player + 0x195, 0xff if step.cold else step.ground)
        self.put("B", self.player + 0x18b, 0xff if step.cold else step.sneaking)
        self.put("B", self.player + 0x192, 0xff if step.cold else
                 step.main_hand == BLOCK_HAND or step.main_hand != SUPPRESS_OFFHAND and step.offhand_block)
        self.put("6Q", self.player + 0x28, 0, 0, 0, 0, 0, 0)
        if not step.cold:
            self.put("Q", self.player + 0x48, self.bounds)
        self.put("2Q", self.inventory + 0x28, 0, 0)
        self.put("2Q", self.inventory + 0x58, 0, 0)
        self.put("i", self.inventory + 0x478, -1)
        self.put("i", self.inventory + 0x480, 0)
        for stack in (self.main, self.offhand):
            self.put("2Q", stack + 0x28, 0, 0)
        self.put("B", self.main_item + 0x54, 0xff)
        self.put("B", self.offhand_item + 0x54, 0xff)
        self.put("i", self.main_item + 0x24, -1)
        self.put("B", self.main_item + 0x5a, 0xff)
        for offset, value in ((0xf0, step.speed), (0x11c, step.yaw), (0x124, step.pitch),
                              (0x134, step.velocity[0]), (0x13c, step.velocity[1])):
            self.put("f", self.player + offset, FLOAT_MAX if step.cold else value)
        self.put("3d", self.player + 0x140, *([DOUBLE_MAX] * 3 if step.cold else step.position))
        self.put("d", self.bounds + 0x68, DOUBLE_MAX if step.cold else step.bounds_min_y)
        if self.window_route and step.key in VIRTUAL_KEYS:
            self.put("i", 0x49e230 + (VIRTUAL_KEYS[step.key] % 128) * 4, 0x12345678)

    def run(self, step):
        if step.reset:
            self.reset()
        self.prepare(step)
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module),
                                (UC_X86_REG_RDX, self.context), (UC_X86_REG_R8, 0), (UC_X86_REG_R9, 0)):
            self.set(register, value)
        self.cpu.emu_start(self.body[step.operation], self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, (step.name, hex(self.reg(UC_X86_REG_RIP)))
        if step.draws is not None:
            assert self.host_calls.count("random") == step.draws, (step.name, self.host_calls)
        if step.cold:
            self.check_cold_reads()
        else:
            assert not set(self.host_calls) - {"physical", "random", "window", "refresh", "write-binding"}
        assert self.present_blocks == self.destroyed_blocks == self.freed_blocks
        assert self.host_calls.count("window") == self.host_calls.count("refresh")
        if step.operation == 2:
            assert self.host_calls.count("physical") == (bool(step.references & 4) and step.key in VIRTUAL_KEYS)
            if not step.interactive:
                assert not self.events
        if "key" in self.events:
            key = len(self.events) - 1 - self.events[::-1].index("key")
            down = int(self.events[key + 1])
            if self.window_route:
                index = VIRTUAL_KEYS[step.key] % 128
                assert self.get("i", 0x49e230 + index * 4) == (-1 if down else 2,)
            else:
                assert self.get("B", self.settings + 0x22b) == (down,)
        state = self.get("3B2x2BxiiI", self.module + 0xab0)
        return " ".join(map(str, (*state, *self.events, "end")))

    def check_cold_reads(self):
        calls = self.host_calls
        if "inventory" in calls:
            assert ("main-is-block" in calls) == (self.step.main_hand != NO_STACK)
            assert ("main-id" in calls) == (self.step.main_hand in (OTHER_HAND, SUPPRESS_OFFHAND))
            assert ("offhand-stack" in calls) == (self.step.main_hand in (OTHER_HAND, NO_STACK))
        if "sneaking" in calls:
            movement = self.step.movement
            keys = tuple(bool(movement & (1 << index)) for index in range(4))
            assert ("speed" in calls) == (keys[0] != keys[2] or keys[1] != keys[3])
            expected_bindings = ["binding-7", "binding-2", "binding-4", "binding-3", "binding-5"]
            assert [call for call in calls if call.startswith("binding-")] == expected_bindings
        block_type = "block-key" if self.revision == 54 else "block-id"
        assert calls.count(block_type) == self.present_blocks


def cases():
    yield Step("stationary unsupported presses", reset=True, draws=0)
    yield Step("stationary unsupported keeps press")
    yield Step("active latch bypasses pitch cutoff", pitch=0.0)
    yield Step("support releases", default_block=SOLID, draws=0)
    yield Step("support idle", default_block=SOLID)
    yield Step("missing block treated as unsupported", default_block=MISSING)
    yield Step("primary air keeps press")
    yield Step("alternate air keeps press", default_block=EMPTY)
    yield Step("inactive input clears held latch", interactive=False)
    yield Step("interactive recovery", physical=0x8001)
    yield Step("explicit reset adopts physical release", operation=1)
    yield Step("explicit reset adopts physical press", operation=1, physical=0x8000)
    yield Step("explicit deactivate clears holding latch", operation=2)
    yield Step("begin held edge before blocked disable", reset=True, mode=0, delay=5, draws=2)
    yield Step("blocked disable retains a pressed binding", operation=2, interactive=False, draws=0)
    yield Step("blocked disable rechecks a held physical binding", operation=2, interactive=False, physical=0x8000)
    yield Step("missing settings prevents disable from reading the physical key", operation=2, references=3)
    yield Step("bound key becoming invalid prevents the reset", operation=2, key=1000)
    yield Step("interactive disable can release without world or player", operation=2, references=4, draws=0)
    yield Step("blocked disable does not write a newly held physical binding", operation=2, interactive=False,
               physical=0x8000)
    yield Step("interactive disable restores a newly held physical binding", operation=2, physical=0x8000)
    yield Step("blocked disable does not release the physical binding", operation=2, interactive=False)
    yield Step("interactive disable restores unheld physical binding after recovery", operation=2)
    yield Step("held press before context loss")
    for references in (0, 3, 5, 6, 7):
        yield Step(f"reference mask {references}", references=references)
    for key in (0, 1000, 42, 54, 57):
        yield Step(f"binding scan key {key}", reset=True, key=key)
    for key in EXTENDED_SCANS:
        yield Step(f"mapped binding {key} submits its scan payload", reset=True, key=key)
        yield Step(f"mapped binding {key} stays pressed at the edge", key=key)
        yield Step(f"mapped binding {key} submits its release payload", key=key, default_block=SOLID)
    yield Step("require physical rejects low bit", reset=True, require_physical=True)
    yield Step("require physical accepts high bit", require_physical=True, physical=0x8000)
    yield Step("require ground rejects airborne", reset=True, require_ground=True, ground=False)
    yield Step("require ground accepts grounded", require_ground=True)
    yield Step("pitch cutoff includes boundary", reset=True, pitch=70.0)
    yield Step("pitch cutoff excludes below boundary", reset=True, pitch=69.99999237060547)
    yield Step("main-hand block wins", reset=True, offhand_block=True)
    yield Step("non-block restores binding after holding", main_hand=OTHER_HAND, physical=0x8000)
    yield Step("offhand block accepted", main_hand=OTHER_HAND, offhand_block=True)
    yield Step("main-hand predicate suppresses offhand", main_hand=SUPPRESS_OFFHAND, offhand_block=True)
    yield Step("no main stack falls back to offhand", main_hand=NO_STACK, offhand_block=True)
    yield Step("physical binding held without blocks", reset=True, main_hand=OTHER_HAND, physical=0x8000)
    yield Step("binding held while holding block updates latch", binding=True)
    yield Step("inactive input preserves binding latch", interactive=False)
    yield Step("non-block release uses remembered binding", main_hand=OTHER_HAND)

    yield Step("negative movement rounds across zero", reset=True, movement=1, yaw=90.0,
               position=(0.1, 65.0, 0.0), speed=0.2)
    yield Step("sneaking slows movement enough to keep the same cell", reset=True, movement=1, yaw=90.0,
               position=(0.1, 65.0, 0.0), speed=0.2, sneaking=True)
    yield Step("diagonal motion uses vector length", reset=True, movement=3, yaw=0.0,
               position=(0.84, 65.0, 0.84), speed=0.2)
    yield Step("motion addition crosses negative integer boundary", reset=True,
               position=(-0.98, 12.0, -0.95), velocity=(-0.03, -0.01), bounds_min_y=12.0)

    for edge in (-0.5, -0.0, 0.1, 0.2, 0.28, 0.35, 1.0):
        yield Step(f"fixed edge radius {edge}", reset=True, edge=edge, position=(-0.05, 22.5, -0.1),
                   bounds_min_y=22.123, default_block=MISSING)
        yield Step(f"random edge radius {edge}", reset=True, mode=0, edge=edge,
                   position=(-0.05, 22.5, -0.1), bounds_min_y=22.123, draws=1)
    for delay in (0, 1, 2, 4, -1):
        yield Step(f"press samples release delay {delay}", reset=True, mode=0, edge=0.08, delay=delay,
                   draws=1 + int(delay != 0))
        for tick in range(6):
            yield Step(f"release countdown {delay}, tick {tick}", mode=0, edge=0.08, delay=delay,
                       default_block=SOLID)
        yield Step(f"press after release {delay}", mode=0, edge=0.08, delay=delay)

    yield Step("press with support countdown pending", reset=True, mode=0, edge=0.08, delay=5, draws=2)
    yield Step("support advances the countdown", mode=0, edge=0.08, delay=5, default_block=SOLID, draws=0)
    yield Step("returning to the edge pauses the countdown", mode=0, edge=0.08, delay=5, draws=0)
    yield Step("unavailable interaction pauses the countdown", mode=0, edge=0.08, delay=5,
               interactive=False, default_block=SOLID, draws=0)
    yield Step("continued support resumes at the saved countdown", mode=0, edge=0.08, delay=5,
               default_block=SOLID, draws=0)

    for movement in (0, 1, 4, 2, 8, 5, 10, 3, 6, 9, 12, 15):
        for yaw in (-45.0, 0.0, 45.0, 90.0, 180.0, 360.0):
            yield Step(f"move mask {movement}, yaw {yaw}", reset=True, movement=movement, yaw=yaw,
                       edge=0.25, position=(-0.94, 2.3, -0.04), velocity=(0.129, -0.24),
                       bounds_min_y=-0.05, sneaking=movement % 2 == 0, default_block=MISSING)
    yield Step("support at first cell stops scan", reset=True, edge=0.28, position=(0.99, 10.2, 0.99),
               bounds_min_y=10.0, blocks=((0, 9, 0, SOLID),))
    yield Step("support at later cell stops scan", edge=0.28, position=(0.99, 10.2, 0.99),
               bounds_min_y=10.0, default_block=MISSING, blocks=((1, 9, 0, SOLID),))
    yield Step("radius retained when options change", mode=0, edge=0.02, default_block=AIR)
    yield Step("out-of-range predicted coordinates convert to integer minimum", reset=True, edge=0.1,
               position=(1e20, 1e20, 1e20))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    executable = str(args.native.resolve())
    subprocess.run([executable, "--window-cleanup"], check=True)
    steps = tuple(cases())
    for path in args.images:
        raw = path.read_bytes()
        revision, = struct.unpack_from("<i", raw, 0x49e208)
        for seed in (0, 0xdeadbeef):
            native_input = "\n".join(step.native_line() for step in steps) + "\n"
            native = subprocess.run(
                [executable], check=True, capture_output=True, text=True,
                input=f"{revision} {seed}\n" + native_input,
            )
            results = native.stdout.splitlines()
            for indirect in (False, True):
                for cold in (False, True):
                    sample = Module13Sample(raw, seed, indirect)
                    for step, actual in zip(steps, results, strict=True):
                        original = sample.run(replace(step, cold=cold))
                        assert actual == original, (path, seed, indirect, cold, step.name, actual, original)
        print(f"{path}: {len(steps)} transitions across two seeds, both reference paths and cache states")


if __name__ == "__main__":
    main()
