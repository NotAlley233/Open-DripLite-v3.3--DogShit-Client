"""Replay module 28 stage 1, input cleanup, and shared caches in both memory captures."""

import argparse
import sys
from dataclasses import dataclass, replace
from itertools import product
from pathlib import Path
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_MXCSR, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX,
    UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


@dataclass(frozen=True)
class Row:
    operation: int = 0
    refs: int = 7
    interactive: bool = True
    toggles: int = 7
    inventory: bool = True
    slot: int = 3
    food: bool = False
    remaining: int = 0
    right_word: int = 0x8000
    window: bool = True
    tracked: int = -1
    latched: bool = False
    stack: bool = True
    controller: bool = True
    potion: bool = False
    cold: bool = True

    def line(self, version):
        fields = (version, self.operation, self.refs, self.interactive, self.toggles, self.inventory,
                  self.slot, self.food, self.remaining, self.right_word, self.window, self.tracked, self.latched)
        return " ".join(str(int(field)) for field in fields)


class Module28Sample(Sample):
    module = Sample.heap
    host, clicker = Sample.heap + 0xa400, Sample.heap + 0xa800
    player, settings, world, client, inventory, item_stack, item = range(
        Sample.heap + 0x1000, Sample.heap + 0x4800, 0x800)
    player_bridge, client_bridge, inventory_bridge, stack_bridge, item_bridge = range(
        Sample.heap + 0x4800, Sample.heap + 0x7000, 0x800)
    player_table, client_table, misc_table = range(Sample.heap + 0x7000, Sample.heap + 0x8800, 0x800)
    jvm_context, env, env_table, reference_table, potion_ref, food_ref, food_key_ref = range(
        Sample.heap + 0x8800, Sample.heap + 0xa400, 0x400)
    handles = (41, 42, 43, 44, 45, 46, 47)
    potion_class, food_class, food_key, components, food_value, controller = range(61, 67)
    jump_delay, miss_time, controller_field, destroying, remaining, get_components, get_part = range(71, 78)
    hwnd = 0x12345678
    cursor = (-65542, 131079)

    def __init__(self, image, indirect):
        super().__init__(image)
        self.indirect = indirect
        self.controller_ref = False
        self.set(UC_X86_REG_MXCSR, 0x1f80)
        self.capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        self.capture_version, = self.get("i", 0x49e208)
        assert self.capture_version in (15, 54)
        self.put("Q", 0x465210, 0x49e208)
        for offset, target in ((0x20, 0x49090), (0x30, 0x9fb40), (0x38, 0x9f230)):
            assert self.native_pointer(0x46bf90 + offset) == target
        for dispatch, iat in ((0x48d9b8, 0x10c93e0), (0x48d9d0, 0x10c93f8), (0x48da38, 0x10c9460)):
            assert self.get("Q", dispatch) == self.get("Q", iat)

        self.bridge(self.player_bridge, self.player_table)
        self.bridge(self.client_bridge, self.client_table)
        self.bridge(self.inventory_bridge, self.misc_table)
        self.bridge(self.stack_bridge, self.misc_table + 0x100)
        self.bridge(self.item_bridge, self.misc_table + 0x200)
        self.put("Q", self.jvm_context + 0x18, self.env)
        self.put("Q", self.env, self.env_table)
        self.put("Q", self.player_bridge + 0x118, self.jump_delay)
        self.put("Q", self.player_bridge + 0x368, self.remaining)
        self.put("Q", self.client_bridge + 0x58, self.miss_time)
        self.put("2Q", self.client_bridge + 0x200, self.controller_field, self.destroying)
        self.put("2Q", self.item_bridge + 0x1d0, self.get_components, self.get_part)
        for wrapper, handle in ((self.potion_ref, self.potion_class), (self.food_ref, self.food_class),
                                (self.food_key_ref, self.food_key)):
            self.put("2Q", wrapper, self.reference_table, handle)

        self.next_stub = self.exit + 0x100
        for table, offset, target, rva in (
            (self.player_table, 0xb0, 0xf2ec0, 0x470e30),
            (self.player_table, 0x368, 0xf5650, 0x470e30),
            (self.client_table, 0x170, 0x265af0, 0x471d50),
            (self.client_table, 0x188, 0x265b90, 0x471d50),
            (self.client_table, 0x1b0, 0x265e50, 0x471d50),
            (self.misc_table + 0x200, 0x18, 0x2daa10, 0x472130),
        ):
            assert self.native_pointer(rva + offset) == target
            self.put("Q", table + offset, target)
        for slot, callback in (
            (self.reference_table + 0x20, self.read_reference),
            (self.player_table + 0x60, self.read_inventory),
            (self.misc_table + 0x58, self.read_slot),
            (self.misc_table + 0x110, self.read_item),
            (self.env_table + 0xb8, self.delete_local),
            (self.env_table + 0x100, self.is_instance),
            (self.env_table + 0x118, self.read_component),
            (self.env_table + 0x190, self.read_remaining),
            (self.env_table + 0x2f8, self.read_controller),
            (self.env_table + 0x300, self.read_destroying),
            (self.env_table + 0x348, self.set_destroying),
            (self.env_table + 0x368, self.set_int),
            (0x48d9b8, self.key_state), (0x48d9d0, self.cursor_position), (0x48da38, self.post_message),
        ):
            self.put("Q", slot, self.next_stub)
            self.stub(self.next_stub, callback)
            self.next_stub += 0x10
        self.stub(0x3ac80, self.read_stack)
        self.stub(0xe81c0, self.read_window)
        self.stub(0x812a0, self.fast_place_eligibility)
        self.put("Q", 0x49ede0, self.module)  # The module returned by 0x3e710 has a clear interlock.

        wrappers = (self.player, self.world, self.settings, self.client, self.inventory, self.item_stack, self.item)
        bridges = (self.player_bridge, 0, 0, self.client_bridge, self.inventory_bridge, self.stack_bridge,
                   self.item_bridge)
        for wrapper, bridge, handle in zip(wrappers, bridges, self.handles):
            reference = wrapper + 0x700
            self.put("3Q", wrapper, bridge, handle, reference)
            self.put("B", wrapper + 0x20, indirect)
            self.put("2Q", reference, self.reference_table, handle + 0x100)
        self.refs = self.context + 0x200
        for index, offset in enumerate((0x18, 0x10, 0x28, 0x08)):
            self.put("Q", self.context + offset, self.refs + 8 * index)
        self.put("Q", self.refs + 0x18, self.client)
        self.put("Q", self.host, self.client)
        self.put("Q", self.host + 0x20, self.player)

    def native_pointer(self, address):
        return self.get("Q", address)[0] - self.capture_base

    def bridge(self, address, table):
        self.put("2Q", address, table, self.jvm_context)

    def args(self):
        return tuple(self.reg(register) for register in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))

    def handle(self, index):
        return self.handles[index] + (0x100 if self.indirect else 0)

    def ret(self, value):
        self.set(UC_X86_REG_RAX, value & 0xffffffffffffffff)

    def read_reference(self, *_):
        self.ret(self.get("Q", self.args()[0] + 8)[0])

    def read_inventory(self, *_):
        out, bridge, handle, _ = self.args()
        assert (bridge, handle) == (self.player_bridge, self.handle(0))
        self.put("2Q", out, self.inventory if self.row.inventory else 0, 0)
        self.observations.append("inventory")

    def read_slot(self, *_):
        assert self.args()[:2] == (self.inventory_bridge, self.handle(4))
        self.ret(self.row.slot)
        self.observations.append("slot")

    def read_stack(self, *_):
        out, inventory, slot, _ = self.args()
        assert (inventory, slot) == (self.inventory, self.row.slot)
        self.put("2Q", out, self.item_stack if self.row.stack else 0, 0)
        self.observations.append("stack")

    def read_item(self, *_):
        out, bridge, handle, _ = self.args()
        assert (bridge, handle) == (self.stack_bridge, self.handle(5))
        self.put("2Q", out, self.item, 0)
        self.observations.append("item")

    def is_instance(self, *_):
        env, item, kind, _ = self.args()
        assert (env, item) == (self.env, self.handle(6))
        assert kind in (self.potion_class, self.food_class)
        if kind == self.potion_class:
            self.observations.append("potion")
            self.ret(self.row.potion)
        else:
            assert self.version < 28
            self.observations.append("food_class")
            self.ret(self.row.food)

    def read_component(self, *_):
        env, item, method, args = self.args()
        assert env == self.env and self.version >= 50
        if method == self.get_components:
            assert item == self.handle(6)
            self.ret(self.components)
            self.observations.append("components")
        else:
            assert (item, method) == (self.components, self.get_part)
            assert self.get("Q", args) == (self.food_key,)
            self.ret(self.food_value if self.row.food else 0)
            self.observations.append("food_component")

    def read_remaining(self, *_):
        env, player, method, _ = self.args()
        assert (env, player, method) == (self.env, self.handle(0), self.remaining)
        self.ret(self.row.remaining)
        self.observations.append("remaining")

    def fast_place_eligibility(self, *_):
        assert self.args()[1] == self.context
        self.observations.append("fast place eligibility")
        self.ret(0)

    def read_controller(self, *_):
        assert self.args()[:3] == (self.env, self.handle(3), self.controller_field)
        assert not self.controller_ref
        self.controller_ref = self.row.controller
        self.ret(self.controller if self.controller_ref else 0)
        self.observations.append("controller")

    def delete_local(self, *_):
        env, reference, *_ = self.args()
        assert env == self.env
        if reference == self.controller:
            assert self.controller_ref
            self.controller_ref = False
        else:
            assert reference in (self.components, self.food_value)

    def set_destroying(self, *_):
        assert self.args() == (self.env, self.controller, self.destroying, 0)
        assert self.controller_ref
        self.destroying_block = False
        self.actions.append("destroy")

    def read_destroying(self, *_):
        assert self.args()[:3] == (self.env, self.controller, self.destroying)
        assert self.controller_ref
        self.ret(self.destroying_block)
        self.observations.append("destroying")

    def set_int(self, *_):
        env, entity, field, value = self.args()
        assert env == self.env and value == 0
        if field == self.jump_delay:
            assert entity == self.handle(0)
            self.actions.append("jump")
        else:
            assert (entity, field) == (self.handle(3), self.miss_time)
            self.actions.append("miss")

    def key_state(self, *_):
        assert self.args()[0] == 2
        self.ret(self.row.right_word)
        self.observations.append("physical")

    def read_window(self, *_):
        self.ret(self.hwnd if self.row.window else 0)
        self.observations.append("window")

    def cursor_position(self, *_):
        self.put("2i", self.args()[0], *self.cursor)
        self.ret(1)
        self.observations.append("cursor")

    def post_message(self, *_):
        window, message, buttons, cursor = self.args()
        expected_cursor = (self.cursor[0] & 0xffff) | ((self.cursor[1] & 0xffff) << 16)
        assert (window, buttons, cursor) == (self.hwnd, 2, expected_cursor)
        assert message in (0x204, 0x205)
        self.actions.append("down" if message == 0x204 else "up")
        self.ret(0)

    def prepare(self, version, row):
        self.version, self.row = version, row
        self.destroying_block = True
        self.put("i", 0x49e208, version)
        self.put("3B", self.config + 0x6bc, bool(row.toggles & 4), bool(row.toggles & 1), bool(row.toggles & 2))
        self.put("3Q", self.refs, self.player if row.refs & 1 else 0,
                 self.world if row.refs & 2 else 0, self.settings if row.refs & 4 else 0)
        self.put("iB", self.module + 0xa80, row.tracked, row.latched)
        self.put("2f", self.module + 0xa88, -1.0, -1.0)
        self.put("B", self.context + 0x64, row.interactive)
        self.put("B", self.client + 0x115, 0xff)
        self.put("2Q", self.player + 0x28, self.inventory if row.inventory and not row.cold else 0, 0)
        self.put("i", self.player + 0xcc, -1 if row.cold else row.remaining)
        self.put("2Q", self.inventory + 0x28, self.item_stack if row.stack and not row.cold else 0, 0)
        self.put("2i", self.inventory + 0x478, -1 if row.cold else row.slot, 0)
        self.put("i", self.inventory + 0x480, int(not row.stack and not row.cold))
        self.put("2Q", self.item_stack + 0x28, 0 if row.cold else self.item, 0)
        self.put("B", self.item + 0x48, 0xff if row.cold else row.food or row.potion)
        self.put("Q", self.item_bridge + 0xc0, self.potion_ref)
        self.put("Q", self.item_bridge + 0xd0, self.food_ref if version < 28 else 0)
        self.put("Q", self.item_bridge + 0x1c0, self.food_key_ref)

    def replay(self, entry, *args, stop=None):
        self.actions, self.observations = [], []
        stack = self.stack if stop is None else self.stack - 8
        end = self.exit if stop is None else stop
        self.set(UC_X86_REG_RSP, stack)
        if stop is None:
            self.put("Q", stack, self.exit)
        for register, argument in zip((UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8), args):
            self.set(register, argument)
        self.cpu.emu_start(entry, end, count=12_000)
        assert self.reg(UC_X86_REG_RIP) == end, (hex(entry), hex(self.reg(UC_X86_REG_RIP)))
        assert self.reg(UC_X86_REG_RSP) == stack + (8 if stop is None else 0)
        assert not self.controller_ref

    def run_options(self):
        row = self.row
        stage = self.context + 0x300
        self.put("i", stage, 3 if row.operation == 2 else 1)
        self.replay(0x9fb40 if row.operation == 1 else 0x9f230, self.module, self.context, stage)
        assert self.get("2f", self.module + 0xa88) == (-1.0, -1.0)
        return (*self.get("iB", self.module + 0xa80), *self.actions)

    def run(self, version, row):
        self.prepare(version, row)
        result = self.run_options()
        expected_destroy_cache = row.operation == 0 and row.refs == 7 and row.interactive and version >= 14
        expected_destroy_cache = expected_destroy_cache and bool(row.right_word & 0x8000)
        assert self.get("B", self.client + 0x115) == (0 if expected_destroy_cache else 0xff,)
        return result

    def clicker_mining(self):
        self.put("Q", self.client + 0xc0, self.objects)
        self.put("i", self.objects + 0x44, 0)  # Non-block hit, so mining comes from the controller.
        self.put("B", self.clicker + 0x10312, 1)
        self.put("i", self.clicker + 0x10318, 1)
        flags = self.context + 0x320
        self.put("4B", flags + 0xe, 1, 0, 0, 1)  # Mining enabled, with the ordinary click blocked.
        self.replay(0x56680, self.clicker, self.context, flags)
        return self.get("B", self.clicker + 0x10313)[0], tuple(self.observations)


def expected(version, row):
    tracked, latched = row.tracked, row.latched
    actions = []
    if row.operation == 1 or row.refs != 7 or (row.operation == 0 and not row.interactive):
        return (-1, 0, *(("up",) if latched and row.window else ()))
    if row.operation == 2:
        return (tracked, int(latched))

    physical = bool(row.right_word & 0x8000)
    if row.toggles & 1:
        actions.append("jump")
    if row.toggles & 2:
        consuming = row.stack and (row.food or row.potion)
        if not row.inventory:
            tracked = -1
        elif consuming and row.remaining == 1:
            if row.window:
                actions.append("up")
                latched = False
            tracked = row.slot
        elif (not consuming or row.remaining == 0) and tracked != -1 and tracked != row.slot:
            if physical and not latched and row.window:
                actions.append("down")
                latched = True
            tracked = -1
    if version >= 14:
        if row.toggles & 4:
            actions.append("miss")
        if physical and row.controller:
            actions.append("destroy")
    return (tracked, int(latched), *actions)


def cases():
    for operation, refs, interactive, latched, window in product(range(3), (3, 5, 6, 7), (False, True),
                                                                 (False, True), (False, True)):
        yield Row(operation=operation, refs=refs, interactive=interactive, latched=latched, window=window, tracked=5)
    for toggles, food, remaining, tracked, latched, window, right_word in product(
            range(8), (False, True), (-1, 0, 1, 2), (-1, 3, 5), (False, True), (False, True), (0, 1, 0x8000, 0x8001)):
        yield Row(toggles=toggles, food=food, remaining=remaining, tracked=tracked,
                  latched=latched, window=window, right_word=right_word)
    for inventory, stack, controller, potion, cold in product((False, True), repeat=5):
        yield Row(inventory=inventory, stack=stack, controller=controller, potion=potion,
                  tracked=5, remaining=1, cold=cold)


def check_toggle_sequence(sample, version):
    expected_steps = (
        (Row(food=True, remaining=1), (3, 0, "jump", "up", "miss", "destroy")),
        (Row(toggles=5, slot=4), (3, 0, "jump", "miss", "destroy")),
        (Row(slot=4), (-1, 1, "jump", "down", "miss", "destroy")),
        (Row(toggles=5, slot=5), (-1, 1, "jump", "miss", "destroy")),
        (Row(toggles=5, interactive=False), (-1, 0, "up")),
    )
    tracked, latched = -1, 0
    for row, wanted in expected_steps:
        actual = sample.run(version, replace(row, tracked=tracked, latched=bool(latched)))
        assert actual == wanted, (row, actual, wanted)
        tracked, latched = actual[:2]
    return len(expected_steps)


def check_classification(sample, version):
    for row, wanted in (
        (Row(potion=True, remaining=1), ("item", "food_class", "potion", "remaining") if version == 15 else
         ("item", "potion", "remaining")),
        (Row(food=True, remaining=1), ("item", "food_class", "remaining") if version == 15 else
         ("item", "potion", "components", "food_component", "remaining")),
        (Row(food=True, remaining=1, cold=False), ()),
    ):
        sample.run(version, row)
        actual = tuple(name for name in sample.observations if name in
                       ("item", "potion", "food_class", "components", "food_component", "remaining"))
        assert actual == wanted, (row, actual, wanted)


def check_reads(sample, version):
    for row, wanted in (
        (Row(toggles=0), ("physical", "controller")),
        (Row(toggles=2, inventory=False), ("inventory", "physical", "controller")),
        (Row(toggles=2, stack=False), ("inventory", "slot", "stack", "physical", "controller")),
        (Row(toggles=2, food=True, remaining=1), ("inventory", "slot", "stack", "item", "remaining",
                                                "window", "cursor", "physical", "controller")),
        (Row(toggles=2, tracked=5, stack=False), ("inventory", "slot", "stack", "physical", "window",
                                                 "cursor", "physical", "controller")),
        (Row(interactive=False, latched=True), ("window", "cursor")),
    ):
        sample.run(version, row)
        actual = tuple(name for name in sample.observations if name not in
                       ("food_class", "potion", "components", "food_component"))
        assert actual == wanted, (row, actual, wanted)


def check_remaining_cache(sample, version):
    def read(reader, remaining, reads):
        if reader == "Options":
            sample.put("iB", sample.module + 0xa80, 5, False)
            expected_state = {0: (-1, 0), 1: (3, 0, "up")}.get(remaining, (5, 0))
            actual_state = sample.run_options()
            assert actual_state == expected_state, (reader, remaining, actual_state)
        elif reader == "shared accessor":
            sample.replay(0x584d0, sample.player)
            actual = sample.reg(UC_X86_REG_RAX) & 0xffffffff
            assert actual == remaining & 0xffffffff, (reader, remaining, actual)
        else:
            sample.replay(0x81170, sample.module, sample.context)
            assert sample.observations.count("fast place eligibility") == int(remaining <= 0), remaining
        assert sample.observations.count("remaining") == reads, (reader, remaining, sample.observations)
        assert sample.get("i", sample.player + 0xcc) == (remaining,)

    readers = ("Options", "shared accessor", "Fast Place")
    remaining_values = (-1, -2, 0, 1, 2)
    for first, initial in product(range(len(readers)), remaining_values):
        row = Row(toggles=2, food=True, right_word=0, remaining=initial)
        sample.prepare(version, row)
        read(readers[first], initial, 1)

        sample.replay(0x30e70, sample.host)
        assert sample.get("i", sample.player + 0xcc) == (initial,)
        next_value = 0 if initial == 1 else 1
        sample.row = replace(row, remaining=next_value)
        cached = next_value if initial == -1 else initial
        read(readers[(first + 1) % len(readers)], cached, int(initial == -1))
        read(readers[(first + 2) % len(readers)], cached, 0)

        # Replay the new entity wrapper's initialization of +0xc8 through +0xd7.
        sample.set(UC_X86_REG_RSI, sample.player)
        sample.replay(0x764c3, stop=0x764cf)
        assert sample.get("i", sample.player + 0xcc) == (-1,)
        after_reset = 0 if cached else 1
        sample.row = replace(row, remaining=after_reset)
        read(readers[first], after_reset, 1)
    return len(readers) * len(remaining_values)


def check_destroying_cache(sample, version):
    row = Row(toggles=0)
    controller_reads = ("controller", "destroying")
    missing_fields = (None, "controller", "controller field", "destroying field")
    for missing in missing_fields:
        sample.prepare(version, row)
        assert sample.clicker_mining() == (1, controller_reads)
        assert sample.get("B", sample.client + 0x115) == (1,)

        sample.row = replace(row, controller=missing != "controller")
        sample.put("2Q", sample.client_bridge + 0x200,
                   0 if missing == "controller field" else sample.controller_field,
                   0 if missing == "destroying field" else sample.destroying)
        expected_actions = ("destroy",) if missing is None else ()
        assert sample.run_options() == (-1, 0, *expected_actions), missing
        assert sample.destroying_block == (missing is not None), missing
        expected_reads = ("physical",) if missing == "controller field" else ("physical", "controller")
        assert tuple(sample.observations) == expected_reads, (missing, sample.observations)
        assert sample.get("B", sample.client + 0x115) == (0,), missing

        sample.row = row
        sample.put("2Q", sample.client_bridge + 0x200, sample.controller_field, sample.destroying)
        assert sample.clicker_mining() == (0, ()), missing
        sample.replay(0x30e70, sample.host)
        assert sample.get("Q", sample.client + 0xc0) == (0,)
        assert sample.get("B", sample.client + 0x115) == (0,)
        assert sample.clicker_mining() == (0, ()), missing

        sample.replay(0x4a30, sample.client)  # The GUI tick reset writes the sentinel at 0x4c02.
        assert sample.get("B", sample.client + 0x115) == (0xff,)
        refreshed = int(missing is not None)
        assert sample.clicker_mining() == (refreshed, controller_reads), missing
        sample.destroying_block = not sample.destroying_block
        assert sample.clicker_mining() == (refreshed, ()), missing
    return len(missing_fields)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    rows = tuple(cases())
    native_inputs, native_expected = [], []
    for path in args.images:
        image = path.read_bytes()
        remaining_cache_cases = destroying_cache_cases = 0
        for indirect in (False, True):
            sample = Module28Sample(image, indirect)
            version = sample.capture_version
            for row in rows:
                wanted = expected(version, row)
                actual = sample.run(version, row)
                assert actual == wanted, (path, indirect, row, actual, wanted)
                if args.native and not indirect and row.operation != 2 and row.controller:
                    native_inputs.append(replace(row, food=row.stack and (row.food or row.potion)).line(version))
                    native_expected.append(actual)
            check_classification(sample, version)
            check_reads(sample, version)
            check_toggle_sequence(sample, version)
            remaining_cache_cases += check_remaining_cache(sample, version)
            destroying_cache_cases += check_destroying_cache(sample, version)
            for boundary, toggles, right in product((12, 13, 14, 50), range(8), (0x0001, 0x8000)):
                row = Row(toggles=toggles, potion=True, right_word=right, remaining=1)
                actual = sample.run(boundary, row)
                assert actual == expected(boundary, row), (path, boundary, row, actual)
                if args.native and not indirect:
                    native_inputs.append(replace(row, food=True).line(boundary))
                    native_expected.append(actual)
        print(f"{path}: {len(rows) * 2} stage and cleanup cases, 128 version gates, "
              "18 JNI and polling order checks, 10 toggle transitions, "
              f"{remaining_cache_cases} remaining-use and {destroying_cache_cases} destroying-block cache sequences")
    if args.native:
        result = subprocess.run([args.native.resolve()], input="\n".join(native_inputs) + "\n",
                                text=True, capture_output=True, check=True)
        lines = result.stdout.splitlines()
        assert len(lines) == len(native_expected), (len(lines), len(native_expected))
        for row, line, wanted in zip(native_inputs, lines, native_expected):
            tracked, latched, *actions = line.split()
            actual = (int(tracked), int(latched), *actions)
            assert actual == wanted, (row, actual, wanted)
        print(f"Native core matched {len(lines)} original state and action traces.")


if __name__ == "__main__":
    main()
