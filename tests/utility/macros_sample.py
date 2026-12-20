"""Replay module #26's constructor, key handling and stage 1 in both captures."""

import argparse
import sys
from dataclasses import dataclass
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_MXCSR, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


CONSTRUCT, KEY, PHASE, RESET, POST_RIGHT = range(5)
FLOAT_MAX = float.fromhex("0x1.fffffep+127")
ACTION_KEYS = (11, 12, 13, 14, 15, 16)
# The two image revisions use distinct numeric registries. The mode-6 predicate
# reads two booleans instead of comparing an item ID.
ITEM_IDS = {
    15: (1, 0x15a, 0x158, 0x170, 0x142, 0x302, 1, 0x14c, 1),
    54: (1, 0x3d4, 0x3b1, 0x412, 0x393, 0x484, 1, 0x3c0, 1),
}
MISSING, EMPTY, OTHER, MODE1, MODE2, MODE3, MODE4, MODE5, MODE6, MODE2_ALT, MODE6_FIRST = range(-2, 9)


def uint32(value):
    return value & 0xffffffff


def float_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


@dataclass(frozen=True)
class Step:
    name: str
    operation: int = PHASE
    key: int = 0
    was_down: bool = False
    pressed: bool = True
    references: int = 7
    interactable: bool = True
    inventory: bool = True
    selected: int = 0
    slots: tuple[int, ...] = (MODE1, MODE2, MODE3, MODE4, MODE5, MODE6)
    health: float = 5.0
    threshold: int = 10
    repeat_delay: int = 120
    now: int = 1000
    window: bool = True
    action_keys: tuple[int, ...] = ACTION_KEYS

    def slot(self, index):
        return self.slots[index] if index < len(self.slots) else OTHER

    def native_line(self, revision):
        fields = (self.operation, self.key, self.was_down, self.pressed, self.references,
                  self.interactable, self.inventory, self.selected, float_bits(self.health),
                  self.threshold, self.repeat_delay, self.now, self.window, *self.action_keys)
        ids = ITEM_IDS[revision]
        for index in range(9):
            kind = self.slot(index)
            fields += (kind, ids[kind] if kind >= 0 else 0)
        return " ".join(str(int(field)) for field in fields)


class Module26Sample(Sample):
    module = Sample.heap
    references = Sample.context + 0x200
    player = Sample.heap + 0x1000
    inventory = Sample.heap + 0x1400
    stacks = tuple(Sample.heap + 0x2000 + index * 0x200 for index in range(9))
    items = tuple(Sample.heap + 0x4000 + index * 0x200 for index in range(9))
    bridge = Sample.heap + 0x6000
    owners = Sample.heap + 0x6500
    vtables = Sample.heap + 0x7000
    events_queue = Sample.heap + 0x8000
    event_records = Sample.heap + 0x8100
    window_handle = 0x1234
    cursor = (-123, 456)
    display_name = b"Fixture"

    def __init__(self, image, seed, indirect, cold):
        super().__init__(image)
        self.seed, self.cold = seed, cold
        self.set(UC_X86_REG_MXCSR, 0x1f80)
        image_base = self.get("Q", 0x465210)[0] - 0x49e208
        self.put("Q", 0x465210, 0x49e208)
        self.revision, = self.get("i", 0x49e208)
        assert self.revision in ITEM_IDS
        vtable = self.get("Q", 0x467958)[0] - image_base
        assert self.get("Q", vtable + 0x48)[0] - image_base == 0x9dec0
        assert self.get("Q", vtable + 0x40)[0] - image_base == 0x9f1b0
        self.put("Q", 0x467958, vtable)
        for offset, target in ((0, 0x493c0), (8, 0x49560), (16, 0x49570)):
            slot = 0x467628 + offset
            assert self.get("Q", slot)[0] - image_base == target
            self.put("Q", slot, target)

        self.next_stub = self.exit + 0x100
        self.put("Q", 0x4a4ea0, self.events_queue)
        for index, offset in enumerate((0x18, 0x10, 0x28)):
            self.put("Q", self.context + offset, self.references + index * 8)
        self.next_alloc = self.module + 0x9000

        # Only the protected display name decoder and external CRT/Win32
        # inputs are replaced. The constructor owns the storage and RNG.
        self.stub(0x3dce76, self.decode_name)
        self.bind(0x48dac8, self.duplicate_name)
        self.bind(0x48dc08, self.lower_char)
        self.bind(0x48dbd8, self.name_length)
        self.bind(0x49e578, self.entropy)
        self.bind(0x48d9d0, self.cursor_position)
        self.bind(0x48da38, self.post_message)

        self.wrapper_owners = {}
        for index, wrapper in enumerate((self.player, self.inventory, *self.stacks, *self.items)):
            kind = 0 if index == 0 else 1 if index == 1 else 2 if index < 11 else 3
            bridge, table = self.bridge + 8 * kind, self.vtables + 0x200 * kind
            handle, reference = index + 1, wrapper + 0x100
            owner = self.owners + 0x18 * index
            self.wrapper_owners[wrapper] = owner
            self.put("Q", bridge, table)
            self.put("3Q", wrapper, bridge, handle, reference)
            self.put("B", wrapper + 0x20, indirect)
            self.put("2Q", reference, self.vtables + 0x800, handle)
        for kind, methods in enumerate((
            ((0x60, self.read_inventory), (0x1e8, self.read_health)),
            ((0x18, self.read_stack), (0x58, self.read_selected), (0x60, self.select_slot)),
            ((0x10, self.read_item), (0x40, self.read_second), (0x58, self.read_first), (0x60, self.read_empty)),
            ((0x10, self.read_id),),
            ((0x20, self.read_reference),),
        )):
            for offset, callback in methods:
                self.bind(self.vtables + 0x200 * kind + offset, callback)
        for address, callback in ((0x3ac80, self.scan), (0xe6740, self.schedule), (0x493c0, self.random)):
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def bind(self, slot, callback):
        address = self.next_stub
        self.next_stub += 8
        self.put("Q", slot, address)
        self.stub(address, callback)

    def args(self):
        return tuple(self.reg(register) for register in
                     (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))

    def result(self, value):
        self.set(UC_X86_REG_RAX, value)

    def allocate(self, *_):
        size, *_ = self.args()
        assert size in (4, 0x20), size
        address = self.next_alloc
        self.next_alloc += 0x20
        self.cpu.mem_write(address, bytes(size))
        self.result(address)

    def decode_name(self, *_):
        assert self.args()[0] == 0x46734a
        self.cpu.mem_write(self.strings, self.display_name + b"\0")
        self.result(self.strings)

    def duplicate_name(self, *_):
        assert self.args()[0] == self.strings
        label = bytes(self.cpu.mem_read(self.strings, len(self.display_name) + 1))
        self.cpu.mem_write(self.strings + 0x20, label)
        self.result(self.strings + 0x20)

    def lower_char(self, *_):
        self.result(bytes((self.args()[0],)).lower()[0])

    def name_length(self, *_):
        assert self.args()[0] == self.strings + 0x20
        self.result(len(self.display_name))

    def entropy(self, *_):
        self.put("I", self.args()[0], self.seed)
        self.result(0)

    def cursor_position(self, *_):
        self.put("2i", self.args()[0], *self.cursor)
        self.result(1)

    def post_message(self, *_):
        window, message, flags, coords = self.args()
        assert (window, flags, coords) == (self.window_handle, 2, (self.cursor[1] << 16) | (self.cursor[0] & 0xffff))
        assert message in (0x204, 0x205)
        self.events.extend(("post", int(message == 0x204)))
        self.result(0)  # The original updates its flag regardless of PostMessageA's return.

    def read_reference(self, *_):
        self.result(self.get("Q", self.args()[0] + 8)[0])

    def pointer_pair(self, address, wrapper):
        self.put("2Q", address, wrapper, self.wrapper_owners.get(wrapper, 0))

    def read_inventory(self, *_):
        target, bridge, handle, _ = self.args()
        assert bridge == self.bridge and handle == 1
        self.pointer_pair(target, self.inventory if self.step.inventory else 0)

    def read_health(self, *_):
        bridge, handle, *_ = self.args()
        assert bridge == self.bridge and handle == 1
        self.float_result(self.step.health)

    def read_stack(self, *_):
        target, bridge, handle, index = self.args()
        assert bridge == self.bridge + 8 and handle == 2 and 0 <= index < 9
        self.pointer_pair(target, self.stacks[index] if self.step.slot(index) != MISSING else 0)

    def read_selected(self, *_):
        bridge, handle, *_ = self.args()
        assert bridge == self.bridge + 8 and handle == 2
        self.result(uint32(self.step.selected))

    def select_slot(self, *_):
        bridge, handle, slot, _ = self.args()
        assert bridge == self.bridge + 8 and handle == 2 and 0 <= slot <= 8
        self.events.extend(("select", slot))

    def read_item(self, *_):
        target, bridge, handle, _ = self.args()
        assert bridge == self.bridge + 16 and 3 <= handle < 12
        self.pointer_pair(target, self.items[handle - 3])

    def stack_slot(self):
        bridge, handle, *_ = self.args()
        assert bridge == self.bridge + 16 and 3 <= handle < 12
        return self.step.slot(handle - 3)

    def read_empty(self, *_):
        self.result(self.stack_slot() == EMPTY)

    def read_first(self, *_):
        self.result(self.stack_slot() in (MODE6, MODE6_FIRST))

    def read_second(self, *_):
        self.result(self.stack_slot() == MODE6)

    def read_id(self, *_):
        bridge, handle, *_ = self.args()
        assert bridge == self.bridge + 24 and 12 <= handle < 21
        self.result(ITEM_IDS[self.revision][self.step.slot(handle - 12)])

    def scan(self, *_):
        _, inventory, index, _ = self.args()
        assert inventory == self.inventory
        assert index == len(self.scanned) < 9
        self.scanned.append(index)
        self.events.extend(("scan", index))

    def schedule(self, *_):
        queue, key, down, delay = self.args()
        assert queue == self.events_queue and key in (2, *range(0x31, 0x3a))
        assert self.get("I", self.reg(UC_X86_REG_RSP) + 0x28) == (1,)
        self.scheduled.append((delay, key, down & 0xff))
        if key == 2:
            self.events.extend(("right", down & 0xff, delay))
        else:
            assert (down & 0xff) == 1
            self.events.extend(("slot", key - 0x31, delay))

    def random(self, *_):
        assert self.args()[0] == self.module + 0x98
        self.draws += 1

    def call(self, entry, rdx=0, r8=0, r9=0):
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module),
                                (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8), (UC_X86_REG_R9, r9)):
            self.set(register, value)
        self.cpu.emu_start(entry, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, (self.step.name, hex(self.reg(UC_X86_REG_RIP)))

    def construct(self):
        self.cpu.mem_write(self.module, bytes([0xcc]) * 0xab0)
        self.next_alloc = self.module + 0x9000
        self.call(0x44820)
        assert self.get("Q", self.module)[0] == 0x46be20
        assert self.get("Q", self.module + 0x98)[0] == 0x467628
        assert self.get("i3B", self.module + 0x80) == (0, 1, 1, 0)
        assert self.get("Qi", self.module + 0x88) == (3, 0)
        assert self.get("Q2d", self.module + 0xa68) == (0, 0.0, 1.0)
        begin, end, limit = self.get("3Q", self.module + 0x60)
        assert end == limit == begin + 4 and self.get("i", begin) == (1,)
        label = self.get("Q", self.module + 0x18)[0]
        assert bytes(self.cpu.mem_read(label, len(self.display_name) + 1)) == self.display_name.lower() + b"\0"
        words = self.get("624I", self.module + 0xa8)
        assert words[0] == self.seed
        for index, (previous, word) in enumerate(zip(words, words[1:]), 1):
            assert word == uint32(1812433253 * (previous ^ (previous >> 30)) + index)

    def prepare_phase(self):
        step = self.step
        for index, wrapper in enumerate((self.player, self.objects, self.window)):
            self.put("Q", self.references + index * 8, wrapper if step.references & (1 << index) else 0)
        self.put("Q", self.context + 0x50, step.now)
        self.put("B", self.context + 0x64, step.interactable)
        self.pointer_pair(self.player + 0x28, self.inventory if step.inventory and not self.cold else 0)
        if self.cold:
            health = FLOAT_MAX
        else:
            health = 20.0 if step.health != step.health else max(0.0, step.health)
        self.put("f", self.player + 0xfc, health)
        self.put("i", self.inventory + 0x478, -1 if self.cold else step.selected)
        for index, (stack, item) in enumerate(zip(self.stacks, self.items, strict=True)):
            kind = step.slot(index)
            stack_pair = self.inventory + 0x38 + 16 * index
            self.pointer_pair(stack_pair, stack if kind != MISSING and not self.cold else 0)
            self.pointer_pair(stack + 0x28, 0 if self.cold else item)
            self.put("B", stack + 0x57, 0xff if self.cold else kind == EMPTY)
            self.put("B", stack + 0x54, 0xff if self.cold else kind == MODE6)
            self.put("i", item + 0x24, -1 if self.cold or kind < 0 else ITEM_IDS[self.revision][kind])
            self.put("B", item + 0x59, 0xff if self.cold else kind == MODE3)

    def run(self, step):
        self.step = step
        # The stage's tick time and the scheduler's monotonic clock are independent inputs.
        self.now = step.now + 100
        self.events, self.scheduled, self.scanned = [], [], []
        self.draws = 0
        rng_index = 0 if step.operation == CONSTRUCT else self.get("Q", self.module + 0xa68)[0]
        self.put("3Q", self.events_queue + 0x18, self.event_records, self.event_records, self.event_records + 0x400)
        self.put("Q", 0x4a4ec0, self.window_handle if step.window else 0)
        self.put("i6ii", self.config + 0x440, step.action_keys[0], step.repeat_delay,
                 *step.action_keys[1:], step.threshold)
        if step.operation == CONSTRUCT:
            self.construct()
        elif step.operation == KEY:
            self.call(0x9ea00, uint32(step.key), step.was_down, step.pressed)
            self.events.extend(("key", self.reg(UC_X86_REG_RAX) & 0xff))
        elif step.operation == PHASE:
            self.prepare_phase()
            self.call(0x9dec0, self.context)
        elif step.operation == RESET:
            self.call(0x9f1b0)
        elif step.operation == POST_RIGHT:
            self.call(0x9eaa0, step.pressed)
        else:
            raise AssertionError(step.operation)
        assert self.get("Q", self.events_queue + 0x20) == (self.event_records + 0x18 * len(self.scheduled),)
        for index, (delay, key, down) in enumerate(self.scheduled):
            expected = ((step.now + 100 + delay) & 0xffffffffffffffff, key, down, 0, 1)
            assert self.get("QIBB2xI", self.event_records + 0x18 * index) == expected
        assert all(self.get("i", owner + 8) == (0,) for owner in self.wrapper_owners.values())
        assert self.get("Q", self.module + 0xa68) == ((rng_index + 2 * self.draws) % 624,)
        state = self.get("3i4xQB3xIBB", self.module + 0xa80)
        return " ".join(map(str, (*state, *self.events, "end")))


def cases():
    def key(name, mode, **options):
        return Step(name, KEY, key=ACTION_KEYS[mode - 1], **options)

    yield Step("initial constructor state", CONSTRUCT)
    yield Step("idle")
    yield Step("unbound key", KEY, key=99)
    yield key("mode 1 press", 1)
    yield Step("unbound key retains pending action", KEY, key=99)
    yield key("repeated press clears pending action", 1, was_down=True)
    yield key("mode 3 press", 3)
    yield key("release clears pending action", 3, pressed=False, was_down=True)
    yield key("duplicate binding prioritizes 2 over 1", 1, action_keys=(11, 11, 11, 11, 11, 11))
    yield key("duplicate binding prioritizes 1 over 3", 1, action_keys=(11, 12, 11, 11, 11, 11))
    yield key("duplicate binding prioritizes 3 over 4", 3, action_keys=(11, 12, 13, 13, 13, 13))
    yield key("duplicate binding prioritizes 4 over 5", 4, action_keys=(11, 12, 13, 14, 14, 14))
    yield key("duplicate binding prioritizes 5 over 6", 5, action_keys=(11, 12, 13, 14, 15, 15))
    yield Step("reset between key cases", RESET)

    for action in range(1, 7):
        for selected in (0, action - 1, 8):
            yield Step(f"constructor before mode {action}, selected {selected}", CONSTRUCT)
            yield key(f"queue mode {action}, selected {selected}", action)
            yield Step(f"dispatch mode {action}, selected {selected}", selected=selected)
            yield Step(f"completed mode {action} is idle", selected=selected, now=3000)

    yield Step("constructor before selective scan", CONSTRUCT)
    yield key("request alternate mode 2 match", 2)
    yield Step("missing and empty stacks precede alternate mode 2 match",
               slots=(MISSING, EMPTY, MODE3, MODE2_ALT, MODE2), selected=8)
    yield key("request second match after prior switch", 3)
    yield Step("saved slot survives second switch", selected=3, slots=(MODE3,))
    yield key("request mode 2 without matching item", 2)
    yield Step("scan all nine hotbar slots and retain request", slots=(OTHER, EMPTY, MISSING, MODE3))
    yield Step("missing inventory preserves request", inventory=False)
    yield Step("match in last hotbar slot", slots=(OTHER,) * 8 + (MODE2,), selected=3)
    yield key("request switch with selected slot outside hotbar", 2)
    yield Step("invalid previous slot does not schedule a hotbar key", selected=9)
    yield key("request switch with unknown selected slot", 2)
    yield Step("negative previous slot does not schedule a hotbar key", selected=-1)

    for references in (6, 5, 3, 0, 7):
        yield key(f"request with context mask {references}", 2)
        yield Step(f"phase with context mask {references}", references=references,
                   interactable=references != 7)

    yield Step("constructor before fixed cooldown", CONSTRUCT)
    yield key("request first fixed cooldown action", 4)
    yield Step("same slot establishes fixed cooldown", selected=3, now=1000)
    yield key("queue the next fixed cooldown action", 4)
    yield Step("fixed cooldown holds one tick before deadline", selected=3, now=2649)
    yield Step("fixed cooldown permits deadline equality", selected=3, now=2650)
    yield key("reset and cooldown are independent", 4)
    yield Step("reset keeps cooldown", RESET)
    yield key("request after cooldown reset", 4)
    yield Step("reset keeps prior deadline active", selected=3, now=4299)
    yield Step("changed slot takes fixed action branch", selected=8, now=4300)

    for health, threshold in ((-50, 1), (float("-inf"), 0), (0, 0), (9.5, 10), (10, 10),
                              (19, 19), (float("nan"), 19), (float("nan"), 20), (30, 20), (0, -1)):
        yield Step(f"constructor before health {health}, threshold {threshold}", CONSTRUCT)
        yield key(f"queue health {health}, threshold {threshold}", 6)
        yield Step(f"check health {health}, threshold {threshold}", health=health, threshold=threshold,
                   slots=(MODE6_FIRST, MODE6), selected=8)
    yield key("request low-health action", 6)
    yield Step("low-health match requires both predicates", slots=(MODE6_FIRST,))
    yield Step("low-health request retries once match arrives", slots=(MODE6,), selected=0, now=1000)
    yield key("request low-health repeat", 6)
    yield Step("low-health cooldown retains queued action", slots=(MODE6,), selected=0, now=1001)
    yield Step("low-health cooldown expires", slots=(MODE6,), selected=0, now=1200)

    for delay in (-200, -25, 0, 24, 25, 26, 75, 100, 101, 1000, 2147483647):
        yield Step(f"constructor before delay {delay}", CONSTRUCT)
        yield key(f"request repeat delay {delay} without switch", 1)
        yield Step(f"repeat delay {delay} without switch", repeat_delay=delay)
        yield key(f"request repeat delay {delay} with switch", 1)
        yield Step(f"repeat delay {delay} with switch", repeat_delay=delay, selected=8)

    yield Step("begin direct right hold", POST_RIGHT)
    yield Step("missing window leaves held flag as-is", POST_RIGHT, pressed=False, window=False)
    yield key("request before interactive context loss", 2)
    yield Step("interactive context loss posts held release", interactable=False)
    yield Step("begin hold before loss of window", POST_RIGHT)
    yield Step("reset clears held flag despite missing window", RESET, window=False)
    yield Step("failed initial hold leaves flag clear", POST_RIGHT, window=False)
    yield Step("reset without held flag does not post", RESET)

    yield Step("constructor before MT index wrap", CONSTRUCT)
    for tick in range(160):
        yield key(f"request across MT index wrap {tick}", 2)
        yield Step(f"dispatch across MT index wrap {tick}", selected=8, now=3000 + tick)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    steps = tuple(cases())
    for path in args.images:
        raw = path.read_bytes()
        revision, = struct.unpack_from("<i", raw, 0x49e208)
        for seed in (0, 0xdeadbeef):
            native_input = "\n".join(step.native_line(revision) for step in steps)
            native = subprocess.run(
                [str(args.native.resolve())], check=True, capture_output=True, text=True,
                input=f"{revision} {seed}\n{native_input}\n",
            )
            results = native.stdout.splitlines()
            for indirect in (False, True):
                for cold in (False, True):
                    sample = Module26Sample(raw, seed, indirect, cold)
                    for step, actual in zip(steps, results, strict=True):
                        original = sample.run(step)
                        assert actual == original, (path, seed, indirect, cold, step.name, actual, original)
        print(f"{path}: {len(steps)} transitions across two seeds, both reference paths and cache states")


if __name__ == "__main__":
    main()
