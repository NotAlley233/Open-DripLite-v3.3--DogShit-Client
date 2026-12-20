"""Replay module 40 entity filtering and color priority in both original images."""

import argparse
import sys
import math
from itertools import product
from pathlib import Path

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R13, UC_X86_REG_R15, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RCX,
    UC_X86_REG_RDI, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM10,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_queue_differential import QueueSample

FIXED = (0.125, 0.25, 0.375)
DYNAMIC = (0.25, 0.375, 0.5)
OTHER = (0.375, 0.5, 0.625)
FRIEND = (0.5, 0.625, 0.75)
TEAM = (0.625, 0.75, 0.875)
RELATED = (0.75, 0.875, 1.0)
FIREBALL = (0.875, 1.0, 0.125)


class PolicySample(QueueSample):
    fixture_name = b"Al"
    fixture_name_key = 2453
    entity_bridge = QueueSample.base + 0xf100
    player = QueueSample.base + 0xf200
    entity = QueueSample.base + 0xf400
    fireball = QueueSample.base + 0xf600
    provider = QueueSample.base + 0xf800
    exclusion = QueueSample.base + 0xf900
    named_list = QueueSample.base + 0xfb00
    records = QueueSample.base + 0xfc00
    name_wrapper = QueueSample.base + 0xfd00
    name = QueueSample.base + 0xfd40
    name_node = QueueSample.base + 0xfd80
    bucket = QueueSample.base + 0xfe00
    bucket_before = QueueSample.base + 0xfe20
    bucket_node = QueueSample.base + 0xfe40

    def __init__(self, data):
        super().__init__(data)
        self.put("3Q", self.hud + 0x98, self.records, self.records, self.records + 0x100)
        self.put("Q", self.entity_bridge, self.vtable)
        self.put("Q", self.context + 0x18, self.context + 0x100)
        self.put("Q", self.context + 0x100, self.player)
        self.put("f", self.context + 0x58, 0.5)
        self.put("3d", self.player + 0x170, 0, 0, 0)
        self.put("Q", self.player + 8, 1)
        self.put("2Q", self.entity, self.entity_bridge, 2)
        self.put("6d", self.entity + 0x140, 3, 0, 0, 2, 0, 0)
        self.put("2Q", self.fireball, self.entity_bridge, 3)
        self.put("6d", self.fireball + 0x140, 31, 0, 0, 32, 0, 0)
        self.put("B", self.fireball + 0x198, 1)
        self.put("Q", 0x49ee00, self.provider)
        self.put("Q", 0x49ecd8, self.exclusion)
        self.put("Q", 0x49eaa0, self.named_list)

        # Supply the original lookups with one name node and one exclusion bucket.
        self.put("Q", self.entity + 0x78, self.name_wrapper)
        self.put("Q", self.name_wrapper + 0x10, self.name)
        self.cpu.mem_write(self.name, self.fixture_name + b"\x00")
        self.put("Q", self.entity + 0xe8, 0x134)
        self.put("Q", self.exclusion + 0x160, self.bucket)
        self.put("Q", self.exclusion + 0x168, 1)
        self.put("Q", self.bucket, self.bucket_before)
        self.put("Q", self.bucket_before, self.bucket_node)
        self.put("3Q", self.bucket_node, 0, 0x134, 0x134)
        self.put("3Q", self.name_node, 0, 0, self.named_list + 0x20)
        self.put("Q", self.name_node + 0x20, self.fixture_name_key)
        self.stub(0x464420, self.name_length)

        def hook(slot, callback):
            address = 0x200 + slot
            self.put("Q", self.vtable + slot, address)
            self.stub(address, callback)
        hook(0xc0, self.same)
        hook(0xe8, lambda *_: self.answer("team-object", self.team_object))
        hook(0xf0, lambda *_: self.answer("team-method", self.team_method))
        hook(0xf8, lambda *_: self.answer("invisible-to", self.invisible_to_local))
        hook(0x138, lambda *_: self.answer("removed", self.removed))
        hook(0x148, lambda *_: self.answer("type", self.is_player))
        hook(0x1c8, lambda *_: self.answer("id", self.entity_id & 0xffffffff))
        hook(0x1e0, lambda *_: self.health_value("maximum-health", self.maximum_health))
        hook(0x1e8, lambda *_: self.health_value("health", self.health))
        hook(0x1f0, lambda *_: self.health_value("absorption", self.absorption))
        hook(0x390, self.dynamic)
        for address, label in ((0x3e750, "provider"), (0x535b0, "exclusion"), (0x28940, "named")):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, label=label: self.calls.append(label),
                              begin=address, end=address)

    def name_length(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.name
        self.set(UC_X86_REG_RAX, len(self.fixture_name))

    def answer(self, label, value):
        self.calls.append(label)
        self.set(UC_X86_REG_RAX, value)

    def same(self, *_):
        self.answer("self", self.reg(UC_X86_REG_RDX) == self.reg(UC_X86_REG_R8))

    def health_value(self, label, value):
        self.calls.append(label)
        self.float_result(value)

    def clear_derived(self):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.entity)
        self.cpu.emu_start(0x31740, self.exit, count=256)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def player_esp_flags(self, invisible):
        self.calls = []
        self.invisible_to_local = invisible
        self.put("Q", self.list, self.entity)
        stack = self.stack - 0x100
        for register, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_RDI, self.entity),
                                (UC_X86_REG_RBP, self.context + 0x100), (UC_X86_REG_R13, self.context),
                                (UC_X86_REG_R15, self.list)):
            self.set(register, value)
        self.cpu.emu_start(0xa91a2, 0xa933c, count=256)
        assert self.reg(UC_X86_REG_RIP) == 0xa933c
        return self.get("B", stack + 0x43)[0], self.get("B", stack + 0x47)[0]

    def player_esp_health(self, current, maximum, absorption, cold=False):
        self.calls = []
        self.health, self.maximum_health, self.absorption = current, maximum, absorption
        sentinel, = self.get("I", 0x46c758)
        if cold:
            self.put("3I", self.entity + 0xf8, sentinel, sentinel, sentinel)
        self.put("Q", self.list, self.entity)
        stack = self.stack - 0x100
        self.set(UC_X86_REG_RSP, stack)
        self.set(UC_X86_REG_R15, self.list)
        self.set(UC_X86_REG_XMM10, sentinel)
        self.cpu.emu_start(0xa9469, 0xa95b8, count=1000)
        assert self.reg(UC_X86_REG_RIP) == 0xa95b8
        return tuple(self.get("f", stack + offset)[0] for offset in (0x4c, 0x6c, 0x48))

    def dynamic(self, *_):
        self.calls.append("dynamic")
        self.put("3f", self.reg(UC_X86_REG_RCX), *DYNAMIC)

    def player_esp_vitality(self, health):
        # Run the player ESP loop through eligibility, stopping before the rest of its capture.
        self.calls = []
        self.removed = False
        self.health = health
        sentinel, = self.get("I", 0x46c758)
        self.put("B", self.entity + 0x18d, 255)
        self.put("I", self.entity + 0xfc, sentinel)
        self.put("Q", self.list, self.entity)
        self.set(UC_X86_REG_R15, self.list)
        self.set(UC_X86_REG_RBP, self.list + 16)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_XMM10, sentinel)
        available, exhausted = 0xa8ef0, 0xaa3ba
        stop = self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.cpu.emu_stop(),
                                 begin=exhausted, end=exhausted)
        try:
            self.cpu.emu_start(0xa8e2d, available, count=256)
        finally:
            self.cpu.hook_del(stop)
        assert self.calls == ["removed", "health"], self.calls
        return self.reg(UC_X86_REG_RIP)

    def snapshot(self, *, mode=2, is_player=True, fixed=False, related=False, ids=(-1,) * 6,
                 actor_id=42, cached_id=42, show_fireballs=False, friends=False, hide_friend=False,
                 color_friend=False, exclusion_active=False, hide_excluded=False, excluded=False,
                 use_team_object=False, use_team_method=False, team_object=False, team_method=False,
                 color_team=False, hide_team=False, cached_team=255, removed=False, active_status=0,
                 health=20, same=False, x=3):
        self.calls = []
        self.team_object, self.team_method = team_object, team_method
        self.removed, self.is_player, self.entity_id, self.health = removed, is_player, actor_id, health
        self.put("6i", self.provider + 0x94, *ids[::-1])
        if cached_id is not None:
            self.put("i", self.entity + 0xe0, cached_id)
        self.put("B", self.entity + 0x196, 255)
        if cached_team is not None:
            self.put("B", self.entity + 0x19f, cached_team)
        if active_status is not None:
            self.put("B", self.entity + 0x18d, active_status)
            self.put("f", self.entity + 0xfc, self.get("f", 0x46cdf0)[0])
        self.put("d", self.entity + 0x140, x)
        self.put("Q", self.entity + 8, 1 if same else 2)
        self.put("Q", self.exclusion + 0x178, int(excluded))
        self.put("Q", self.named_list + 0x18, self.name_node if friends else self.named_list + 0x20)
        self.put("ii", self.config + 0x528, mode, 10)
        for offset, value in ((0x534, show_fireballs), (0x544, fixed), (0x618, exclusion_active),
                              (0x624, hide_excluded), (0x684, related), (0x695, color_friend),
                              (0x6a4, hide_friend), (0x6a8, use_team_object), (0x6a9, use_team_method),
                              (0x6aa, color_team), (0x6b8, hide_team)):
            self.put("B", self.config + offset, value)
        for offset, color in ((0x538, FIREBALL), (0x548, FIXED), (0x554, OTHER), (0x688, RELATED),
                              (0x698, FRIEND), (0x6ac, TEAM)):
            self.put("3f", self.config + offset, *color)
        for index, entity in enumerate((self.entity if is_player else 0, self.entity, self.fireball)):
            container = self.context + 0x140 + index * 0x20
            self.put("Q", self.context + 0x38 + index * 8, container)
            start = self.list + index * 0x20
            self.put("2Q", container, start, start + (16 if entity else 0))
            self.put("Q", start, entity)
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud)
        self.set(UC_X86_REG_RDX, self.context)
        self.cpu.emu_start(0xb3e40, self.exit, count=20000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        end, = self.get("Q", self.hud + 0xa0)
        return tuple(self.get("3f", address + 0x30) for address in range(self.records, end, 64))


def replay(s):
    combinations = 0
    for flags in product((False, True), repeat=14):
        (fixed, related, matching, friends, hide_friend, color_friend, exclusion_active, hide_excluded,
         excluded, use_team_object, use_team_method, team_object, team_method, color_team) = flags
        ids = (42 if matching else 79, -1, -1, -1, -1, -1)
        kwargs = dict(fixed=fixed, related=related, ids=ids, friends=friends, hide_friend=hide_friend,
                      color_friend=color_friend, exclusion_active=exclusion_active, hide_excluded=hide_excluded,
                      excluded=excluded, use_team_object=use_team_object, use_team_method=use_team_method,
                      team_object=team_object, team_method=team_method, color_team=color_team)
        is_excluded = exclusion_active and hide_excluded and excluded
        is_hidden = friends and hide_friend
        is_team = (use_team_object and team_object) or (use_team_method and team_method)
        color = FIXED if fixed else DYNAMIC
        if friends and color_friend:
            color = FRIEND
        elif is_team and color_team:
            color = TEAM
        elif related and matching:
            color = RELATED
        for hide_team in (False, True):
            actual = s.snapshot(hide_team=hide_team, **kwargs)
            show = not (is_excluded or is_hidden or is_team and hide_team)
            assert actual == ((color,) if show else ()), (flags, hide_team, actual, color)
            calls = ["provider", "self", "type"]
            if exclusion_active and hide_excluded:
                calls.append("exclusion")
            if not is_excluded:
                calls.append("named")
            if not is_excluded and not is_hidden:
                if use_team_object:
                    calls.append("team-object")
                if use_team_method:
                    calls.append("team-method")
                if show and not fixed:
                    calls.append("dynamic")
                assert s.get("B", s.entity + 0x19f) == (int(is_team),)
            assert s.calls == calls, (flags, hide_team, s.calls, calls)
            combinations += 1
    edge_cases = 0
    for populated in product((False, True), repeat=6):
        ids = tuple(index + 50 if enabled else -1 for index, enabled in enumerate(populated))
        selected = next((identity for identity in ids if identity != -1), -1)
        for is_player, enabled, entity_id in product((False, True), (False, True), range(50, 56)):
            actual = s.snapshot(is_player=is_player, fixed=True, related=enabled, ids=ids, cached_id=-1,
                                actor_id=entity_id)
            fallback = FIXED if is_player else OTHER
            expected = RELATED if enabled and entity_id == selected else fallback
            assert actual == (expected,), (populated, entity_id, actual, expected)
            assert s.calls.count("id") == 1
            assert s.get("i", s.entity + 0xe0) == (entity_id,)
            edge_cases += 1
    for is_player, enabled in product((False, True), repeat=2):
        assert s.snapshot(is_player=is_player, fixed=True, related=enabled, cached_id=-1,
                          actor_id=-1) == (RELATED,)
        edge_cases += 1
    assert s.snapshot(related=False, cached_id=-1, actor_id=-1, exclusion_active=True, hide_excluded=True,
                      excluded=True) == ()
    assert s.calls == ["provider", "self", "type", "id", "exclusion"]
    assert s.snapshot(related=True, ids=(41,) + (-1,) * 5, cached_id=None, actor_id=41) == (RELATED,)
    assert s.calls.count("id") == 1
    s.clear_derived()
    assert s.get("i", s.entity + 0xe0) == (41,)
    assert s.snapshot(related=True, ids=(41,) + (-1,) * 5, cached_id=None, actor_id=42) == (RELATED,)
    assert "id" not in s.calls
    edge_cases += 3

    for expected_team in (False, True):
        options = dict(use_team_object=True, use_team_method=True, team_object=expected_team, color_team=True)
        expected = TEAM if expected_team else DYNAMIC
        assert s.snapshot(**options) == (expected,)
        assert [call for call in s.calls if call.startswith("team-")] == ["team-object", "team-method"]
        s.put("B", s.entity + 0x1a0, 255)
        s.team_object = s.team_method = not expected_team
        assert s.player_esp_flags(True) == (1, int(expected_team))
        assert s.calls == ["invisible-to"]
        s.clear_derived()
        assert s.player_esp_flags(False) == (1, int(expected_team))
        assert not s.calls
        assert s.snapshot(cached_team=None, color_team=True) == (expected,)
        assert not any(call.startswith("team-") for call in s.calls)
        edge_cases += 4

    s.put("BB", s.entity + 0x19f, 255, 255)
    assert s.player_esp_flags(False) == (0, 0) and s.calls == ["invisible-to"]
    assert s.snapshot(cached_team=None, use_team_object=True, team_object=True, color_team=True) == (DYNAMIC,)
    assert not any(call.startswith("team-") for call in s.calls)
    edge_cases += 2
    for is_player, mode, fireball_enabled, cached_team, hide in product((False, True), range(3),
                                                                      (False, True), (0, 1), (False, True)):
        actual = s.snapshot(is_player=is_player, mode=mode, show_fireballs=fireball_enabled, hide_team=hide,
                            cached_team=cached_team, use_team_object=True, use_team_method=True, color_team=True)
        show = (mode == 2 or (mode == 0 and is_player) or (mode == 1 and not is_player))
        if is_player and hide and cached_team:
            show = False
        rgb = (TEAM if cached_team else DYNAMIC) if is_player else OTHER
        expected = ((rgb,) if show else ()) + ((FIREBALL,) if fireball_enabled else ())
        assert actual == expected, (is_player, mode, fireball_enabled, cached_team, hide, actual, expected)
        assert all(not call.startswith("team-") for call in s.calls)
        edge_cases += 1
    for removed, health, cache in product((False, True), (20, 0, -3, float("nan")), (0, 1, 255)):
        actual = s.snapshot(removed=removed, health=health, active_status=cache)
        show = cache == 0 or (cache == 255 and not removed and (math.isnan(health) or health > 0))
        assert actual == ((DYNAMIC,) if show else ()), (removed, health, cache, actual)
        calls = ["provider"]
        if cache == 255:
            calls += ["removed"] if removed else ["removed", "health"]
        if show:
            calls += ["self", "type", "named", "dynamic"]
        assert s.calls == calls, (removed, health, cache, s.calls)
        edge_cases += 1

    for health, available, cached in ((20, True, 20), (0, False, 0), (-3, False, 0), (float("nan"), True, 20)):
        assert s.player_esp_vitality(health) == (0xa8ef0 if available else 0xaa3ba)
        assert s.get("B", s.entity + 0x18d) == (not available,)
        assert s.get("f", s.entity + 0xfc) == (cached,)
        assert s.snapshot(removed=available, health=0 if available else 20, active_status=None) == (
            (DYNAMIC,) if available else ())
        assert "removed" not in s.calls and "health" not in s.calls, s.calls
        edge_cases += 1

    assert s.snapshot(x=10) == (DYNAMIC,)
    assert s.snapshot(x=10.01) == () and s.calls[-1] == "dynamic"
    assert s.snapshot(same=True) == () and s.calls == ["provider", "self"]
    assert s.snapshot(same=True, active_status=255) == () and s.calls == ["provider", "removed", "health", "self"]
    assert s.snapshot(mode=1, active_status=255) == () and s.calls == ["provider", "removed", "health", "self", "type"]
    reads = ["absorption", "health", "maximum-health"]
    assert s.player_esp_health(13, 16, 2.5, cold=True) == (13, 16, 2.5) and s.calls == reads
    s.clear_derived()
    assert s.player_esp_health(9, 42, 7) == (13, 16, 2.5) and not s.calls
    assert s.player_esp_health(24, math.nan, math.nan, cold=True) == (20, 20, 0) and s.calls == reads
    assert s.get("3f", s.entity + 0xf8) == (20, 24, 0)
    assert s.player_esp_health(-7, 12, -5, cold=True) == (0, 12, 0) and s.calls == reads
    return combinations, edge_cases + 9


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("legacy", type=Path)
    parser.add_argument("modern", type=Path)
    args = parser.parse_args()
    for path in (args.legacy, args.modern):
        combinations, edge_cases = replay(PolicySample(path.read_bytes()))
        print(f"{path}: {combinations:,} filter and color combinations, {edge_cases:,} edge cases")


if __name__ == "__main__":
    main()
