"""Replay the original radar roster, middle-click producer, and outbound ring."""

import argparse
import ctypes
import struct
import sys
from pathlib import Path
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R14, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_queue_differential import QueueSample, native_trace


def key(name):
    value = 0
    for byte in name.split(b'\0', 1)[0]:
        value = (31 * value + ((byte if byte < 128 else byte - 256) ^ 13)) % (1 << 64)
    return value


class RosterSample(QueueSample):
    entity, pair, wrapper, name = (QueueSample.objects + offset for offset in (0, 0x200, 0x220, 0x260))
    module, hit, hit_vt, bridge = (QueueSample.objects + offset for offset in (0x400, 0x500, 0x600, 0x800))
    channel = QueueSample.base + 0x50000

    def __init__(self, data):
        super().__init__(data)
        self.calls = 0
        self.toggled = []
        self.put('Q', self.pair, self.entity)
        self.put('Q', self.entity + 0x78, self.wrapper)
        self.put('Q', self.wrapper + 0x10, self.name)
        self.put('Q', 0x465670, self.base + 24)
        self.cpu.mem_map(self.channel, 0x21000)
        self.put('Q', self.base + 24, self.base + 32)
        self.put('Q', self.base + 32, self.channel)
        self.stub(0x4226a0, self.allocate)
        self.stub(0x422710, lambda *_: None)
        self.stub(0x464420, self.length)
        self.stub(0x4643c0, self.copy)
        self.stub(0x4643e0, self.fill)
        self.stub(0x464400, self.compare)
        self.stub(0x29860, self.format_notice)
        self.stub(0x29890, self.submit_notice)
        for offset in (0x160, 0x170, 0x180):
            self.put('Q', self.queue + offset, self.objects + 0x350)
        self.put('Q', self.window + 0xc0, self.hit)
        self.put('Q', self.hit, self.hit_vt + 0x100)
        self.put('Q', self.hit_vt + 0x100, self.hit_vt)
        self.put('I', self.hit + 0x44, 2)
        self.put('Q', 0x48d9b8, self.exit + 0x100)
        self.stub(self.exit + 0x100, self.mouse)
        self.put('Q', self.hit_vt + 0x18, self.exit + 0x110)
        self.stub(self.exit + 0x110, lambda *_: self.set(UC_X86_REG_RAX, self.target))
        self.put('Q', self.bridge, self.vtable)
        self.put('Q', self.vtable + 0x148, self.exit + 0x120)
        self.stub(self.exit + 0x120, lambda *_: self.set(UC_X86_REG_RAX, self.is_player))
        self.put('Q', self.vtable + 0x58, self.exit + 0x130)
        self.stub(self.exit + 0x130, lambda *_: self.put('2Q', self.reg(UC_X86_REG_RCX), self.wrapper, 0))
        self.stub(0xeb0b0, lambda *_: self.set(UC_X86_REG_RAX, self.bridge))
        self.put('Q', 0x469a68, self.exit + 0x140)
        self.stub(self.exit + 0x140, lambda *_: None)
        self.call(0x28c50)
        self.roster, = self.get('Q', 0x49eaa0)

    def length(self, *_):
        data = bytes(self.cpu.mem_read(self.reg(UC_X86_REG_RCX), 512))
        self.set(UC_X86_REG_RAX, data.index(0))

    def copy(self, *_):
        address, size = self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8)
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), bytes(self.cpu.mem_read(address, size)))

    def fill(self, *_):
        byte = self.reg(UC_X86_REG_RDX) & 255
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), bytes([byte]) * self.reg(UC_X86_REG_R8))

    def compare(self, *_):
        left = self.string(self.reg(UC_X86_REG_RCX))
        right = self.string(self.reg(UC_X86_REG_RDX))
        self.set(UC_X86_REG_RAX, int(left != right))

    def format_notice(self, *_):
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), self.string(self.reg(UC_X86_REG_R8)) + b'\0')

    def submit_notice(self, *_):
        color, = self.get('I', self.reg(UC_X86_REG_RDX))
        self.toggled.append((color, self.string(self.reg(UC_X86_REG_R9))))

    def mouse(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 4
        self.calls += 1
        self.set(UC_X86_REG_RAX, self.mouse_state)

    def call(self, address, rcx=0, rdx=0):
        self.put('Q', self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, rcx)
        self.set(UC_X86_REG_RDX, rdx)
        self.cpu.emu_start(address, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        return self.reg(UC_X86_REG_RAX) & 255

    def apply(self, address, name):
        self.cpu.mem_write(self.name, name + b'\0')
        return self.call(address, self.pair)

    def keys(self):
        def run(node):
            if node:
                left, right = self.get('2Q', node)
                yield from run(left)
                yield self.get('Q', node + 0x20)[0]
                yield from run(right)
        return list(run(self.get('Q', self.roster + 0x20)[0]))

    def sizes(self):
        return (self.get('Q', self.roster + 0x28)[0], self.get('Q', self.roster + 0x10)[0])

    def event(self, index):
        address = self.channel + 0x10210 + index * 0x408
        tag, size = self.get('B3xI', address)
        return tag, bytes(self.cpu.mem_read(address + 8, size))

    def index(self):
        return self.get('I', self.channel + 0x10208)[0]

    def phase(self, state, enabled=True, ready=True, kind=2, target=True, is_player=True):
        self.mouse_state = state
        self.target = 0x7777 if target else 0
        self.is_player = is_player
        self.put('B', self.config + 0x694, enabled)
        if ready is not None:
            self.put('B', self.context + 0x64, ready)
        self.put('I', self.hit + 0x44, kind)
        return self.call(0x85f10, self.module, self.context)


CASES = (b'', b'Al', b'al', b'Abc', b'abcd', b'abcde', b'abcdef', b'abcdefg', b'Z' * 32,
         b'Z' * 33, b'\xc0\x80', b'\xc3\xa9', b'\xed\xa0\xbd\xed\xb8\x80', b'\x80',
         b'\xff', b' x ', b'x\0yz')


def replay(s):
    assert s.sizes() == (0, 0)
    expected = set()
    for name in CASES:
        assert not s.apply(0x28940, name), name
        index = s.index()
        s.apply(0x28950, name)
        expected.add(key(name))
        assert s.keys() == sorted(expected), (name, s.keys(), expected)
        assert s.apply(0x28940, name), name
        assert s.event(index) == (1, name.split(b'\0', 1)[0] + b'\0')
    assert not s.apply(0x28940, b'AL')
    assert s.apply(0x28940, b'x')
    for name in CASES:
        index = s.index()
        s.apply(0x28ad0, name)
        expected.remove(key(name))
        assert s.keys() == sorted(expected)
        assert not s.apply(0x28940, name)
        assert s.event(index) == (2, name.split(b'\0', 1)[0] + b'\0')
    assert s.sizes() == (0, 0)
    assert key(b'bB') == key(b'cc') == 3520
    s.apply(0x28950, b'bB')
    assert s.apply(0x28940, b'cc') and s.sizes() == (1, 1) and s.keys() == [3520]
    s.apply(0x28ad0, b'cc')
    assert not s.apply(0x28940, b'bB') and s.sizes() == (0, 1)
    s.apply(0x28950, b'bB')
    assert s.sizes() == (1, 2)
    s.apply(0x28950, b'bB')
    assert s.sizes() == (1, 3)
    s.apply(0x28ad0, b'bB')
    assert s.sizes() == (0, 2)
    s.put('2I', s.channel + 0x10208, 63, 2)
    s.apply(0x28950, b'wrap')
    assert s.index() == 0 and s.event(63) == (1, b'wrap\0')
    s.put('I', s.channel + 0x1020c, 1)
    s.apply(0x28ad0, b'wrap')
    assert s.index() == 0 and not s.apply(0x28940, b'wrap')
    s.put('Q', s.base + 24, 0)
    s.apply(0x28950, b'unshared')
    assert s.apply(0x28940, b'unshared')
    s.cpu.mem_write(s.name, b'Latched\0')
    s.toggled = []
    gates = (dict(enabled=False), dict(ready=False), dict(kind=1), dict(target=False), dict(is_player=False))
    for gate in gates:
        previous = s.calls
        s.phase(0x8000, **gate)
        assert s.calls == previous and not s.toggled, gate
    for state in (1, 0x10000, 0x8000, 0x8001):
        s.phase(state)
    assert s.calls == 4 and s.toggled == [(0x3472a2e5, b'Latched')]
    for gate in gates:
        s.phase(0, **gate)
    s.phase(0x8000)
    assert s.calls == 5 and len(s.toggled) == 1
    s.phase(0)
    s.phase(0x8000)
    assert s.calls == 7 and s.toggled[-1] == (0x074a79e4, b'Latched') and len(s.toggled) == 2
    s.call(0x28c90)
    assert s.get('Q', 0x49eaa0) == (0,)


def replay_lifecycle(s):
    s.apply(0x28950, b'bB')
    s.apply(0x28950, b'cc')
    s.apply(0x28ad0, b'absent')
    assert s.sizes() == (1, 2) and s.keys() == [key(b'bB')]
    s.cpu.mem_write(s.name, b'Latched\0')
    s.phase(0)
    s.phase(0x8000)
    assert s.sizes() == (2, 3) and s.get('B', 0x4a4e28) == (1,)
    outbound = ((1, b'bB\0'), (1, b'cc\0'), (2, b'absent\0'), (1, b'Latched\0'))
    assert s.index() == len(outbound)
    assert tuple(s.event(i) for i in range(len(outbound))) == outbound

    for _ in range(2):
        s.call(0x28c90)
        assert s.get('Q', 0x49eaa0) == (0,) and s.get('B', 0x4a4e28) == (1,)
    s.call(0x28c50)
    s.roster, = s.get('Q', 0x49eaa0)
    assert s.sizes() == (0, 0) and not s.apply(0x28940, b'bB')
    assert s.get('B', 0x4a4e28) == (1,) and s.index() == len(outbound)
    assert tuple(s.event(i) for i in range(len(outbound))) == outbound

    s.cpu.mem_write(s.name, b'keep\0')
    s.phase(0x8000)
    s.phase(0, target=False)
    s.phase(0x8000)
    assert s.sizes() == (0, 0) and s.index() == len(outbound)
    s.phase(0)
    assert s.get('B', 0x4a4e28) == (0,)
    s.phase(0x8000)
    assert s.event(len(outbound)) == (1, b'keep\0')
    write_index = s.index()
    for index, tag, name in ((63, 2, b'keep\0'), (0, 1, b'absent\0'), (1, 1, b'bB\0')):
        slot = s.channel + 8 + index * 0x408
        s.put('B3xI', slot, tag, len(name))
        s.cpu.mem_write(slot + 8, name)
    s.put('2I', s.channel, 2, 63)
    s.set(UC_X86_REG_RSP, s.stack)
    s.cpu.emu_start(0x5c15, 0x5c30, count=50000)
    assert s.reg(UC_X86_REG_RIP) == 0x5c30
    assert s.get('2I', s.channel) == (2, 2)
    assert s.index() == write_index
    assert s.sizes() == (1, 1) and s.apply(0x28940, b'keep')
    assert not s.apply(0x28940, b'absent') and not s.apply(0x28940, b'bB')


def replay_interaction_snapshot(s):
    window_ref, frame_time = s.context + 0x100, s.context + 0x180
    foreground, panel = s.window + 0x180, s.window + 0x181
    s.put('Q', 0x466228, foreground)
    s.put('Q', 0x466220, panel)
    s.put('Q', frame_time, 1000)
    s.put('Q', s.window + 0x300 + 0x158, s.exit + 0x150)
    s.stub(0xe8d20, lambda *_: s.set(UC_X86_REG_RAX, window_ref))
    s.stub(s.exit + 0x150, lambda *_: s.set(UC_X86_REG_XMM0, 0x3f800000))
    s.cpu.mem_write(s.name, b'Snapshot\0')

    def refresh():
        s.set(UC_X86_REG_RSI, window_ref)
        s.cpu.emu_start(0x314e1, 0x31515, count=32)
        assert s.reg(UC_X86_REG_RIP) == 0x31515

    def phase(state, expected_permission, expected_calls, expected_changes):
        s.call(0x31530, s.context, frame_time)
        assert s.get('Q', s.context + 8) == (window_ref,)
        assert s.get('B', s.context + 0x64) == (expected_permission,), (
            expected_permission, s.get('3B', window_ref + 0xb0), s.get('2B', foreground))
        s.phase(state, ready=None)
        assert (s.calls, len(s.toggled)) == (expected_calls, expected_changes)

    for address, permitted in ((foreground, 1), (window_ref + 0xb2, 1), (panel, 0)):
        s.put('B', foreground, 1)
        s.put('B', window_ref + 0xb2, 1)
        s.put('B', panel, 0)
        s.put('B', address, 1 - permitted)
        refresh()
        calls, changes = s.calls, len(s.toggled)
        s.put('B', address, permitted)
        phase(0x8000, 0, calls, changes)
        refresh()
        phase(0x8000, 1, calls + 1, changes + 1)
        s.put('B', address, 1 - permitted)
        phase(0, 1, calls + 2, changes + 1)
        refresh()
        phase(0x8000, 0, calls + 2, changes + 1)


def replay_panel_outbound(s):
    def copy_string(*_):
        destination = s.reg(UC_X86_REG_RCX)
        data = bytes(s.cpu.mem_read(s.reg(UC_X86_REG_R8), 512)).split(b'\0', 1)[0] + b'\0'
        assert len(data) <= s.reg(UC_X86_REG_RDX)
        s.cpu.mem_write(destination, data)
        s.set(UC_X86_REG_RAX, 0)

    def copy_bytes(*_):
        size = s.reg(UC_X86_REG_R9)
        assert size <= s.reg(UC_X86_REG_RDX)
        data = bytes(s.cpu.mem_read(s.reg(UC_X86_REG_R8), size))
        s.cpu.mem_write(s.reg(UC_X86_REG_RCX), data)
        s.set(UC_X86_REG_RAX, 0)

    def submit(text):
        s.cpu.mem_write(s.strings, text + b'\0')
        return s.call(0x38ca0, s.list, s.strings)

    for pointer, stub, callback in ((0x48dbc8, 0x150, copy_string),
                                    (0x49e568, 0x160, copy_bytes),
                                    (0x49e570, 0x170, copy_bytes)):
        s.put('Q', pointer, s.exit + stub)
        s.stub(s.exit + stub, callback)
    sequence = 0x49ec40
    indices = s.channel + 0x10208
    ring = s.channel + 0x10210
    untouched = bytes([0xa5]) * 0x408
    s.cpu.mem_write(ring, untouched)
    assert s.get('I', sequence) == (0,)
    assert not submit(b'') and not submit(b' \t\n\v\f\r ')
    assert s.get('I', sequence) == (0,) and s.index() == 0
    assert submit(b' \t first\n\r ')
    payload = struct.pack('<I256s', 1, b'first')
    assert s.index() == 1 and s.event(0) == (4, payload)
    expected = b'\x04' + untouched[1:4] + struct.pack('<I', len(payload)) + payload + untouched[0x10c:]
    assert bytes(s.cpu.mem_read(ring, 0x408)) == expected
    s.apply(0x28950, b'friend')
    s.apply(0x28ad0, b'friend')
    assert s.index() == 3 and s.get('I', sequence) == (1,)
    assert s.event(1) == (1, b'friend\0') and s.event(2) == (2, b'friend\0')

    last_slot = ring + 63 * 0x408
    s.cpu.mem_write(last_slot, untouched)
    s.put('2I', indices, 63, 0)
    assert submit(b'drop')
    assert s.get('2I', indices) == (63, 0) and s.get('I', sequence) == (2,)
    assert bytes(s.cpu.mem_read(last_slot, 0x408)) == untouched
    s.put('I', indices + 4, 1)
    assert submit(b'  ' + b'z' * 260 + b'  ')
    assert s.get('2I', indices) == (0, 1)
    assert s.event(63) == (4, struct.pack('<I256s', 3, b'z' * 255))
    s.put('I', indices + 4, 2)
    s.put('I', sequence, 0xffffffff)
    assert submit(b'wrap')
    assert s.get('I', sequence) == (0,) and s.event(0) == (4, struct.pack('<I256s', 0, b'wrap'))

    def take():
        write, read = s.get('2I', indices)
        assert write == (read + 1) % 64
        raw = bytes(s.cpu.mem_read(ring + read * 0x408, 0x408))
        s.put('I', indices + 4, write)
        return raw

    def overwrite(previous, tag, payload):
        return bytes([tag]) + previous[1:4] + struct.pack('<I', len(payload)) + payload + previous[8 + len(payload):]

    s.put('2I', indices, 0, 0)
    s.cpu.mem_write(ring, bytes(2 * 0x408))
    long_name = b'A' * 300
    s.apply(0x28950, long_name)
    previous_roster = take()
    assert previous_roster == overwrite(bytes(0x408), 1, long_name + b'\0')
    assert submit(b'previous')
    previous_submission = take()
    assert previous_submission == overwrite(bytes(0x408), 4, struct.pack('<I256s', 1, b'previous'))
    for _ in range(2, 64):
        s.apply(0x28950, b'filler')
        take()

    assert s.get('2I', indices) == (0, 0)
    assert submit(b'new')
    assert take() == overwrite(previous_roster, 4, struct.pack('<I256s', 2, b'new'))
    s.apply(0x28ad0, b'B')
    assert take() == overwrite(previous_submission, 2, b'B\0')


def windows_notice_formatter():
    if sys.platform != 'win32':
        return None
    try:
        format_text = ctypes.CDLL('msvcrt.dll').vsprintf_s
    except (OSError, AttributeError):
        return None
    format_text.argtypes = (ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_void_p)
    format_text.restype = ctypes.c_int
    return format_text


def replay_notice_format(data, formatter, executable):
    sample = QueueSample(data)
    title = b'Friends'
    add_tail = b' has been added to your friends list'
    remove_tail = b' has been removed from your friends list'
    resources = ((0x160, title), (0x170, b'%s' + add_tail), (0x180, b'%s' + remove_tail))
    for index, (offset, text) in enumerate(resources):
        wrapper = sample.objects + index * 16
        string = sample.strings + index * 0x80
        sample.put('Q', sample.queue + offset, wrapper)
        sample.put('Q', wrapper + 8, string)
        sample.cpu.mem_write(string, text + b'\0')
    name_address = sample.strings + 0x180
    sample.put('Q', sample.objects + 0x50, name_address)
    queue = sample.take(16)
    calls = []
    trace_steps, trace_expected = [], []

    def format_body(*_):
        buffer = sample.reg(UC_X86_REG_RCX)
        capacity = sample.reg(UC_X86_REG_RDX)
        template = sample.string(sample.reg(UC_X86_REG_R8))
        argument, = sample.get('Q', sample.reg(UC_X86_REG_R9))
        assert (buffer, capacity, argument) == (sample.queue + 0x191, 128, name_address)
        assert template in (b'%s' + add_tail, b'%s' + remove_tail)
        if formatter:
            name = ctypes.create_string_buffer(player_name)
            arguments = (ctypes.c_void_p * 1)(ctypes.addressof(name))
            result_buffer = ctypes.create_string_buffer(capacity)
            result = formatter(result_buffer, capacity, template, arguments)
            body = result_buffer.value
        else:
            body = template % player_name
            result, body = (len(body), body) if len(body) < capacity else (-1, b'')
        calls.append((template, result))
        sample.cpu.mem_write(buffer, body + b'\0')
        sample.set(UC_X86_REG_RAX, result & 0xffffffff)

    sample.put('Q', 0x49e588, sample.exit + 0x200)
    sample.stub(sample.exit + 0x200, format_body)
    cases = 0
    branches = ((True, 0x28a4d, 0x28a9c, 0x3472a2e5, add_tail),
                (False, 0x28bcd, 0x28c1c, 0x074a79e4, remove_tail))
    for added, start, stop, color, suffix in branches:
        for lowercase, length in ((False, 127), (False, 128), (False, 265), (True, 127), (True, 128)):
            player_name = b'N' * (length - len(suffix))
            sample.cpu.mem_write(name_address, player_name + b'\0')
            sample.put('B', sample.config + 0x63d, lowercase)
            sample.put('3Q', sample.queue + 0x98, queue, queue, queue + 16)
            sample.set(UC_X86_REG_RSI, sample.queue)
            sample.set(UC_X86_REG_R14, sample.objects + 0x40)
            # These replay ranges begin inside the roster callbacks at aligned call sites.
            sample.set(UC_X86_REG_RSP, sample.stack - 8)
            sample.now = 1000
            calls.clear()
            sample.cpu.emu_start(start, stop, count=50000)
            assert sample.reg(UC_X86_REG_RIP) == stop
            body = player_name + suffix if length < 128 else b''
            assert calls == [(b'%s' + suffix, len(body) if body else -1)], (length, suffix, calls)
            rendered_title, rendered_body = (title.lower(), body.lower()) if lowercase else (title, body)
            expected = (1000, 1500, 2500, color, 0x20, 0, 1,
                        rendered_title.decode('ascii'), rendered_body.decode('ascii'))
            snapshot = sample.snapshot()
            assert snapshot == [expected], (length, suffix, lowercase, snapshot)
            trace_steps.extend((('reset', 0), ('roster', 1000, added, lowercase, player_name.decode('ascii'))))
            trace_expected.extend(([], snapshot))
            cases += 1

    empty_string = sample.queue + 0x191
    sample.cpu.mem_write(empty_string, b'\0')
    color = 0x3472a2e5
    sample.put('I', sample.objects + 0x60, color)
    for title_pointer, body_pointer in ((0, 0), (empty_string, 0), (0, empty_string)):
        sample.put('3Q', sample.queue + 0x98, queue, queue, queue + 16)
        sample.call(0x29890, 1000, sample.objects + 0x60, title_pointer, body_pointer)
        expected = (1000, 1500, 2500, color, 0x20, 0, int(bool(title_pointer)),
                    '', '' if body_pointer else None)
        assert sample.snapshot() == [expected], (title_pointer, body_pointer, sample.snapshot())
        cases += 1
    if executable:
        for step, expected, actual in zip(trace_steps, trace_expected, native_trace(executable, trace_steps),
                                          strict=True):
            assert actual == expected, (step, expected, actual)
    return cases, len(trace_steps) // 2 if executable else 0


def compare_client(trace):
    cases = (*CASES, b'bB', b'cc')
    result = subprocess.run([str(trace.resolve())], input=''.join(f'{name.hex()}\n' for name in cases),
                            text=True, check=True, capture_output=True)
    assert [int(line) for line in result.stdout.splitlines()] == [key(name) for name in cases]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('legacy', type=Path)
    parser.add_argument('modern', type=Path)
    parser.add_argument('--trace', type=Path)
    parser.add_argument('--notice-trace', type=Path)
    args = parser.parse_args()
    formatter = windows_notice_formatter()
    for image in (args.legacy, args.modern):
        data = image.read_bytes()
        replay(RosterSample(data))
        replay_lifecycle(RosterSample(data))
        replay_interaction_snapshot(RosterSample(data))
        replay_panel_outbound(RosterSample(data))
        print(f'{image}: {len(CASES)} names, tree lifecycle, retained middle-click gating, and outbound tags 1, 2, and 4')
        backend = 'Windows CRT' if formatter else 'synthetic CRT'
        cases, matched = replay_notice_format(data, formatter, args.notice_trace)
        print(f'  {cases} roster notice cases with {backend}')
        if matched:
            print(f'  {matched} roster notices matched the client trace')
    if args.trace:
        compare_client(args.trace)
        print(f'Client: {len(CASES) + 2} roster keys matched')


if __name__ == '__main__':
    main()
