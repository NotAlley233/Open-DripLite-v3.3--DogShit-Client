"""Verify module settings via the real local console and the running DLL."""

import json
import math
from pathlib import Path
import subprocess
import tempfile
import time
import urllib.error
import urllib.request

from tests.shared.local_controls_host import pipe


def check_block_bloom(version, set_fields, expect, block_frame):
    # The page writes a single Graphics selection and a single Bloom slider.
    # Draw without advancing the GUI tick to catch stale cached geometry.
    modes = ("block_esp.effect_mode", "item_esp.effect_mode", "player_esp.world_box_effect",
             "player_esp.skeleton_effect", "hud.mode")
    weights = ("block_esp.effect_strength", "item_esp.effect_strength", "player_esp.world_box_strength")

    def change(ids, value):
        state = set_fields([(name, value) for name in ids])
        for name in ids:
            assert expect(name, value, state)["applied"], name
        expect("block_esp.enabled", True, state)
        red, green, blue = block_frame(advance=False)
        assert red == blue == 0 and green > 0, (version, ids, value, red, green, blue)
        return green

    initial = block_frame(advance=False)[1]
    fast = change(modes, 1)
    assert change(modes, 0) == initial
    zero = change(weights, 0)
    full = change(weights, 1)
    half = change(weights, 0.5)
    assert fast == zero < half <= full and half == initial, (version, fast, zero, half, full, initial)
    print(version, "Block ESP green pixel counts (Fast, Fancy 0 / 0.5 / 1):", fast, zero, half, full)


def check(version, version_id, command, control, present, executable, pid):
    process = None
    with tempfile.TemporaryDirectory(prefix="opendrip-module-controls-") as directory:
        try:
            process = subprocess.Popen([str(executable), "--webui", "--serve", "--port", "0", "--pid", str(pid),
                                        "--data-dir", directory], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                       text=True, creationflags=subprocess.CREATE_NO_WINDOW)
            url = process.stdout.readline().strip().rstrip("/")
            assert url.startswith("http://127.0.0.1:"), url

            def http(body=None, expected=200, *, path=None, origin=None):
                headers = {} if body is None else {"Origin": origin or url, "Content-Type": "text/plain"}
                path = path or ("/api/state" if body is None else "/api/settings")
                encoded = body.encode("utf-8") if isinstance(body, str) else body
                request = urllib.request.Request(url + path, encoded, headers, method="GET" if body is None else "PUT")
                try:
                    response = urllib.request.urlopen(request, timeout=5)
                except urllib.error.HTTPError as error:
                    assert error.code == expected, (error.code, error.read())
                    return None
                with response:
                    assert response.status == expected
                    return json.load(response)

            def values(state):
                return {field["id"]: field for field in state["fields"]}

            def set_field(name, value, expected=200):
                session = http()["session"]
                return http(f"{pid} {session} {version_id}\n{name} "
                            f"{int(value) if isinstance(value, bool) else value}", expected)

            def set_fields(changes, expected=200):
                session = http()["session"]
                lines = [f"{pid} {session} {version_id}"] + [
                    f"{name} {int(value) if isinstance(value, bool) else value}"
                    for name, value in changes
                ]
                return http("\n".join(lines), expected)

            def wait(predicate):
                until = time.monotonic() + 5
                while True:
                    state = http()
                    if predicate(state): return state
                    assert time.monotonic() < until, state
                    time.sleep(0.02)

            def expect(name, value, state=None):
                state = http() if state is None else state
                field = values(state)[name]
                actual = field["value"]
                assert actual is not None and math.isclose(actual, value, rel_tol=1e-6), (name, actual, value)
                return field

            control(f"start {version_id} false")
            control("hud-theme 14")
            initial = wait(lambda state: state["connected"])
            fields = values(initial)
            assert len(fields) == 578 and len({field["ordinal"] for field in fields.values()}) == 44
            protocol_sizes = (50, 59, 61, 69, 84, 119, 123, 128, 134, 135, 185, 210, 223, 287, 327,
                              340, 366, 402, 434, 538, 539, 540, 541, 542, 543, 544, 578)
            for protocol, count in enumerate(protocol_sizes, 1):
                reply = pipe(pid, f"FIELDS {protocol}\n")
                start = reply.index("FIELDS")
                assert reply[2] == "0" and reply[start:start + 3] == ["FIELDS", str(protocol), str(count)]
                assert len(reply) - start - 3 == count * 3
            hud_keys = [field for name, field in fields.items() if name.endswith(".hud_key")]
            assert {field["ordinal"] for field in hud_keys} == set(range(1, 45)) - {
                6, 20, 22, 23, 28, 30, 39, 40, 41, 43}
            assert len(hud_keys) == 34 and all(field["supported"] and field["value"] == 0 for field in hud_keys)
            assert set_field("sprint.hud_key", 65)["applied"]
            expect("sprint.enabled", False)
            control("hud-module-key 35 66")
            expect("sprint.hud_key", 66)
            assert set_field("sprint.hud_key", 0)["applied"]
            set_field("sprint.hud_key", 256, 400)
            set_field("sprint.hud_key", 1.5, 400)
            set_field("radar.hud_key", 65, 400)
            for module, action in (("chat", "hotkey"), ("timer", "pause_key")):
                name = f"{module}.{action}"
                original = values(http())[name]["value"]
                state = set_field(f"{module}.hud_key", 70)
                expect(f"{module}.hud_key", 70, state)
                assert values(state)[name]["value"] == original
                set_field(f"{module}.hud_key", 0)
            assert set(field["category"] for field in fields.values()) == {"Combat", "Visual", "Movement", "Utility", "Settings"}
            assert fields["reach.enabled"]["value"] is False
            assert not fields["reach.minimum"]["range_known"] and not fields["reach.minimum"]["default_known"]
            assert fields["bridge_assist.release_delay"]["unit"] == "tick"
            assert all(not field["default_known"] for field in fields.values())
            first_enable_defaults = {
                "reach": {"minimum": 3.0, "maximum": 3.2},
                "fast_break": {"hit_delay": 0, "damage_multiplier": 2, "require_tool": False,
                               "instant": False, "ignore_beds": False},
                "fast_place": {"use_delay": 0},
                "timer": {"factor": 1.5, "interval_ticks": 0, "pause_key": 0, "require_movement": False,
                          "require_falling": False, "require_hurt": False, "require_position_trail": False},
                "lag_range": {"delay_millis": 200, "require_weapon": True, "allow_axe": False,
                              "exclude_listed": True, "exclude_teammates": True, "exclude_classified_players": True},
                "bridge_assist": {"mode": 1, "release_delay": 1, "edge_distance": 0.19,
                                  "require_physical_sneak": False, "require_on_ground": False},
                "hit_select": {"hurt_threshold": 5, "animate_swing": True},
                "fireballs": {"mode": 0, "show_text": True, "red": 1, "green": 0, "blue": 0,
                              "scale_adjustment": 0, "distance_adjustment": 0},
            }
            initial_keybinds = ["freelook.virtual_key", "chat.hotkey", "auto_soup.virtual_key",
                                "block_in.virtual_key", "fake_lag.virtual_key", "timer.pause_key",
                                "strafe.activation_key", "refill.trigger_key"]
            for name in initial_keybinds:
                if fields[name]["supported"]:
                    expect(name, 0, initial)
            for name, field in fields.items():
                if name.endswith(".hud_key") and field["supported"]:
                    expect(name, 0, initial)
            for module, defaults in first_enable_defaults.items():
                for name, expected in defaults.items():
                    expect(f"{module}.{name}", expected, initial)
                enabled = set_field(f"{module}.enabled", True)
                assert expect(f"{module}.enabled", True, enabled)["applied"], (module, enabled)
                assert not values(enabled)[f"{module}.enabled"]["rejected"]
                disabled = set_field(f"{module}.enabled", False)
                assert expect(f"{module}.enabled", False, disabled)["applied"], (module, disabled)
                for name, expected in defaults.items():
                    expect(f"{module}.{name}", expected, disabled)
            assert fields["item_esp.enabled"]["value"] is False and fields["item_esp.range"]["value"] == 8
            assert fields["name_tags.enabled"]["value"] is False and fields["name_tags.range"]["value"] == 64
            assert fields["name_tags.legacy_host_text"]["supported"] == (version_id == 0)
            assert fields["tracers.enabled"]["value"] is False and fields["tracers.mode"]["value"] == 1
            assert fields["outlines.enabled"]["value"] is False and fields["outlines.outline_width"]["value"] == 0.5
            assert fields["chams.enabled"]["supported"] == (version_id == 0)
            assert fields["target_indicator.enabled"]["value"] is False
            assert fields["block_esp.enabled"]["value"] is False and fields["block_esp.chunk_span"]["value"] == 5
            for name in ("block_esp.effect_mode", "item_esp.effect_mode", "player_esp.world_box_effect",
                         "player_esp.skeleton_effect"):
                expect(name, 0, initial)
            for name in ("block_esp.effect_strength", "item_esp.effect_strength", "player_esp.world_box_strength"):
                expect(name, 0.5, initial)
            assert fields["block_esp.ancient_debris"]["supported"] == (version_id == 1)
            assert fields["block_esp.ancient_debris"]["versions"] == [1]
            assert fields["options.inputs_enabled"]["value"] is False
            assert fields["anti_bot.enabled"]["value"] is False
            assert fields["teams.match_object"]["ordinal"] == 0
            assert fields["auto_totem.enabled"]["supported"] == (version_id == 1)
            assert fields["auto_totem.enabled"]["versions"] == [1]
            if not version_id:
                set_field("auto_totem.enabled", True, 400)
            set_field("auto_soup.virtual_key", 256, 400)
            set_field("chest_stealer.speed", 11, 400)
            set_field("refill.speed", 11, 400)
            set_field("outlines.effect_strength", 0.9, 400)
            set_field("outlines.effect_strength", 20.1, 400)
            set_field("aim_assist.retention_millis", 10001, 400)
            set_field("macros.repeat_delay_ms", 501, 400)
            set_field("macros.repeat_delay_ms", -1, 400)
            set_field("fake_lag.mode", 5, 400)
            set_field("fake_lag.mode", -1, 400)
            set_field("refill.item_mode", 3, 400)
            set_field("sprint_reset.mode", 4, 400)
            set_field("auto_clicker.left_rate", 0, 400)
            set_field("right_clicker.startup_delay_ms", -1, 400)
            set_field("strafe.activation_key", 256, 400)
            set_field("macros.pearl_key", 256, 400)
            set_field("misplace.minimum", "NaN", 400)
            set_field("velocity.chance", 101, 400)
            set_field("block_in.speed", -1, 400)
            set_field("triggerbot.minimum_cooldown_percent", 101, 400)
            set_field("aim_assist.target_mode", 3, 400)
            set_field("auto_item.axe_hold_ms", -1, 400)
            set_field("backtrack.hold_millis", -1, 400)
            set_field("fake_lag.event_limit", 401, 400)
            set_field("fake_lag.bidirectional", 2, 400)
            set_field("misplace.disadvantage_mode", 2, 400)
            set_field("anti_bot.require_roster", 2, 400)
            set_field("teams.green", 1.1, 400)
            assert fields["player_esp.enabled"]["value"] is False
            assert fields["player_esp.world_boxes"]["value"] is True
            set_field("player_esp.world_box_mode", 1, 400)
            set_field("player_esp.screen_box_mode", 3, 400)
            set_field("player_esp.skeleton_gpu_color", -1, 400)
            set_field("block_esp.chunk_span", 33, 400)
            set_field("tracers.distance_adjustment", 3.1, 400)
            set_field("fireballs.distance_adjustment", -0.1, 400)
            set_field("block_esp.scan_mode", 2, 400)
            set_field("block_esp.bed_red", -0.1, 400)
            set_field("options.clear_jump_delay", 2, 400)
            if version_id == 0:
                set_field("block_esp.ancient_debris", True, 400)
            set_field("target_indicator.mode", 2, 400)
            if version_id:
                set_field("chams.enabled", True, 400)
            set_field("tracers.mode", 3, 400)
            set_field("outlines.outline_width", 0, 400)
            set_field("item_esp.box_mode", 2, 400)
            set_field("item_esp.diamond_red", 1.1, 400)
            set_field("name_tags.range", 46341, 400)
            if version_id != 0:
                set_field("name_tags.legacy_host_text", True, 400)
            assert fields["friends.middle_button"]["value"] is False
            assert expect("friends.middle_button", True, set_field("friends.middle_button", True))["applied"]
            for name in ("show_badge", "show_title", "show_title_version", "lowercase_title"):
                field = fields["hud." + name]
                assert field["ordinal"] == 25 and field["value"] is False
            assert expect("hud.show_title_version", True, set_field("hud.show_title_version", True))["applied"]
            assert expect("hud.lowercase_title", True, set_field("hud.lowercase_title", True))["applied"]
            for name in ("show_module_list", "show_module_details", "show_module_keys", "lowercase_modules"):
                field = fields["hud." + name]
                assert field["ordinal"] == 25 and field["value"] is False
            mask = fields["hud.hidden_module_categories"]
            assert mask["value"] == 0 and mask["minimum"] == 0 and mask["maximum"] == 15
            assert expect("hud.show_module_details", True, set_field("hud.show_module_details", True))["applied"]
            staged_mask = set_field("hud.hidden_module_categories", 15)
            assert expect("hud.hidden_module_categories", 15, staged_mask)["applied"]
            expect("hud.show_module_list", False, staged_mask)
            for name in ("bed_labels.enabled", "bed_labels.show_distance"):
                assert fields[name]["ordinal"] == 41 and fields[name]["value"] is False
            staged_distance = set_field("bed_labels.show_distance", True)
            assert expect("bed_labels.show_distance", True, staged_distance)["applied"]
            expect("bed_labels.enabled", False, staged_distance)
            assert expect("bed_labels.enabled", True, set_field("bed_labels.enabled", True))["applied"]
            fireball_settings = {"mode": 1, "show_text": True, "red": 1, "green": 0, "blue": 0,
                                 "scale_adjustment": 0.25, "distance_adjustment": 0.5}
            for name in fireball_settings:
                assert fields["fireballs." + name]["ordinal"] == 20
            radar_settings = {"mode": 2, "radius": 10, "scale": 1, "show_fireballs": True,
                              "player_red": 1, "player_green": 0, "player_blue": 0,
                              "other_red": 1, "other_green": 1, "other_blue": 0,
                              "fireball_red": 0, "fireball_green": 0, "fireball_blue": 1}
            radar_defaults = {"mode": 0, "radius": 64, "scale": 0.75, "show_fireballs": False,
                              "player_red": 0.86, "player_green": 0.20, "player_blue": 0.98,
                              "other_red": 1, "other_green": 1, "other_blue": 1,
                              "fireball_red": 1, "fireball_green": 0, "fireball_blue": 0}
            for name in radar_settings:
                assert fields["radar." + name]["ordinal"] == 40
            for name, value in radar_defaults.items():
                expect("radar." + name, value, initial)
            pending_radar = set_field("radar.enabled", True)
            assert expect("radar.enabled", True, pending_radar)["applied"]
            assert expect("radar.enabled", False, set_field("radar.enabled", False))["applied"]
            assert expect("radar.fixed_player_color", False, set_field("radar.fixed_player_color", False))["applied"]
            assert expect("radar.fixed_player_color", True, set_field("radar.fixed_player_color", True))["applied"]
            trajectory_settings = {
                "preview_bow": False, "show_line": True, "show_block_hit": False, "show_entity_hit": False,
                "solid_marker": True, "use_gl_line": True, "associate_radar": False, "show_arrows": False,
                "show_fireballs": False, "show_throwables": False, "override_colors": False,
                **{f"{group}_{channel}": int(channel == "red")
                   for group in ("line", "marker", "arrow", "fireball", "throwable")
                   for channel in ("red", "green", "blue")},
            }
            trajectory_defaults = {
                "enabled": False, "preview_bow": False, "show_line": True, "show_block_hit": True,
                "show_entity_hit": True, "solid_marker": False, "use_gl_line": True, "associate_radar": False,
                "show_arrows": False, "show_fireballs": False, "show_throwables": False, "override_colors": False,
                "line_red": 0, "line_green": 1, "line_blue": 0,
                "marker_red": 0, "marker_green": 1, "marker_blue": 1,
                "arrow_red": 1, "arrow_green": 0.784, "arrow_blue": 0,
                "fireball_red": 1, "fireball_green": 0, "fireball_blue": 0,
                "throwable_red": 1, "throwable_green": 1, "throwable_blue": 1,
            }
            for name in (*trajectory_settings, "entity_blue"):
                assert fields["trajectories." + name]["ordinal"] == 42
            for name, value in trajectory_defaults.items():
                expect("trajectories." + name, value, initial)
            for name in ("entity_red", "entity_green", "entity_blue", "distant_red",
                         "charging_red", "charging_green", "charging_blue"):
                assert fields["trajectories." + name]["value"] is None
            assert expect("trajectories.enabled", True, set_field("trajectories.enabled", True))["applied"]
            assert expect("trajectories.enabled", False, set_field("trajectories.enabled", False))["applied"]
            assert expect("trajectories.entity_blue", 1, set_field("trajectories.entity_blue", 1))["applied"]

            # Disabled edits remain drafts and are applied when the module is enabled.
            staged = set_field("reach.minimum", 4)
            expect("reach.minimum", 4, staged)
            expect("reach.maximum", 3.2, staged)
            assert values(staged)["reach.enabled"]["value"] is False
            staged = set_field("reach.maximum", 6)
            expect("reach.maximum", 6, staged)
            assert values(staged)["reach.enabled"]["value"] is False
            enabled = set_field("reach.enabled", True)
            assert values(enabled)["reach.enabled"]["applied"] and values(enabled)["reach.enabled"]["value"] is True
            expect("reach.minimum", 4, enabled); expect("reach.maximum", 6, enabled)
            control("reach-config true 5 8")
            patched = set_field("reach.minimum", 3)
            expect("reach.minimum", 3, patched); expect("reach.maximum", 8, patched)
            assert "reach.maximum=8" not in (Path(directory) / f"{version}.settings").read_text()
            expect("reach.hitboxes", True, set_field("reach.hitboxes", 1))
            expect("reach.hitboxes", False, set_field("reach.hitboxes", 0))
            expect("reach.require_chase", True, set_field("reach.require_chase", True))
            expect("reach.require_chase", False, set_field("reach.require_chase", False))

            configurations = {
                "fast_break": {"hit_delay": 2, "damage_multiplier": 1.75, "require_tool": False, "instant": False, "ignore_beds": True},
                "fast_place": {"use_delay": 1},
                "timer": {"factor": 2.25, "interval_ticks": 0, "pause_key": 0, "require_movement": False,
                          "require_falling": False, "require_hurt": False, "require_position_trail": False},
                "lag_range": {"delay_millis": 275, "require_weapon": False, "allow_axe": True, "exclude_listed": True,
                              "exclude_teammates": False, "exclude_classified_players": True},
                "bridge_assist": {"mode": 1, "release_delay": 2, "edge_distance": 0.18, "require_physical_sneak": False,
                                  "require_on_ground": True},
                "hit_select": {"hurt_threshold": 4, "animate_swing": True},
                "fireballs": fireball_settings,
                "radar": radar_settings,
                "trajectories": trajectory_settings,
            }
            for module, settings in configurations.items():
                for name, value in settings.items():
                    staged = set_field(module + "." + name, value)
                    expect(module + "." + name, value, staged)
                    assert values(staged)[module + ".enabled"]["value"] is False
                enabled = set_field(module + ".enabled", True)
                assert expect(module + ".enabled", True, enabled)["applied"]
                before = {key: field["value"] for key, field in values(enabled).items() if key.startswith(module + ".")}
                disabled = set_field(module + ".enabled", False)
                assert expect(module + ".enabled", False, disabled)["applied"]
                for name, value in settings.items(): expect(module + "." + name, value, disabled)
                restored = set_field(module + ".enabled", True)
                assert {key: field["value"] for key, field in values(restored).items() if key.startswith(module + ".")} == before
                set_field(module + ".enabled", False)

            assert expect("sprint.enabled", True, set_field("sprint.enabled", True))["applied"]
            assert expect("sprint.enabled", False, set_field("sprint.enabled", False))["applied"]
            assert expect("options.brightness", True, set_field("options.brightness", True))["applied"]
            staged_inputs = set_field("options.clear_jump_delay", True)
            assert expect("options.clear_jump_delay", True, staged_inputs)["applied"]
            expect("options.inputs_enabled", False, staged_inputs)
            expect("options.brightness", True, staged_inputs)
            assert expect("options.inputs_enabled", True, set_field("options.inputs_enabled", True))["applied"]
            off_brightness = set_field("options.brightness", False)
            assert expect("options.brightness", False, off_brightness)["applied"]
            expect("options.inputs_enabled", True, off_brightness)
            control("interaction-module28 13")
            merged_inputs = set_field("options.clear_jump_delay", True)
            expect("options.resume_food_use", True, merged_inputs)
            expect("options.clear_miss_time", True, merged_inputs)
            assert not expect("options.clear_miss_time", True, merged_inputs)["saved"]
            expect("options.inputs_enabled", False, set_field("options.inputs_enabled", False))
            expect("options.resume_food_use", True)
            staged_blocks = set_field("block_esp.bed_green", 0.5)
            assert expect("block_esp.bed_green", 0.5, staged_blocks)["applied"]
            expect("block_esp.enabled", False, staged_blocks)
            # A full preset can include independent values for the three native fields.
            staged_players = set_fields([
                ("player_esp.world_box_width", 0.75), ("player_esp.world_box_blue", 0.25),
                ("player_esp.skeleton_cpu_blue", 0.5), ("player_esp.screen_box_blue", 0.75),
            ])
            assert expect("player_esp.skeleton_cpu_blue", 0.5, staged_players)["applied"]
            assert expect("player_esp.world_box_width", 0.75, staged_players)["applied"]
            expect("player_esp.enabled", False, staged_players)

            def check_module_settings(module, field, value, host_config, inherited):
                staged = set_field(f"{module}.{field}", value)
                assert expect(f"{module}.{field}", value, staged)["applied"]
                expect(f"{module}.enabled", False, staged)
                assert expect(f"{module}.enabled", True, set_field(f"{module}.enabled", True))["applied"]
                control(host_config)
                merged = set_field(f"{module}.{field}", value)
                assert expect(f"{module}.{field}", value, merged)["applied"]
                for name, host_value in inherited.items():
                    assert not expect(f"{module}.{name}", host_value, merged)["saved"]
                assert expect(f"{module}.enabled", False, set_field(f"{module}.enabled", False))["applied"]
                expect(f"{module}.{field}", value)

            check_module_settings("auto_soup", "health_threshold", 12, "mushroom-stew-config 7 1 75 5 2",
                                  {"mode": 1, "virtual_key": 75, "delay_ticks": 2, "drop_bowl": True})
            check_module_settings("chest_stealer", "speed", 6, "module15-config 5 3 22 7 Primary Backup",
                                  {"block_limit": 22, "other_limit": 7, "title_filter": True})
            expect("chest_stealer.speed", 10, set_field("chest_stealer.speed", 10))
            expect("chest_stealer.speed", 6, set_field("chest_stealer.speed", 6))
            check_module_settings("refill", "trigger_key", 75, "module33-config 5 69 2 3 healing",
                                  {"item_mode": 2, "speed": 3, "merge_stacks": True})
            expect("refill.speed", 10, set_field("refill.speed", 10))
            expect("refill.speed", 3, set_field("refill.speed", 3))
            expect("refill.warning", False, set_field("refill.warning", False))
            expect("refill.warning", True, set_field("refill.warning", True))
            if version_id:
                check_module_settings("auto_totem", "delay_ms", 0, "offhand-totem-config 1 8 50",
                                      {"health_threshold": 8, "restore_offhand": False})
            check_module_settings("sprint_reset", "mode", 2, "module1-config 3 1 50 35",
                                  {"delay_millis": 50, "duration_millis": 35, "require_held_weapon": True})
            check_module_settings("auto_clicker", "left_rate", 11.5, "module7-config 15 0 2 12.75",
                                  {"mode": 0, "right_mode": 2, "right_rate": 12.75, "wait_for_fall": True})
            check_module_settings("right_clicker", "rate", 9.25, "module34-config 35 50 8.75",
                                  {"startup_delay_ms": 50, "blocks_only": True, "pause_while_left": True})
            check_module_settings("strafe", "range", 4.5, "module36-config 127 2 7 75",
                                  {"interval_ticks": 7, "activation_key": 75, "exclude_classified_players": True})
            check_module_settings("macros", "pearl_key", 75, "module26-config 1 8 healing",
                                  {"rod_key": 65, "potion_key": 70, "repeat_delay_ms": 100, "health_threshold": 8})
            expect("macros.repeat_delay_ms", 0, set_field("macros.repeat_delay_ms", 0))
            expect("macros.repeat_delay_ms", 500, set_field("macros.repeat_delay_ms", 500))
            expect("macros.repeat_delay_ms", 100, set_field("macros.repeat_delay_ms", 100))
            check_module_settings("misplace", "minimum", 2.75, "misplace-config 1 3.25 4.5",
                                  {"maximum": 4.5})
            expect("misplace.disadvantage_mode", True, set_field("misplace.disadvantage_mode", True))
            assert expect("misplace.disadvantage_mode", True, set_field("misplace.enabled", True))["applied"]
            expect("misplace.disadvantage_mode", False, set_field("misplace.disadvantage_mode", False))
            set_field("misplace.enabled", False)
            check_module_settings("velocity", "chance", 75, "module38-config 11 0 55",
                                  {"horizontal_min": 55, "horizontal_max": 55,
                                   "require_attack": True, "require_sprinting": True})
            check_module_settings("block_in", "virtual_key", 75, "module39-config 81 25",
                                  {"orient_to_bed": False, "suppress_movement": True, "post_use_delay": 25})
            check_module_settings("triggerbot", "minimum_cooldown_percent", 80, "secondary-config 70 true",
                                  {"reach": 8, "use_reach": True, "wait_for_descent": True})
            expect("hud.module_scale", 1.1, set_field("hud.module_scale", 1.1))
            expect("hud.drop_shadow", False, set_field("hud.drop_shadow", False))
            expect("hud.drop_shadow", False, set_field("hud.rounded", False))
            expect("hud.drop_shadow", True, set_field("hud.drop_shadow", True))
            expect("hud.drop_shadow", True, set_field("hud.rounded", True))
            set_field("hud.drop_shadow", 2, 400)
            for span in (16, 23, 32):
                expect("block_esp.chunk_span", span, set_field("block_esp.chunk_span", span))
            for radius in (0, 2.5, 3):
                expect("fireballs.distance_adjustment", radius, set_field("fireballs.distance_adjustment", radius))
                expect("tracers.distance_adjustment", radius, set_field("tracers.distance_adjustment", radius))
            # The reconnect check below expects the baseline saved by the module
            # configuration pass; leave the last written value on that baseline.
            expect("fireballs.distance_adjustment", 0.5,
                   set_field("fireballs.distance_adjustment", fireball_settings["distance_adjustment"]))
            expect("tracers.distance_adjustment", 0.5,
                   set_field("tracers.distance_adjustment", fireball_settings["distance_adjustment"]))
            expect("triggerbot.living_entities", 1, set_field("triggerbot.living_entities", 1))
            expect("triggerbot.living_entities", 2, set_field("triggerbot.living_entities", 2))
            expect("triggerbot.window_actions", False, set_field("triggerbot.window_actions", False))
            activated = set_field("triggerbot.enabled", True)
            expect("triggerbot.window_actions", False, activated)
            set_field("triggerbot.enabled", False)
            check_module_settings("aim_assist", "retention_millis", 120, "tracked-association 5",
                                  {"range": 12, "angular_limit": 360, "allow_axe": True})
            expect("aim_assist.retention_millis", 10000, set_field("aim_assist.retention_millis", 10000))
            expect("aim_assist.retention_millis", 120, set_field("aim_assist.retention_millis", 120))
            control("tracked-turn 1")
            expect("aim_assist.point_mode", 1, set_field("aim_assist.enabled", True))
            expect("aim_assist.horizontal_speed", 9, set_field("aim_assist.adjust_pitch", False))
            expect("aim_assist.turn", False, set_field("aim_assist.turn", False))
            set_field("aim_assist.enabled", False)
            check_module_settings("auto_item", "axe_hold_ms", 250, "blocking-axe-config 7",
                                  {"axe_switch": True, "exclude_listed": True, "exclude_teammates": True})
            expect("auto_item.tool", True, set_field("auto_item.tool", True))
            expect("auto_item.tool", True, set_field("auto_item.enabled", True))
            mixed = set_field("auto_item.axe_switch", False)
            expect("auto_item.enabled", True, mixed)
            expect("auto_item.tool", True, mixed)
            set_field("auto_item.enabled", False)
            check_module_settings("backtrack", "hold_millis", 180, "native-delay-backtrack 1 120 1.5 7",
                                  {"minimum_distance": 1.5, "maximum_distance": 7, "require_weapon": False})
            control("position-trail-policy 13 230")
            check_module_settings("fake_lag", "delay_millis", 150, "position-trail-config 2 75 40 0 true true false",
                                  {"mode": 2, "virtual_key": 75, "event_limit": 40, "blue": 1, "require_weapon": True})
            expect("fake_lag.mode", 0, set_field("fake_lag.mode", 0))
            expect("fake_lag.mode", 4, set_field("fake_lag.mode", 4))
            expect("fake_lag.mode", 2, set_field("fake_lag.mode", 2))
            expect("fake_lag.delay_millis", 95, set_field("fake_lag.delay_millis", 95))
            expect("fake_lag.bidirectional", False, set_field("fake_lag.bidirectional", False))
            expect("fake_lag.bidirectional", True, set_field("fake_lag.bidirectional", True))
            assert expect("fake_lag.delay_millis", 95, set_field("fake_lag.enabled", True))["applied"]
            expect("fake_lag.bidirectional", True)
            expect("fake_lag.bidirectional", False, set_field("fake_lag.bidirectional", False))
            set_field("fake_lag.enabled", False)
            current = http()
            before_hud = current["hud"]
            patched = set_field("hud.accent_red", 0.25)
            expected_hud = dict(before_hud, red=0.25)
            assert patched["hud"] == expected_hud
            expect("hud.show_fps", False, patched)
            control("hud-theme 16")
            raw_hud = pipe(pid, "GET 1\n")
            assert raw_hud[12:16] == ["255", "2", "3", "4"]
            set_field("hud.accent_red", 0.25)
            assert pipe(pid, "GET 1\n")[12:16] == raw_hud[12:16], "patch normalized unrelated host bytes"
            set_field("hud.show_fps", False)
            assert pipe(pid, "GET 1\n")[12:16] == raw_hud[12:16]
            hidden_badge = set_field("chat.show_unread", False)
            assert expect("chat.show_unread", False, hidden_badge)["applied"]
            expect("chat.enabled", False, hidden_badge)
            expect("chat.enabled", True, set_field("hud.enabled", True))
            expect("chat.enabled", False, set_field("hud.enabled", False))
            chat_settings = {
                "enabled": True, "hotkey": 67, "anchor": 1, "panel_scale": 0.75, "text_scale": 1.25,
                "accent_red": 0.2, "accent_green": 0.5, "accent_blue": 0.9,
            }
            for name, value in chat_settings.items():
                edited = set_field("chat." + name, value)
                assert expect("chat." + name, value, edited)["applied"]
            assert not edited["hud"]["enabled"]
            expect("chat.show_unread", False, edited)
            set_field("hud.show_notices", False)
            set_field("hud.rounded", True)
            set_field("hud.effects", True)
            set_field("hud.lowercase_notices", False)
            set_field("hud.scale", 0.625)
            set_field("hud.mode", 1)
            set_field("hud.accent_green", 0.5)
            tint = set_field("hud.accent_blue", 0.27)
            assert expect("hud.accent_blue", 0.27, tint)["applied"]

            if version_id == 0:
                assert values(http())["freelook.virtual_key"]["supported"]
                expect("freelook.enabled", True, set_field("freelook.enabled", True))
                expect("freelook.clamp_pitch", True, set_field("freelook.clamp_pitch", True))
                expect("freelook.distance", 1.2, set_field("freelook.distance", 1.2))
                expect("freelook.enabled", False, set_field("freelook.enabled", False))
                expect("freelook.virtual_key", 80, set_field("freelook.virtual_key", 80))
                expect("freelook.clamp_pitch", False, set_field("freelook.clamp_pitch", False))
                expect("freelook.distance", 1.2, set_field("freelook.distance", 1.2))
                expect("freelook.scroll_zoom", True, set_field("freelook.scroll_zoom", True))
                expect("freelook.view_clip", True, set_field("freelook.view_clip", True))
                expect("freelook.distance", 1.2, http())
                expect("freelook.scroll_zoom", True, http())
                expect("freelook.view_clip", True, http())
                expect("freelook.enabled", True, set_field("freelook.enabled", True))
                expect("freelook.virtual_key", 80)
                expect("freelook.clamp_pitch", False)
                expect("freelook.distance", 1.2)
                expect("freelook.scroll_zoom", True)
                expect("freelook.view_clip", True)
                expect("freelook.virtual_key", 0, set_field("freelook.virtual_key", 0))
                expect("freelook.clamp_pitch", True, set_field("freelook.clamp_pitch", True))
            else:
                modern = values(http())["freelook.virtual_key"]
                assert not modern["supported"] and modern["value"] is None and modern["versions"] == [0]
                set_field("freelook.virtual_key", 80, 400)
            before_invalid = http()
            for name, value in (("timer.pause_key", 256), ("timer.pause_key", 0.5), ("hud.scale", 0),
                                ("hud.accent_red", 1.1), ("hud.show_title_version", 2), ("hud.lowercase_title", -1),
                                ("hud.hidden_module_categories", 16), ("hud.hidden_module_categories", 2.5),
                                ("hud.show_module_keys", -1),
                                ("chat.hotkey", -1), ("chat.anchor", 2),
                                ("chat.panel_scale", 0), ("chat.text_scale", 0), ("chat.accent_red", 1.1),
                                ("bed_labels.enabled", 2), ("bed_labels.show_distance", -1),
                                ("fireballs.show_text", 2), ("fireballs.mode", 0.5), ("fireballs.red", 1.1),
                                ("fireballs.scale_adjustment", -1.01), ("fireballs.scale_adjustment", "4e37"),
                                ("fireballs.distance_adjustment", "-2e37"),
                                ("radar.mode", 3), ("radar.radius", 0), ("radar.radius", 46341),
                                ("radar.scale", 0), ("radar.scale", "1e37"), ("radar.scale", "1e-39"),
                                ("radar.fixed_player_color", 2), ("radar.fireball_blue", 1.1),
                                ("trajectories.use_gl_line", 2), ("trajectories.entity_blue", -0.1),
                                ("trajectories.override_colors", 2),
                                ("reach.minimum", "NaN"), ("reach.require_chase", 2),
                                ("refill.warning", 2), ("unknown.field", 1)):
                set_field(name, value, 400)
            assert http()["revision"] == before_invalid["revision"]
            field_index = next(index for index, field in enumerate(initial["fields"]) if field["id"] == "sprint.enabled")
            old_session = int(initial["session"])
            assert pipe(pid, f"SET 1 {version_id} {old_session+1} {field_index} 1\n")[2] == "1"
            assert pipe(pid, f"SET 1 {version_id} {old_session} 50 0\n")[2] == "1"
            assert pipe(pid, f"SET 2 {version_id} {old_session} 59 0\n")[2] == "1"
            assert pipe(pid, f"SET 3 {version_id} {old_session} 61 0\n")[2] == "1"
            assert pipe(pid, f"SET 4 {version_id} {old_session} 69 0\n")[2] == "1"
            assert pipe(pid, f"SET 5 {version_id} {old_session} 84 0\n")[2] == "1"
            assert pipe(pid, f"SET 6 {version_id} {old_session} 119 0\n")[2] == "1"
            assert pipe(pid, f"SET 7 {version_id} {old_session} 123 0\n")[2] == "1"
            assert pipe(pid, f"SET 8 {version_id} {old_session} 128 0\n")[2] == "1"
            assert pipe(pid, f"SET 9 {version_id} {old_session} 134 0\n")[2] == "1"
            assert pipe(pid, f"SET 10 {version_id} {old_session} 135 0\n")[2] == "1"
            assert pipe(pid, f"SET 11 {version_id} {old_session} 185 0\n")[2] == "1"
            assert pipe(pid, f"SET 12 {version_id} {old_session} 210 0\n")[2] == "1"
            assert pipe(pid, f"SET 13 {version_id} {old_session} 223 0\n")[2] == "1"
            assert pipe(pid, f"SET 14 {version_id} {old_session} 287 0\n")[2] == "1"
            assert pipe(pid, f"SET 15 {version_id} {old_session} 327 0\n")[2] == "1"
            assert pipe(pid, f"SET 16 {version_id} {old_session} 340 0\n")[2] == "1"
            assert pipe(pid, f"SET 17 {version_id} {old_session} 366 0\n")[2] == "1"
            assert pipe(pid, f"SET 18 {version_id} {old_session} 402 0\n")[2] == "1"
            assert pipe(pid, f"SET 19 {version_id} {old_session} 434 0\n")[2] == "1"
            assert pipe(pid, f"SET 20 {version_id} {old_session} 538 0\n")[2] == "1"
            assert pipe(pid, f"SET 1 {version_id} {old_session} {field_index} 0\n")[2] == "0"

            # Only submitted fields survive reconnect; values observed in host state are not saved.
            set_field("reach.enabled", False)
            set_field("fireballs.enabled", True)
            control("stop"); present("swap")
            wait(lambda state: not state["connected"])
            control(f"start {version_id} false")
            reconnected = wait(lambda state: state["connected"] and state["applied"])
            assert reconnected["session"] != initial["session"]
            assert expect("friends.middle_button", True, reconnected)["applied"]
            expect("options.inputs_enabled", False, reconnected)
            expect("options.clear_jump_delay", True, reconnected)
            expect("options.resume_food_use", False, reconnected)
            expect("options.clear_miss_time", False, reconnected)
            expect("block_esp.enabled", False, reconnected)
            expect("block_esp.bed_green", 0.5, reconnected)
            expect("player_esp.enabled", False, reconnected)
            expect("player_esp.world_box_width", 0.75, reconnected)
            expect("player_esp.world_box_blue", 0.25, reconnected)
            expect("player_esp.skeleton_cpu_blue", 0.5, reconnected)
            expect("player_esp.screen_box_blue", 0.75, reconnected)
            expect("auto_soup.health_threshold", 12, reconnected)
            expect("auto_soup.mode", 0, reconnected)
            expect("chest_stealer.speed", 6, reconnected)
            expect("chest_stealer.block_limit", 64, reconnected)
            expect("refill.trigger_key", 75, reconnected)
            expect("refill.warning", True, reconnected)
            expect("refill.item_mode", 1, reconnected)
            expect("sprint_reset.mode", 2, reconnected)
            expect("sprint_reset.delay_millis", 0, reconnected)
            expect("auto_clicker.left_rate", 11.5, reconnected)
            expect("auto_clicker.right_mode", 0, reconnected)
            expect("right_clicker.rate", 9.25, reconnected)
            expect("right_clicker.startup_delay_ms", 30, reconnected)
            expect("strafe.range", 4.5, reconnected)
            expect("strafe.activation_key", 0, reconnected)
            expect("macros.pearl_key", 75, reconnected)
            expect("macros.rod_key", 0, reconnected)
            expect("misplace.minimum", 2.75, reconnected)
            expect("misplace.maximum", 3, reconnected)
            expect("misplace.disadvantage_mode", False, reconnected)
            expect("velocity.chance", 75, reconnected)
            expect("velocity.horizontal_min", 100, reconnected)
            expect("block_in.virtual_key", 75, reconnected)
            expect("block_in.post_use_delay", 0, reconnected)
            expect("triggerbot.minimum_cooldown_percent", 80, reconnected)
            expect("triggerbot.reach", 3, reconnected)
            expect("triggerbot.window_actions", False, reconnected)
            expect("aim_assist.retention_millis", 120, reconnected)
            expect("aim_assist.point_mode", 0, reconnected)
            expect("auto_item.axe_hold_ms", 250, reconnected)
            expect("auto_item.tool", True, reconnected)
            expect("backtrack.hold_millis", 180, reconnected)
            expect("backtrack.minimum_distance", 2, reconnected)
            expect("fake_lag.delay_millis", 95, reconnected)
            expect("fake_lag.virtual_key", 0, reconnected)
            expect("fake_lag.bidirectional", False, reconnected)
            if version_id:
                expect("auto_totem.delay_ms", 0, reconnected)
                expect("auto_totem.health_threshold", 10, reconnected)
            expect("reach.minimum", 3, reconnected); expect("reach.maximum", 6, reconnected)
            expect("reach.require_chase", False, reconnected)
            expect("reach.enabled", False, reconnected)
            expect("hud.scale", 0.625, reconnected); expect("hud.accent_red", 0.25, reconnected)
            expect("hud.accent_blue", 0.27, reconnected)
            expect("hud.show_title", False, reconnected)
            expect("hud.show_title_version", True, reconnected)
            expect("hud.lowercase_title", True, reconnected)
            assert expect("hud.show_module_details", True, reconnected)["applied"]
            assert expect("hud.hidden_module_categories", 15, reconnected)["applied"]
            assert not expect("hud.show_module_list", False, reconnected)["saved"]
            for name, value in chat_settings.items():
                expect("chat." + name, value, reconnected)
            expect("chat.show_unread", False, reconnected)
            expect("bed_labels.enabled", True, reconnected)
            expect("bed_labels.show_distance", True, reconnected)
            expect("fireballs.enabled", True, reconnected)
            for name, value in fireball_settings.items():
                expect("fireballs." + name, value, reconnected)
            expect("radar.enabled", False, reconnected)
            expect("radar.fixed_player_color", True, reconnected)
            for name, value in radar_settings.items():
                expect("radar." + name, value, reconnected)
            expect("trajectories.enabled", False, reconnected)
            expect("trajectories.entity_blue", 1, reconnected)
            assert values(reconnected)["trajectories.entity_red"]["value"] is None
            for name, value in trajectory_settings.items():
                expect("trajectories." + name, value, reconnected)
            revision = http()["revision"]
            assert http()["revision"] == revision, "normal polling reapplied acknowledged fields"

            if command("panel-history-graphics") == "true":
                present("swap")
                control("hud-theme 5")
                chat_session = f"{pid} {reconnected['session']}\n"

                def chat(text="", expected=200, *, session=chat_session, origin=None):
                    prefix = session.encode("ascii") if isinstance(text, bytes) else session
                    return http(prefix + text, expected, path="/api/chat", origin=origin)

                chat(expected=409)
                set_field("chat.enabled", True)
                set_field("chat.local_messages", True)
                assert chat() == {"messages": []}
                chat("wrong origin", expected=403, origin="http://example.invalid")
                chat("   ", expected=400)
                chat("too\nlong", expected=400)
                chat(b"bad\xff", expected=400)
                chat("z" * 128, expected=400)
                control("hud-unread 0 false true")
                set_field("chat.anchor", 0)
                set_field("chat.text_scale", 1)
                present("panel-history-frame")
                empty_history = json.loads(command("panel-history-pixels"))
                browser_text = 'Hello "chat" \\ é'
                assert chat("  " + browser_text + "  ") == {"sent": True}
                present("panel-history-frame")
                local_history = json.loads(command("panel-history-pixels"))
                assert local_history[1] > empty_history[1], (empty_history, local_history)
                control("hud-panel-insert false   message from game  ")
                control("hud-panel-edit 13 false false")
                assert command("hud-panel-take -1") == "0 0"
                assert chat()["messages"] == [
                    {"source": "Console", "text": browser_text},
                    {"source": "Game", "text": "message from game"},
                ]
                control("hud-panel-outbound 1")
                chat(expected=409)
                control("hud-panel-outbound 0")
                for index in range(100):
                    chat(f"{index:03}" + '"' * 124)
                messages = chat()["messages"]
                assert len(messages) == 100 and [item["text"][:3] for item in messages] == [f"{i:03}" for i in range(100)]

                set_field("chat.enabled", False)
                present("panel-history-frame")
                hidden = json.loads(command("panel-history-pixels"))
                assert hidden == [0] * 16, hidden
                control("stop")
                present("swap")
                assert command("graphics-stop") == "ok"
                control(f"start {version_id} false")
                after_chat_restart = wait(lambda state: state["connected"] and state["applied"])
                set_field("chat.enabled", True)
                chat(expected=409)
                new_chat_session = f"{pid} {after_chat_restart['session']}\n"
                assert chat(session=new_chat_session) == {"messages": []}
                set_field("chat.local_messages", False)
                set_field("chat.enabled", False)
                print(version, "Local Chat, session reset, and independent panel toggle passed")

            assert command("bed-graphics") == "true"
            control("hud-theme 5")
            assert command("bed-scene PAIRED") == "ok"

            def bed_pixels():
                assert present("bed-frame") == (0.5, 0, 0)
                return json.loads(command("bed-pixels"))[:4]

            for _ in range(2 * 76):
                assert command("gui-tick") == "ok"
                distance = bed_pixels()
                if distance[0] > 0:
                    break
            assert distance[0] > 0, distance
            set_field("bed_labels.show_distance", False)
            caption = bed_pixels()
            assert caption[0] > 0 and caption != distance, (caption, distance)

            # An explicit host caption remains in use after field-only patches.
            control("bed-config 1 -1")
            expect("bed_labels.show_distance", True)
            control("bed-config -1")
            disabled = http()
            expect("bed_labels.enabled", False, disabled)
            expect("bed_labels.show_distance", True, disabled)
            assert bed_pixels() == [0, 0, 0, 0]
            set_field("bed_labels.show_distance", False)
            set_field("bed_labels.enabled", True)
            without_caption = bed_pixels()
            assert without_caption[0] == 0 and without_caption[2] > 0, without_caption
            set_field("bed_labels.enabled", False)
            assert bed_pixels() == [0, 0, 0, 0]
            control("stop")
            present("swap")
            assert command("graphics-stop") == "ok"
            print(version, "Bed Plates switch, distance line and retained host caption verified in WGL")

            control(f"start {version_id} false")
            wait(lambda state: state["connected"] and state["applied"])
            assert command("warning-graphics") == "true"
            control("hud-theme 5")
            assert command("warning-scene approach") == "ok"
            assert command("gui-tick") == "ok"
            present("warning-frame-swap")

            def warning_pixels():
                assert present("warning-frame") == (0.5, 0, 0)
                return json.loads(command("warning-pixels"))

            center = warning_pixels()
            assert center[0] > 0 and center[3] > 0, center
            set_field("fireballs.distance_adjustment", 0)
            closer = warning_pixels()
            assert closer[0] > 0 and closer[1] < center[1] - 8 and closer[3] > 0, (center, closer)
            set_field("fireballs.mode", 2)
            caption_only = warning_pixels()
            assert caption_only[:3] == [0, 0, 0] and caption_only[3] > 0, caption_only
            set_field("fireballs.show_text", False)
            assert warning_pixels() == [0, 0, 0, 0]

            control("fireball-warning 2 true true 0 -0.25 empty")
            expect("fireballs.show_text", True)
            edited = set_field("fireballs.scale_adjustment", 0.75)
            expect("fireballs.distance_adjustment", -0.25, edited)
            assert warning_pixels() == [0, 0, 0, 0]
            set_field("fireballs.enabled", False)
            expect("fireballs.distance_adjustment", -0.25)
            set_field("fireballs.enabled", True)
            assert warning_pixels() == [0, 0, 0, 0], "the empty host caption must survive an enable cycle"
            set_field("fireballs.mode", 0)
            edge = warning_pixels()
            assert edge[0] > 0 and edge[3] == 0, edge
            set_field("fireballs.enabled", False)
            assert warning_pixels() == [0, 0, 0, 0]
            control("stop")
            present("swap")
            assert command("graphics-stop") == "ok"
            print(version, "Fireballs mode, distance, caption and switch verified in WGL")

            control(f"start {version_id} false")
            wait(lambda state: state["connected"] and state["applied"])
            assert command("radar-graphics") == "true"
            assert command("radar-scene primary") == "ok"
            control("hud-theme 5")

            def radar_pixels(*, advance=False):
                if advance:
                    assert command("gui-tick") == "ok"
                assert command("hud-depth-clear") == "ok"
                assert present("hud-frame") == (0.5, 0, 0)
                pixels = json.loads(command("radar-pixels"))
                assert len(pixels) == 21 and min(pixels) >= 0, pixels
                return pixels

            assert radar_pixels() == [0] * 21
            set_field("radar.enabled", True)
            baseline = radar_pixels(advance=True)
            assert baseline[16:18] == [0xFF0000, 0xFFFF00] and baseline[13] > 0, baseline
            control("hud-radar-policy 32 42")
            set_field("radar.fixed_player_color", False)
            assert radar_pixels() == baseline
            dynamic = radar_pixels(advance=True)
            for index, expected in ((16, (255, 85, 255)), (17, (255, 128, 0))):
                color = tuple(dynamic[index] >> shift & 255 for shift in (16, 8, 0))
                assert all(abs(a - b) <= 3 for a, b in zip(color, expected)), (index, color, expected)
            assert dynamic[13] == baseline[13], dynamic

            control("hud-radar-roster 2")
            control("radar-roster-name true Peer")
            assert radar_pixels(advance=True)[16] == 0xFF00FF
            friend_tint = set_field("friends.blue", 0)
            expect("friends.tint_members", True, friend_tint)
            expect("friends.red", 1, friend_tint)
            assert radar_pixels(advance=True)[16] == 0xFF0000
            assert expect("friends.hide_members", True, set_field("friends.hide_members", True))["applied"]
            hidden = radar_pixels(advance=True)
            assert hidden[16] != 0xFF0000 and hidden[17] == dynamic[17], hidden
            set_field("friends.hide_members", False)
            control("radar-roster-name false Peer")
            assert radar_pixels(advance=True) == dynamic

            assert command("radar-teams shared") == "ok"
            set_field("teams.match_object", True)
            set_field("teams.tint_teammates", True)
            tinted = radar_pixels(advance=True)
            assert tinted[16] == 0x00FFFF and tinted[17] == dynamic[17], tinted
            edited_team = set_field("teams.red", 0.25)
            expect("teams.green", 1, edited_team)
            expect("teams.blue", 1, edited_team)
            expect("radar.fixed_player_color", False, edited_team)
            assert radar_pixels(advance=True)[16] >> 16 in (63, 64)
            set_field("teams.hide_teammates", True)
            assert radar_pixels(advance=True)[16] != tinted[16]
            set_field("teams.hide_teammates", False)
            set_field("teams.tint_teammates", False)
            set_field("teams.match_object", False)
            assert command("radar-teams missing") == "ok"
            assert radar_pixels(advance=True) == dynamic

            control("hud-player-exclusions 8")
            anti_bot = set_field("anti_bot.apply_to_radar", True)
            expect("anti_bot.require_visible", True, anti_bot)
            expect("anti_bot.enabled", False, anti_bot)
            set_field("anti_bot.require_visible", False)
            assert command("radar-raw-name Broken") == "ok"
            assert command("radar-exclusion-player 91 41 true true true true") == "ok"
            assert expect("anti_bot.enabled", True, set_field("anti_bot.enabled", True))["applied"]
            excluded = radar_pixels(advance=True)
            assert excluded[16] != dynamic[16] and excluded[17] == dynamic[17], excluded
            assert expect("anti_bot.enabled", False, set_field("anti_bot.enabled", False))["applied"]
            assert command("radar-exclusion-player 0 41 true true true true") == "ok"
            assert command("radar-raw-name Peer") == "ok"
            assert radar_pixels(advance=True) == dynamic
            print(version, "Teams color and Anti-Bot filtering verified in WGL")

            set_field("radar.mode", 1)
            set_field("radar.show_fireballs", False)
            assert radar_pixels() == dynamic
            living = radar_pixels(advance=True)
            assert living[16] != dynamic[16] and living[17] == dynamic[17] and living[13] == 0, living
            set_field("radar.radius", 3)
            assert radar_pixels()[17] != living[17]
            set_field("radar.radius", 10)
            assert radar_pixels() == living
            set_field("radar.scale", 0.75)
            assert 0 < radar_pixels()[0] < living[0]
            set_field("radar.scale", 1)
            assert radar_pixels() == living

            set_field("radar.enabled", False)
            assert radar_pixels() == [0] * 21
            set_field("radar.mode", 2)
            set_field("radar.show_fireballs", True)
            set_field("radar.enabled", True)
            assert radar_pixels() == living
            assert radar_pixels(advance=True) == dynamic

            control("hud-radar 1 0 true 0.8 18")
            control("hud-radar -1 0 false 1 64")
            dormant = http()
            expect("radar.enabled", False, dormant)
            expect("radar.radius", 18, dormant)
            expect("radar.mode", 0, dormant)
            edited = set_field("radar.scale", 0.65)
            expect("radar.radius", 18, edited)
            expect("radar.mode", 0, edited)
            expect("radar.fixed_player_color", False, edited)
            assert radar_pixels() == [0] * 21
            set_field("radar.enabled", False)
            control("stop")
            present("swap")
            assert command("graphics-stop") == "ok"
            print(version, "Radar immediate scale and radius, next-tick sampling, and retained points verified in WGL")

            control(f"start {version_id} false")
            wait(lambda state: state["connected"] and state["applied"])
            assert command("trajectory-graphics") == "true"
            assert command("trajectory-scene miss") == "ok"
            assert command("trajectory-steady") == "ok"

            def trajectory_pixels(*, advance=False):
                if advance:
                    assert command("gui-tick") == "ok"
                assert present("trajectory-frame") == (0.5, 0, 0)
                pixels = json.loads(command("trajectory-pixels"))
                assert len(pixels) == 2 and min(pixels) >= 0, pixels
                return pixels

            assert trajectory_pixels() == [0, 0]
            set_field("trajectories.enabled", True)
            red = trajectory_pixels(advance=True)
            assert red[0] > 0 and red[1] == 0, red
            set_field("trajectories.show_line", False)
            assert trajectory_pixels() == [0, 0]
            set_field("trajectories.show_line", True)
            set_field("trajectories.use_gl_line", False)
            strip = trajectory_pixels()
            assert strip[0] > 0 and strip[1] == 0, strip
            set_field("trajectories.use_gl_line", True)
            set_field("trajectories.show_entity_hit", True)
            assert command("trajectory-scene entity") == "ok"
            assert command("trajectory-steady") == "ok"
            magenta = trajectory_pixels(advance=True)
            assert magenta[0] == 0 and magenta[1] > 0, magenta
            assert expect("trajectories.override_colors", True,
                          set_field("trajectories.override_colors", True))["applied"]
            overridden = trajectory_pixels(advance=True)
            assert overridden[0] > 0 and overridden[1] == 0, overridden
            set_field("trajectories.override_colors", False)
            restored = trajectory_pixels(advance=True)
            assert restored[1] > 0, restored
            set_field("trajectories.entity_blue", 0)
            set_field("trajectories.solid_marker", False)
            assert trajectory_pixels()[0] > 0

            control("trajectory-config 2627")
            control("trajectory-palette 0")
            live = http()
            expect("trajectories.fireball_green", 1, live)
            expect("trajectories.entity_blue", 1, live)
            edited = set_field("trajectories.charging_green", 0.75)
            expect("trajectories.entity_blue", 1, edited)
            expect("trajectories.fireball_green", 1, edited)
            control("trajectory-config -1")
            dormant = set_field("trajectories.preview_bow", False)
            expect("trajectories.enabled", False, dormant)
            expect("trajectories.fireball_green", 1, dormant)
            control("trajectory-palette -1")
            assert values(http())["trajectories.charging_green"]["value"] is None
            assert trajectory_pixels() == [0, 0]
            control("stop")
            present("swap")
            assert command("graphics-stop") == "ok"
            print(version, "Trajectories line modes, sparse color inheritance, and retained host settings verified in WGL")

            control(f"start {version_id} false")
            wait(lambda state: state["connected"] and state["applied"])
            assert command("graphics") == "true"
            control("hud-theme 8")
            set_field("hud.enabled", True)
            set_field("hud.show_fps", True)
            present("swap")

            def top_rows():
                assert present("hud-frame")[0] == 0.5
                return int(command("header-pixels")), int(command("fps-left"))

            hidden, fps = top_rows()
            assert hidden == 0 and 0 <= fps < 176, (hidden, fps)
            with_version = set_field("hud.show_title", True)
            expect("hud.show_title_version", True, with_version)
            expect("hud.lowercase_title", True, with_version)
            title, version_fps = top_rows()
            assert title > 0 and fps < version_fps, (title, fps, version_fps)
            set_field("hud.show_title_version", False)
            title_only, title_fps = top_rows()
            assert title_only > 0 and fps < title_fps < version_fps, (title_only, fps, title_fps, version_fps)
            casing = set_field("hud.lowercase_title", False)
            expect("hud.show_title", True, casing)
            expect("hud.show_title_version", False, casing)

            control("hud-header 13")  # Host badge, version and lowercase with the title hidden.
            host = http()
            expect("hud.show_title", False, host)
            expect("hud.show_badge", True, host)
            expect("hud.show_title_version", True, host)
            badge, badge_fps = top_rows()
            assert badge > 0 and fps < badge_fps, (badge, fps, badge_fps)
            edited = set_field("hud.show_title", True)
            expect("hud.show_badge", True, edited)
            expect("hud.show_title_version", True, edited)
            expect("hud.lowercase_title", True, edited)
            _, all_fps = top_rows()
            assert all_fps > max(badge_fps, version_fps), (badge_fps, version_fps, all_fps)

            control("stop")
            present("swap")
            assert command("graphics-stop") == "ok"
            print(version, "HUD header staging, host field preservation and FPS placement verified in WGL")

            control(f"start {version_id} false")
            wait(lambda state: state["connected"] and state["applied"])
            assert command("graphics") == "true"
            control("hud-theme 5")
            control("hud-header 0")
            set_field("hud.enabled", True)
            set_field("hud.show_fps", False)
            set_field("hud.module_scale", 1)
            assert expect("sprint.enabled", True, set_field("sprint.enabled", True))["applied"]
            assert command("gui-tick") == "ok"
            assert command("hud-depth-clear") == "ok"
            present("hud-frame")
            time.sleep(0.26)

            def list_pixels(check):
                # The settings reply can arrive before the next list and ROWS refreshes.
                for _ in range(6):
                    assert present("hud-frame")[0] == 0.5
                    right, left = int(command("hud-rightmost")), int(command("module-left"))
                    if check(right, left):
                        return left
                raise AssertionError((right, left))

            def blank(right, _left):
                return right == -1

            assert expect("hud.show_module_list", True, set_field("hud.show_module_list", True))["applied"]
            list_pixels(blank)
            movement = set_field("hud.hidden_module_categories", 11)  # Only Movement is visible.
            assert expect("hud.hidden_module_categories", 11, movement)["applied"]
            expect("hud.show_module_list", True, movement)
            list_pixels(lambda right, left: right >= 0 and max(json.loads(command("hud-green-runs"))) > 0)

            control("hud-list 4")  # Host snapshot supplies alternate text, details and a key.
            host = http()
            for name in ("show_module_list", "show_module_details", "show_module_keys", "lowercase_modules"):
                expect("hud." + name, True, host)
            expect("hud.hidden_module_categories", 0, host)
            with_key = list_pixels(lambda right, left: 0 <= left <= right)
            no_keys = set_field("hud.show_module_keys", False)
            expect("hud.show_module_details", True, no_keys)
            expect("hud.lowercase_modules", True, no_keys)
            without_key = list_pixels(lambda right, left: with_key < left <= right)
            set_field("hud.show_module_details", False)
            without_details = list_pixels(lambda right, left: without_key < left <= right)
            set_field("hud.lowercase_modules", False)
            basic = list_pixels(lambda right, left: without_details < left <= right)
            set_field("hud.show_module_list", False)
            list_pixels(blank)
            set_field("hud.show_module_list", True)
            list_pixels(lambda right, left: left == basic)  # Reuses the red host snapshot.
            set_field("hud.hidden_module_categories", 4)
            list_pixels(blank)
            set_field("hud.hidden_module_categories", 0)
            list_pixels(lambda right, left: left == basic)

            set_field("hud.scale", 0.95)  # Keep the GUI tick fixed while the right edge is recomputed.
            enlarged = list_pixels(lambda right, left: 160 <= right < 176 and 0 <= left <= right)
            set_field("hud.module_scale", 0.75)
            small = list_pixels(lambda right, left: 160 <= right < 176 and enlarged < left <= right)
            set_field("hud.module_scale", 1.25)
            list_pixels(lambda right, left: 160 <= right < 176 and 0 <= left < small)
            set_field("hud.module_scale", 1.1)
            set_field("hud.scale", 0.625)

            control("hud-list 0")
            expect("hud.show_module_list", False)
            set_field("sprint.enabled", False)
            set_field("sprint.hud_key", 66)
            control("stop")
            present("swap")
            assert command("graphics-stop") == "ok"
            control(f"start {version_id} false")
            restored = wait(lambda state: state["connected"] and state["applied"])
            expect("sprint.hud_key", 66, restored)
            expect("sprint.enabled", False, restored)
            expect("hud.show_module_list", True, restored)
            expect("hud.show_module_details", False, restored)
            expect("hud.show_module_keys", False, restored)
            expect("hud.lowercase_modules", False, restored)
            expect("hud.hidden_module_categories", 0, restored)
            print(version, "HUD list live source, hidden categories, host appearance and resize verified in WGL")

            set_field("trajectories.enabled", False)
            assert command("drops-graphics") == "true"
            assert command("drops-scene") == "ok"
            control("hud-off")
            assert command("gui-tick-set 0") == "ok"
            present("swap")
            present("drops-frame")
            empty_drops = json.loads(command("drops-pixels"))
            assert expect("item_esp.enabled", False)
            expect("item_esp.show_count", False, set_field("item_esp.show_count", False))
            expect("item_esp.show_count", False, http())
            assert expect("item_esp.enabled", True, set_field("item_esp.enabled", True))["applied"]
            expect("item_esp.show_count", False)
            expect("item_esp.show_count", True, set_field("item_esp.show_count", True))
            assert int(command("secondary-texture 3553")) > 0
            present("drops-frame")
            default_drops = json.loads(command("drops-pixels"))
            assert min(default_drops) >= 0 and default_drops[:11] != empty_drops[:11], (empty_drops, default_drops)
            set_field("item_esp.range", 0)
            control("drops-config 1 0 0 false 1 1 1")  # Host selects only diamonds, using red.
            drops = set_field("item_esp.effect_strength", 0.5)
            expect("item_esp.diamond_red", 1, drops)
            expect("item_esp.emerald_enabled", False, drops)
            assert expect("item_esp.enabled", False, set_field("item_esp.enabled", False))["applied"]
            present("drops-frame")
            disabled_drops = json.loads(command("drops-pixels"))
            assert disabled_drops[:11] == empty_drops[:11], (empty_drops, disabled_drops)
            control("stop")
            present("swap")
            assert command("graphics-stop") == "ok"

            control(f"start {version_id} false")
            restored_visuals = wait(lambda state: state["connected"] and state["applied"])
            expect("item_esp.effect_strength", 0.5, restored_visuals)
            expect("item_esp.enabled", False, restored_visuals)
            assert command("trajectory-graphics-compat") == "true"
            control("hud-off")
            assert command("player-skeleton-scene 0") == "ok"
            assert command("player-tags-peer -4 16 3.5 false -0.25 0.25") == "ok"
            if version_id != 0:
                assert command("warning-eye-height 0 0") == "ok"
            control("player-tags-equipment-v2 3")
            tags = set_field("name_tags.show_health", False)
            expect("name_tags.enabled", False, tags)
            expect("name_tags.show_armor", True, tags)
            expect("name_tags.show_held", True, tags)
            set_field("name_tags.show_armor", False)
            set_field("name_tags.show_held", False)
            present("swap")

            def name_tag_pixels():
                present("trajectory-frame")
                return json.loads(command("trajectory-pixels")) + json.loads(command("player-tags-pixels"))

            empty_tags = name_tag_pixels()
            assert expect("name_tags.enabled", True, set_field("name_tags.enabled", True))["applied"]
            assert command("gui-tick") == "ok"
            assert int(command("secondary-texture 3553")) > 0
            tags_pixels = name_tag_pixels()
            assert min(tags_pixels) >= 0 and tags_pixels != empty_tags, (empty_tags, tags_pixels)
            assert expect("name_tags.enabled", False, set_field("name_tags.enabled", False))["applied"]
            disabled_tags = name_tag_pixels()
            assert disabled_tags == empty_tags, (empty_tags, disabled_tags)
            print(version, "Item ESP and Name Tags settings, host merging, and WGL toggles passed")

            def model_pixels():
                assert command("gui-tick") == "ok"
                present("trajectory-frame")
                return json.loads(command("trajectory-pixels"))

            assert command("player-skeleton-scene 0") == "ok"
            assert command("radar-view 0 0 0.5 false") == "ok"
            staged = set_field("outlines.outline_width", 1.5)
            expect("outlines.enabled", False, staged)
            expect("outlines.outline_width", 1.5, staged)
            expect("outlines.effect_strength", 7.7, set_field("outlines.effect_strength", 7.7))
            expect("outlines.effect_strength", 20, set_field("outlines.effect_strength", 20))
            assert model_pixels() == [0, 0]
            set_field("outlines.fixed_rgb", True)
            assert expect("outlines.enabled", True, set_field("outlines.enabled", True))["applied"]
            drawn = model_pixels()
            if drawn == [0, 0]:
                drawn = model_pixels()  # The model consumes the next published player batch.
            assert drawn[0] > 0 and drawn[1] == 0, drawn
            control("player-model-config 1 24 true true 3")
            merged = set_field("outlines.outline_width", 1.25)
            expect("outlines.range", 24, merged)
            expect("outlines.extended_effect", True, merged)
            expect("outlines.show_invisible", True, merged)
            assert expect("outlines.enabled", False, set_field("outlines.enabled", False))["applied"]
            assert model_pixels() == [0, 0]

            control("stop")
            present("swap")
            assert command("graphics-stop") == "ok"
            control(f"start {version_id} false")
            restored_lines = wait(lambda state: state["connected"] and state["applied"])
            expect("outlines.outline_width", 1.25, restored_lines)
            expect("outlines.extended_effect", False, restored_lines)
            assert command("trajectory-graphics") == "true"
            assert command("module3-scene") == "ok"
            control("hud-theme 5")
            control("hud-on")

            def tracer_pixels():
                assert command("gui-tick") == "ok"
                assert command("module3-clear") == "ok"
                present("swap")
                return json.loads(command("module3-pixels"))

            empty_arrows = tracer_pixels()
            assert expect("tracers.enabled", True, set_field("tracers.enabled", True))["applied"]
            ring = tracer_pixels()
            assert ring[0] > 0 and ring != empty_arrows, (empty_arrows, ring)
            set_field("tracers.mode", 2)
            projected = tracer_pixels()
            assert projected[0] > 0 and projected != ring, (ring, projected)
            control("module3-config 2 32 3")
            merged = set_field("tracers.pulse_nearby", True)
            expect("tracers.range", 32, merged)
            expect("tracers.hide_onscreen", True, merged)
            expect("tracers.show_invisible", True, merged)
            assert expect("tracers.enabled", False, set_field("tracers.enabled", False))["applied"]
            assert tracer_pixels() == empty_arrows
            print(version, "Tracers and Outlines settings, host merging, and WGL toggles passed")

            if version_id == 0:
                control("stop")
                present("swap")
                assert command("graphics-stop") == "ok"
                control(f"start {version_id} false")
                wait(lambda state: state["connected"] and state["applied"])
                assert command("module14-graphics") == "true"
                assert command("module14-scene") == "ok"
                expect("chams.enabled", False, set_field("chams.visible_green", 0.25))
                assert expect("chams.enabled", True, set_field("chams.enabled", True))["applied"]
                present("swap")

                def chams_state():
                    return json.loads(command("module14-state"))

                def select_model():
                    assert command("module14-enable 0xb60") == "ok"
                    assert command("module14-translate 5 2.375 -12") == "ok"
                    assert command("module14-scale 0.9375") == "ok"

                select_model()
                assert chams_state() == [1, 0, 1, -1100000, 1, 0.25, 0, 1]
                present("swap")
                control("module14-config 3")
                chams = set_field("chams.occluded_red", 0.5)
                expect("chams.visible_green", 0, chams)
                expect("chams.polygon_offset", True, chams)
                select_model()
                assert chams_state() == [1, 0, 1, -1100000, 1, 0, 0, 1]
                assert expect("chams.enabled", False, set_field("chams.enabled", False))["applied"]
                present("swap")
                assert chams_state() == [0, 1, 1, 1100000, 1, 1, 1, 1]
                control("stop")
                present("swap")
                assert command("graphics-stop") == "ok"
                control(f"start {version_id} false")
                restored_chams = wait(lambda state: state["connected"] and state["applied"])
                expect("chams.visible_green", 0.25, restored_chams)
                expect("chams.occluded_red", 0.5, restored_chams)
                assert command("trajectory-graphics") == "true"
                print(version, "Chams settings, host merging, GL state and reconnect passed")

            control("hud-off")
            assert command("trajectory-scene entity") == "ok"
            assert command("associated-close-view") == "ok"
            control("hud-radar-policy 0 41")
            expect("target_indicator.enabled", False)
            assert expect("target_indicator.red", 0.5, set_field("target_indicator.red", 0.5))["applied"]
            expect("target_indicator.red", 0.5, http())
            expect("target_indicator.red", 0.5, http())
            assert expect("target_indicator.mode", 1, set_field("target_indicator.mode", 1))["applied"]
            assert expect("target_indicator.enabled", True, set_field("target_indicator.enabled", True))["applied"]
            expect("target_indicator.red", 0.5)

            def marker_pixels(frame="trajectory-frame"):
                assert command("gui-tick") == "ok"
                present(frame)
                return json.loads(command("trajectory-pixels"))

            present("swap")
            focused = command("trajectory-focus") == "true"
            if not focused and command("panel-window-prepare") == "true":
                focused = command("panel-window-focus") == "true"
            if focused:
                disk = marker_pixels()
                assert disk[0] > 0 and disk[1] == 0, disk
                assert marker_pixels("trajectory-frame-cull-all") == [0, 0]
                assert expect("target_indicator.mode", 0, set_field("target_indicator.mode", 0))["applied"]
                assert command("trajectory-scene entity") == "ok"
                deadline = time.monotonic() + 3.2  # Allow a full three-second pulse.
                while True:
                    cylinder = marker_pixels("trajectory-frame-cull-all")
                    if cylinder[0] > 0:
                        break
                    assert time.monotonic() < deadline, cylinder
                print(version, "Target Indicator disk and cylinder rendered in the foreground fixture")
            else:
                assert marker_pixels() == [0, 0]
                print(version, "Target Indicator background gate passed; foreground activation unavailable")
            control("associated-marker 1")
            expect("target_indicator.mode", 1)
            assert expect("target_indicator.enabled", False, set_field("target_indicator.enabled", False))["applied"]
            assert marker_pixels() == [0, 0]
            print(version, "Target Indicator settings and disable passed")

            assert command("player-skeleton-scene 256") == "ok"
            expect("player_esp.enabled", False, set_field("player_esp.world_box_mode", 2))
            set_field("player_esp.world_box_fixed_rgb", True)
            staged = set_fields([
                ("player_esp.world_box_green", 0), ("player_esp.world_box_blue", 0),
                ("player_esp.skeleton_cpu_green", 0), ("player_esp.skeleton_cpu_blue", 0),
            ])
            expect("player_esp.skeleton_cpu_green", 0, staged)
            expect("player_esp.skeleton_cpu_blue", 0, staged)
            assert expect("player_esp.enabled", True, set_field("player_esp.enabled", True))["applied"]
            for _ in range(3):
                red, cyan = marker_pixels()
                if red:
                    break
            assert red > 0 and cyan == 0, (red, cyan)
            control("player-boxes-config 3 1 true false")
            control("player-skeleton-config-v2 1 24 true true")
            merged_players = set_field("player_esp.skeleton_cpu_green", 0.5)
            expect("player_esp.world_box_range", 8, merged_players)
            expect("player_esp.world_box_invisible", True, merged_players)
            expect("player_esp.world_box_mode", 3, merged_players)
            expect("player_esp.skeleton_gpu_color", 1, merged_players)
            expect("player_esp.skeleton_range", 24, merged_players)
            expect("player_esp.skeleton_invisible", True, merged_players)
            screen_players = set_field("player_esp.screen_health", True)
            expect("player_esp.screen_health", True, screen_players)
            expect("player_esp.skeleton_cpu_green", 0.5, screen_players)
            changed_red = set_fields([("player_esp.world_box_red", 0.25), ("player_esp.skeleton_cpu_red", 0.25)])
            expect("player_esp.skeleton_cpu_red", 0.25, changed_red)
            expect("player_esp.skeleton_cpu_green", 0.5, changed_red)
            changed_blue = set_fields([("player_esp.screen_box_blue", 0.75), ("player_esp.skeleton_cpu_blue", 0.75)])
            expect("player_esp.skeleton_cpu_blue", 0.75, changed_blue)
            expect("player_esp.skeleton_cpu_green", 0.5, changed_blue)
            expect("player_esp.skeleton_gpu_color", 1, changed_blue)
            expect("player_esp.screen_box", False, screen_players)
            expect("player_esp.world_boxes", True, screen_players)
            expect("player_esp.skeleton", True, screen_players)
            assert expect("player_esp.enabled", False, set_field("player_esp.enabled", False))["applied"]
            assert marker_pixels() == [0, 0]
            print(version, "Player ESP WebUI settings, WGL boxes, host merge, and disable passed")

            # The page's single Box/Box mode rows switch the split 3D and 2D families.
            state = set_fields([
                ("player_esp.enabled", 1), ("player_esp.world_boxes", 1),
                ("player_esp.world_box_mode", 2), ("player_esp.screen_box", 0),
                ("player_esp.skeleton", 0), ("player_esp.screen_health", 0),
            ])
            expect("player_esp.enabled", True, state)
            expect("player_esp.world_boxes", True, state)
            expect("player_esp.world_box_mode", 2, state)
            expect("player_esp.screen_box", False, state)
            state = set_fields([
                ("player_esp.enabled", 1), ("player_esp.world_boxes", 0),
                ("player_esp.screen_box", 1), ("player_esp.screen_box_mode", 1),
                ("player_esp.screen_box_fixed_rgb", 1), ("player_esp.screen_box_red", 0.25),
                ("player_esp.screen_box_green", 0.5), ("player_esp.screen_box_blue", 0.75),
                ("player_esp.screen_box_width", 0.5),
            ])
            expect("player_esp.enabled", True, state)
            expect("player_esp.world_boxes", False, state)
            expect("player_esp.screen_box", True, state)
            expect("player_esp.screen_box_mode", 1, state)
            expect("player_esp.screen_box_fixed_rgb", True, state)
            expect("player_esp.screen_box_red", 0.25, state)
            expect("player_esp.skeleton_cpu_red", 0.25, state)
            expect("player_esp.skeleton_cpu_green", 0.5, state)
            expect("player_esp.skeleton_cpu_blue", 0.75, state)
            expect("player_esp.screen_box_width", 0.5, state)
            state = set_fields([
                ("player_esp.world_boxes", 0), ("player_esp.screen_box", 0),
                ("player_esp.screen_box_mode", 1),
            ])
            expect("player_esp.world_boxes", False, state)
            expect("player_esp.screen_box", False, state)
            expect("player_esp.enabled", False, state)
            set_field("player_esp.enabled", False)
            print(version, "Player ESP Box mode 3D/2D composite switches passed")

            assert expect("options.inputs_enabled", True, set_field("options.inputs_enabled", True))["applied"]
            expect("options.clear_jump_delay", True)
            expect("options.clear_miss_time", False, set_field("options.clear_miss_time", False))

            def jump_phase():
                assert command("interaction-module28-state") == "ok"
                present("trajectory-frame-no-clear")
                assert command("gui-tick") == "ok"
                assert command("hud-depth-clear") == "ok"
                assert int(command("secondary-texture 3553")) > 0
                return command("interaction-module28-values")

            assert command("chat-close") == "ok"
            focused = command("trajectory-focus") == "true"
            assert jump_phase() == ("0 11" if focused else "9 11")
            assert expect("options.inputs_enabled", False, set_field("options.inputs_enabled", False))["applied"]
            assert jump_phase() == "9 11"
            print(version, "Options WebUI input phase and disable passed" if focused else
                  "Options WebUI and background gate passed; foreground activation unavailable")

            if version_id:
                assert command("offhand-totem-scene") == "ok"
                assert command("offhand-totem-health 10 20") == "ok"
                assert command("offhand-totem-effects false false") == "ok"
                present("trajectory-frame-no-clear")
                assert command("offhand-totem-state").split()[:3] == ["0", "-1", "836"]
                set_field("auto_totem.health_threshold", 9)
                assert expect("auto_totem.enabled", True, set_field("auto_totem.enabled", True))["applied"]

                def totem_phase():
                    assert command("gui-tick") == "ok"
                    assert command("offhand-totem-clear 256") == "ok"
                    present("trajectory-frame-no-clear")
                    return command("offhand-totem-state").split()[:3]

                assert totem_phase() == ["0", "-1", "836"]
                set_field("auto_totem.health_threshold", 10)
                assert totem_phase() == ["1", "4", "1215"]
                assert expect("auto_totem.enabled", False, set_field("auto_totem.enabled", False))["applied"]
                print(version, "Auto Totem WebUI threshold and offhand exchange passed")

            control("stop")
            present("swap")
            assert command("graphics-stop") == "ok"
            control(f"start {version_id} false")
            wait(lambda state: state["connected"] and state["applied"])
            control("hud-off")
            assert command("drops-graphics") == "true"
            assert command("bed-scene PAIRED") == "ok"
            assert command("chat-close") == "ok"

            def block_frame(*, advance=True):
                if advance:
                    assert command("gui-tick") == "ok"
                present("drops-frame-depth-write")
                pixels = json.loads(command("drops-pixels"))
                assert len(pixels) == 12 and min(pixels) >= 0, pixels
                return pixels[0], pixels[6], pixels[10]

            assert block_frame() == (0, 0, 0)
            set_field("block_esp.chunk_span", 7)
            set_field("block_esp.bed_red", 0)
            set_field("block_esp.bed_blue", 0)
            assert expect("block_esp.enabled", True, set_field("block_esp.enabled", True))["applied"]
            for _ in range(5):
                red, green, blue = block_frame()
                if green:
                    break
            assert red == blue == 0 and green > 0, (red, green, blue)
            check_block_bloom(version, set_fields, expect, block_frame)
            control("blocks-config 1 1 9 1 0.75 true")
            merged_blocks = set_field("block_esp.bed_blue", 0.25)
            expect("block_esp.chunk_span", 9, merged_blocks)
            expect("block_esp.box_mode", 1, merged_blocks)
            expect("block_esp.validate", True, merged_blocks)
            expect("block_esp.effect_strength", 0.75, merged_blocks)
            expect("block_esp.bed_red", 1, merged_blocks)
            expect("block_esp.obsidian", True, merged_blocks)
            assert expect("block_esp.enabled", False, set_field("block_esp.enabled", False))["applied"]
            assert block_frame() == (0, 0, 0)
            print(version, "Block ESP WebUI settings, WGL pixels, and host merge passed")
            print(version, "578 fields / 44 cards: typed patches, HUD key labels and sparse reconnect passed")
            return True
        finally:
            if process:
                process.terminate(); _, error = process.communicate(timeout=5)
                assert not error, error
            control("stop"); present("swap")
