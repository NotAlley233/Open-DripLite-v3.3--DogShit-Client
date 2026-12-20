"""Replay the stage-1 block progress and use-delay handlers from both memory images."""

import argparse
from pathlib import Path
import struct
import subprocess

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, Uc
from unicorn.x86_const import (
    UC_X86_REG_MXCSR, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX,
    UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
    UC_X86_REG_XMM0, UC_X86_REG_XMM3,
)


def float_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def signed_int(value):
    return struct.unpack("<i", struct.pack("<I", value & 0xffffffff))[0]


class InteractionDelaysSample:
    base = 0x2000000
    config = base + 0x1000
    breaking = base + 0x2000
    placing = base + 0x2100
    interlock = base + 0x2200
    frame = base + 0x3000
    refs = base + 0x3100
    window = base + 0x4000
    window_bridge = base + 0x4500
    window_context = base + 0x4b00
    player = base + 0x5000
    player_bridge = base + 0x5500
    inventory = base + 0x6000
    inventory_bridge = base + 0x6500
    main_stack = base + 0x7000
    off_stack = base + 0x7100
    stack_bridge = base + 0x7200
    main_item = base + 0x7400
    off_item = base + 0x7500
    item_bridge = base + 0x7600
    world = base + 0x8000
    world_bridge = base + 0x8100
    hit = base + 0x8300
    hit_bridge = base + 0x8400
    block = base + 0x8600
    block_bridge = base + 0x8700
    env = base + 0x9000
    reference_methods = base + 0xa000
    stack = base + 0xd008
    exit = base + 0xe000

    controller, attack_field, progress_field, use_field, use_ticks_method = range(1, 6)
    client_handle, controller_handle, player_handle = range(101, 104)
    inventory_handle, main_stack_handle, off_stack_handle = range(104, 107)
    main_item_handle, off_item_handle, world_handle, hit_handle, block_handle = range(107, 112)

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.cpu.mem_map(0, (len(image) + 4095) & ~4095)
        self.cpu.mem_write(0, image)
        self.cpu.mem_map(self.base, 0xf000)
        self.reg = self.cpu.reg_read
        self.set = self.cpu.reg_write
        self.set(UC_X86_REG_MXCSR, 0x1f80)
        self.snapshot_base = self.get("Q", 0x465210)[0] - 0x49e208
        self.version, = self.get("i", 0x49e208)
        assert self.version in (15, 54), self.version
        self.put("Q", 0x465210, 0x49e208)
        self.put("Q", 0x465688, self.base)
        self.put("Q", self.base, self.config)
        self.put("Q", 0x49ede0, self.interlock)

        self.module_table(self.breaking, 0x4678b8, 0x80bd0)
        self.module_table(self.placing, 0x4678c0, 0x81170)
        self.put("Q", self.frame + 8, self.refs)
        self.put("Q", self.refs, self.window)
        for index, offset in enumerate((0x18, 0x10, 0x28), 1):
            self.put("Q", self.frame + offset, self.refs + 8 * index)

        self.next_stub = self.exit + 0x10
        self.callback(self.reference_methods + 0x20, self.reference_handle)
        self.wrapper(self.window, self.window_bridge, self.client_handle)
        self.wrapper(self.player, self.player_bridge, self.player_handle)
        self.wrapper(self.inventory, self.inventory_bridge, self.inventory_handle)
        self.wrapper(self.world, self.world_bridge, self.world_handle)
        self.wrapper(self.hit, self.hit_bridge, self.hit_handle)
        self.wrapper(self.block, self.block_bridge, self.block_handle)
        for stack, item, stack_handle, item_handle in (
            (self.main_stack, self.main_item, self.main_stack_handle, self.main_item_handle),
            (self.off_stack, self.off_item, self.off_stack_handle, self.off_item_handle),
        ):
            self.wrapper(stack, self.stack_bridge, stack_handle)
            self.wrapper(item, self.item_bridge, item_handle)

        self.put("Q", self.window_bridge, self.window_bridge + 0x280)
        self.put("Q", self.window_bridge + 8, self.window_context)
        self.put("Q", self.window_context + 0x18, self.env)
        self.put("Q", self.env, self.env + 0x100)
        for offset in (0x178, 0x180, 0x190, 0x198, 0x1a0, 0x1a8):
            self.put("Q", self.window_bridge + 0x280 + offset, self.target(0x471d50 + offset))
        self.put("Q", self.window_bridge + 0x200, self.controller)
        self.put("3Q", self.window_bridge + 0x210, self.use_field, self.progress_field, self.attack_field)
        for offset, callback in (
            (0xb8, self.delete_local), (0x190, self.read_use_ticks), (0x2f8, self.get_controller),
            (0x320, self.get_int), (0x330, self.get_float), (0x368, self.set_int), (0x378, self.set_float),
        ):
            self.callback(self.env + 0x100 + offset, callback)

        self.put("Q", self.player_bridge + 8, self.window_context)
        self.put("Q", self.player_bridge + 0x368, self.use_ticks_method)
        self.put("Q", self.player_bridge, self.player_bridge + 0x400)
        self.put("Q", self.player_bridge + 0x400 + 0xb0, self.target(0x470e30 + 0xb0))
        self.callback(self.player_bridge + 0x400 + 0x60, self.read_inventory)
        self.callback(self.player_bridge + 0x400 + 0x68, self.read_off_stack)
        self.bridge(self.inventory_bridge, {0x18: self.read_main_stack, 0x58: self.read_selected_slot})
        self.bridge(self.stack_bridge, {0x10: self.read_item})
        self.bridge(self.item_bridge, {0x10: self.read_item_id, 0x78: self.read_tool, 0x80: self.read_item_flag})
        self.callback(self.window_bridge + 0x280 + 0x128, self.read_hit)
        self.bridge(self.hit_bridge, {0x28: self.read_hit_type, 0x30: self.read_hit_position})
        self.bridge(self.world_bridge, {0x80: self.read_block})
        self.bridge(self.block_bridge, {0x10: self.read_block_id, 0x18: self.read_block_id})

        for address, event in ((0x80df0, 5), (0x80760, 6), (0x812a0, 8), (0x812ae, 9), (0x813bd, 10)):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, event=event: self.events.append(event),
                              begin=address, end=address)

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def target(self, address):
        return self.get("Q", address)[0] - self.snapshot_base

    def module_table(self, module, table_pointer, stage):
        source = self.target(table_pointer) + 0x10
        table = module + 0x500
        self.put("Q", module, table)
        for offset in (0x28, 0x30, 0x38):
            self.put("Q", table + offset, self.target(source + offset))
        assert self.get("Q", table + 0x38) == (stage,)

    def callback(self, slot, callback):
        address = self.next_stub
        self.next_stub += 0x10
        self.put("Q", slot, address)
        self.cpu.mem_write(address, b"\xc3")
        self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def wrapper(self, wrapper, bridge, handle):
        reference = wrapper + 0x80
        self.put("3Q", wrapper, bridge, handle, reference)
        self.put("2Q", reference, self.reference_methods, handle)

    def bridge(self, bridge, callbacks):
        vtable = bridge + 0x100
        self.put("Q", bridge, vtable)
        for offset, callback in callbacks.items():
            self.callback(vtable + offset, callback)

    def args(self):
        return tuple(self.reg(register) for register in
                     (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))

    def return_value(self, value):
        self.set(UC_X86_REG_RAX, value & 0xffffffffffffffff)

    def return_wrapper(self, bridge, handle, wrapper):
        out, actual_bridge, actual_handle, _ = self.args()
        assert (actual_bridge, actual_handle) == (bridge, handle)
        self.put("2Q", out, wrapper, 0)

    def reference_handle(self, *_):
        handle, = self.get("Q", self.reg(UC_X86_REG_RCX) + 8)
        self.return_value(handle)

    def get_controller(self, *_):
        assert self.args()[:3] == (self.env, self.client_handle, self.controller)
        assert not self.controller_ref
        self.controller_ref = True
        self.return_value(self.controller_handle)

    def delete_local(self, *_):
        assert self.args()[:2] == (self.env, self.controller_handle)
        assert self.controller_ref
        self.controller_ref = False

    def get_int(self, *_):
        env, owner, field, _ = self.args()
        assert env == self.env
        if field == self.attack_field:
            assert owner == self.controller_handle and self.controller_ref
            self.events.append(1)
            self.return_value(self.attack_delay)
        else:
            assert field == self.use_field and owner == self.client_handle
            self.events.append(12)
            self.return_value(self.use_delay)

    def set_int(self, *_):
        env, owner, field, value = self.args()
        assert env == self.env
        if field == self.attack_field:
            assert owner == self.controller_handle and self.controller_ref
            self.events.append(2)
            self.attack_delay = signed_int(value)
        else:
            assert field == self.use_field and owner == self.client_handle
            self.events.append(13)
            self.use_delay = signed_int(value)

    def get_float(self, *_):
        assert self.args()[:3] == (self.env, self.controller_handle, self.progress_field)
        assert self.controller_ref
        self.events.append(3)
        self.set(UC_X86_REG_XMM0, self.progress)

    def set_float(self, *_):
        assert self.args()[:3] == (self.env, self.controller_handle, self.progress_field)
        assert self.controller_ref
        self.events.append(4)
        self.progress = self.reg(UC_X86_REG_XMM3) & 0xffffffff

    def read_use_ticks(self, *_):
        assert self.args()[:3] == (self.env, self.player_handle, self.use_ticks_method)
        assert self.get("Q", self.args()[3]) == (0,)
        self.events.append(7)
        self.return_value(self.use_ticks_observed)

    def read_inventory(self, *_):
        self.item_calls.append("inventory")
        self.return_wrapper(self.player_bridge, self.player_handle, self.inventory)

    def read_selected_slot(self, *_):
        assert self.args()[:2] == (self.inventory_bridge, self.inventory_handle)
        self.item_calls.append("selected")
        self.return_value(3)

    def read_main_stack(self, *_):
        assert self.args()[3] == 3
        self.item_calls.append("main")
        self.return_wrapper(self.inventory_bridge, self.inventory_handle,
                            self.main_stack if self.main_code != -1 else 0)

    def read_off_stack(self, *_):
        # Supply a synthetic stack in either capture so both execute the offhand priority branches.
        self.item_calls.append("off")
        self.return_wrapper(self.player_bridge, self.player_handle, self.off_stack if self.off_code != -1 else 0)

    def read_item(self, *_):
        stack = self.args()[2]
        assert stack in (self.main_stack_handle, self.off_stack_handle)
        main = stack == self.main_stack_handle
        self.item_calls.append("main-item" if main else "off-item")
        self.return_wrapper(self.stack_bridge, stack, self.main_item if main else self.off_item)

    def read_item_flag(self, *_):
        bridge, item, *_ = self.args()
        assert bridge == self.item_bridge and item in (self.main_item_handle, self.off_item_handle)
        main = item == self.main_item_handle
        self.item_calls.append("main-flag" if main else "off-flag")
        self.return_value((self.main_code if main else self.off_code) == 1)

    def read_item_id(self, *_):
        bridge, item, *_ = self.args()
        assert bridge == self.item_bridge and item in (self.main_item_handle, self.off_item_handle)
        main = item == self.main_item_handle
        self.item_calls.append("main-id" if main else "off-id")
        code = self.main_code if main else self.off_code
        ids = (1, 0, 0x180, 0x14c, 0x158) if self.version == 15 else (1, 0, 0x472, 0x3b1, 0x3c0)
        self.return_value(ids[code])

    def read_tool(self, *_):
        assert self.args()[:2] == (self.item_bridge, self.main_item_handle)
        self.item_calls.append("tool")
        self.return_value(self.tool_pass)

    def read_hit(self, *_):
        self.target_calls.append("hit")
        self.return_wrapper(self.window_bridge, self.client_handle, self.hit)

    def read_hit_type(self, *_):
        assert self.args()[:2] == (self.hit_bridge, self.hit_handle)
        self.target_calls.append("type")
        self.return_value(1)

    def read_hit_position(self, *_):
        out, bridge, hit, _ = self.args()
        assert (bridge, hit) == (self.hit_bridge, self.hit_handle)
        self.target_calls.append("position")
        self.put("3i", out, -12, 62, 23)

    def read_block(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        assert self.get("i", stack + 0x28) == (62,)
        assert self.get("i", stack + 0x30) == (23,)
        assert signed_int(self.reg(UC_X86_REG_R9)) == -12
        self.target_calls.append("block")
        self.return_wrapper(self.world_bridge, self.world_handle, self.block)

    def read_block_id(self, *_):
        assert self.args()[:2] == (self.block_bridge, self.block_handle)
        self.target_calls.append("block-id")
        block_id = 26 if self.version == 15 else 0x08bc1fdca8f1026d
        self.return_value(block_id if self.protected_block else 1)

    def call_module(self, module, slot):
        table, = self.get("Q", module)
        entry, = self.get("Q", table + slot)
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, module),
                                (UC_X86_REG_RDX, self.frame), (UC_X86_REG_R8, 0), (UC_X86_REG_R9, 0)):
            self.set(register, value)
        self.cpu.emu_start(entry, self.exit, count=3000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert not self.controller_ref

    def set_refs(self, mask):
        for index, pointer in enumerate((self.player, self.world, self.refs), 1):
            self.put("Q", self.refs + index * 8, pointer if mask & (1 << (index - 1)) else 0)

    def reset_wrapper_caches(self):
        self.put("2Q", self.window + 0xc0, 0, 0)
        self.put("4i", self.hit + 0x38, -1, -1, -1, -1)
        self.put("i", self.block + 0x28, -1)
        self.put("Q", self.block + 0x30, 0xffffffffffffffff)
        self.put("4Q", self.player + 0x28, 0, 0, 0, 0)
        self.put("2Q", self.inventory + 0x28, 0, 0)
        self.put("2i", self.inventory + 0x478, -1, 0)
        self.put("i", self.inventory + 0x480, 0)
        self.put("2Q", self.inventory + 0x68, 0, 0)
        for stack, item in ((self.main_stack, self.main_item), (self.off_stack, self.off_item)):
            self.put("2Q", stack + 0x28, 0, 0)
            self.put("i", item + 0x24, -1)
            self.put("2B", item + 0x53, 0xff, 0xff)

    def replay(self, operation, indirect):
        action, *args = operation
        self.events = []
        self.item_calls = []
        self.target_calls = []
        self.controller_ref = False
        self.attack_delay = self.progress = self.use_delay = use_ticks = 0
        self.reset_wrapper_caches()
        for wrapper in (self.window, self.player, self.inventory, self.main_stack, self.off_stack,
                        self.main_item, self.off_item, self.world, self.hit, self.block):
            self.put("B", wrapper + 0x20, indirect)
        if action == "b":
            (refs, flags, cap, speed, self.attack_delay, self.progress, self.tool_pass, self.protected_block) = args
            self.set_refs(refs)
            self.put("3B", self.config + 0x1fc, flags & 1, (flags >> 1) & 1, (flags >> 2) & 1)
            self.put("iI", self.config + 0x200, cap, speed)
            self.main_code = 0
            self.call_module(self.breaking, 0x38)
            assert self.item_calls == (["inventory", "selected", "main", "main-item", "tool"]
                                       if 5 in self.events else [])
            assert self.target_calls == (["hit", "type", "position", "block", "block-id"] if 6 in self.events else [])
        elif action == "p":
            (refs, interlock, use_ticks, self.use_ticks_observed, cap, self.use_delay,
             self.main_code, self.off_code) = args
            self.set_refs(refs)
            self.put("i", self.interlock + 0x94, interlock)
            self.put("i", self.player + 0xcc, use_ticks)
            self.put("i", self.config + 0x210, cap)
            self.call_module(self.placing, 0x38)
            assert self.item_calls == (self.expected_place_item_calls() if 8 in self.events else [])
            use_ticks, = self.get("i", self.player + 0xcc)
        else:
            assert action == "r"
            self.call_module(self.breaking, 0x28)
        previous, = self.get("I", self.breaking + 0x94)
        return (previous, self.attack_delay, self.progress, self.use_delay, use_ticks, *self.events)

    def expected_place_item_calls(self):
        calls = ["off"]
        if self.off_code != -1:
            calls.extend(("off-item", "off-flag"))
            if self.off_code != 1:
                calls.append("off-id")
            if self.off_code > 0:
                return calls
        calls.extend(("inventory", "selected", "main"))
        if self.main_code != -1:
            calls.extend(("main-item", "main-flag"))
            if self.main_code != 1:
                calls.append("main-id")
        return calls


def breaking(progress=0.25, *, refs=7, flags=0, cap=5, speed=2.0, delay=8, tool=1, target=0,
             progress_raw=None, speed_raw=None):
    raw_progress = float_bits(progress) if progress_raw is None else progress_raw
    raw_speed = float_bits(speed) if speed_raw is None else speed_raw
    return ("b", refs, flags, cap, raw_speed, delay, raw_progress, tool, target)


def placing(*, refs=7, interlock=0, use_ticks=-1, observed=0, cap=2, delay=4, main=1, off=-1):
    return ("p", refs, interlock, use_ticks, observed, cap, delay, main, off)


def operations():
    # The saved sample is the raw observation, even if a write adjusted progress.
    yield breaking()
    yield breaking(0.375)
    yield ("r",)
    yield breaking(0.5)
    yield breaking(0.5, speed=3.0)
    yield breaking(0.25)
    for missing in (6, 5, 3, 0):
        yield breaking(0.375, refs=missing, cap=0)
        yield breaking(0.5)

    # Cooldown is compared as a signed integer, independently of progress gates.
    for cap, delay in ((5, 17), (4, 5), (4, 4), (4, 3), (-2, 0), (-2, -2), (-2, -3),
                       (-2147483648, 2147483647), (2147483647, -2147483648)):
        yield breaking(0.25, cap=cap, delay=delay)
    yield breaking(0.375, flags=7, cap=1, tool=0, target=1)
    yield breaking(0.5, flags=7, tool=1, target=1)
    yield breaking(0.625, flags=5, tool=1, target=0)
    yield breaking(0.75, flags=7, speed=-7.0, tool=1, target=0)
    yield breaking(0.875, flags=0, tool=0, target=1)
    yield breaking(0.25, flags=4, target=1)

    # Unordered comparisons, reconstruction rounding, and an unbounded scaled result.
    for progress in (-float("inf"), -0.5, -0.0, 0.0, 1.0, 1.5, float("inf")):
        yield breaking(progress, flags=7, cap=1)
    yield breaking(0.5, refs=0)
    yield breaking(progress_raw=1, speed=1.0)
    yield breaking(0.5, speed=0.0)
    yield breaking(progress_raw=0x3f7fffff, speed=2.0)
    yield breaking(0.125, speed=-8.0)
    yield breaking(0.25, speed=float("inf"))
    yield breaking(0.5, speed_raw=0x7fc00000)
    yield breaking(progress_raw=0x7fc00000)
    yield breaking(0.5)
    yield breaking(progress_raw=0x7fc12345, flags=2)
    yield breaking(0.5, refs=0)
    yield breaking(0.5)

    # Missing references and the interlock take priority over lazy item-use tick sampling.
    for refs in (6, 5, 3, 0):
        yield placing(refs=refs)
    for interlock in (-2147483648, -1, 1, 2147483647):
        yield placing(interlock=interlock)
    for use_ticks, observed in ((-1, 2), (-1, 0), (-1, -1), (-1, -2), (-1, -2147483648),
                                (0, 21), (3, 0), (-2, 31), (-2147483648, 7), (2147483647, 0)):
        yield placing(use_ticks=use_ticks, observed=observed)

    # The offhand is consulted first. Each hand may match a category or one of three IDs.
    for main, off in ((-1, -1), (0, -1), (-1, 0), (0, 0), (1, 1), (1, 0), (0, 1),
                      (2, -1), (3, -1), (4, -1), (-1, 2), (-1, 3), (-1, 4), (2, 3), (4, 0)):
        yield placing(main=main, off=off)
    for cap, delay in ((2, 3), (2, 2), (2, 1), (0, 1), (-2, -1), (-2, -2), (-2, -3),
                       (-2147483648, 2147483647), (2147483647, -2147483648)):
        yield placing(cap=cap, delay=delay)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    cases = tuple(operations())
    commands = "".join(" ".join(map(str, operation)) + "\n" for operation in cases)
    baseline = None
    for path in args.images:
        sample = InteractionDelaysSample(path.read_bytes())
        native = None
        if args.native:
            result = subprocess.run([str(args.native.resolve()), str(sample.version)], input=commands,
                                    text=True, capture_output=True, check=True)
            native = [tuple(map(int, line.split())) for line in result.stdout.splitlines()]
            assert len(native) == len(cases), (len(native), len(cases), result.stderr)
        trace = []
        for index, operation in enumerate(cases):
            try:
                expected = sample.replay(operation, indirect=index & 1)
            except Exception as error:
                raise AssertionError((path, index, operation, sample.events, sample.item_calls,
                                      sample.target_calls)) from error
            if native is not None:
                assert native[index] == expected, (path, index, operation, expected, native[index])
            if baseline is not None:
                assert baseline[index] == expected, (path, index, operation, baseline[index], expected)
            trace.append(expected)
        baseline = trace
        mode = "raw and native" if native is not None else "raw"
        print(f"{path.parent.name}: {len(cases)} {mode} interaction-delay checkpoints matched")


if __name__ == "__main__":
    main()
