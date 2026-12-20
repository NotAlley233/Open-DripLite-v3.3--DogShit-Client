// Runtime-owned field snapshots and patches. Included in runtime.cpp so each
// patch can reuse the existing module setters under one runtime lock.
namespace {

using ControlField = opendrip::control::Field;
using ControlValues = std::array<std::optional<double>, static_cast<size_t>(ControlField::count)>;

constexpr std::array hud_header_fields{
    std::pair{ControlField::hud_badge, &OpenDripJvmHudHeaderV1::show_badge},
    std::pair{ControlField::hud_title, &OpenDripJvmHudHeaderV1::show_title},
    std::pair{ControlField::hud_title_version, &OpenDripJvmHudHeaderV1::show_version},
    std::pair{ControlField::hud_title_lowercase, &OpenDripJvmHudHeaderV1::lowercase},
};

constexpr std::array friends_flags{
    std::pair{ControlField::friends_middle_button, &OpenDripJvmHudRadarRosterV1::middle_button},
    std::pair{ControlField::friends_hide_members, &OpenDripJvmHudRadarRosterV1::hide_members},
    std::pair{ControlField::friends_tint_members, &OpenDripJvmHudRadarRosterV1::tint_members},
};

constexpr std::array friends_channels{
    std::pair{ControlField::friends_red, &OpenDripJvmHudRadarRosterV1::red},
    std::pair{ControlField::friends_green, &OpenDripJvmHudRadarRosterV1::green},
    std::pair{ControlField::friends_blue, &OpenDripJvmHudRadarRosterV1::blue},
};

constexpr std::array anti_bot_flags{
    std::pair{ControlField::anti_bot_enabled, &OpenDripJvmHudPlayerExclusionsV1::enabled},
    std::pair{ControlField::anti_bot_apply_to_radar, &OpenDripJvmHudPlayerExclusionsV1::apply_to_radar},
    std::pair{ControlField::anti_bot_require_roster, &OpenDripJvmHudPlayerExclusionsV1::require_roster},
    std::pair{ControlField::anti_bot_require_visible, &OpenDripJvmHudPlayerExclusionsV1::require_visible},
    std::pair{ControlField::anti_bot_require_grounded, &OpenDripJvmHudPlayerExclusionsV1::require_grounded},
    std::pair{ControlField::anti_bot_require_movement, &OpenDripJvmHudPlayerExclusionsV1::require_movement},
};

constexpr std::array team_flags{
    std::pair{ControlField::teams_match_object, &OpenDripJvmHudRadarPolicyV1::match_team_object},
    std::pair{ControlField::teams_match_prefix, &OpenDripJvmHudRadarPolicyV1::match_team_prefix},
    std::pair{ControlField::teams_hide_teammates, &OpenDripJvmHudRadarPolicyV1::hide_teammates},
    std::pair{ControlField::teams_tint_teammates, &OpenDripJvmHudRadarPolicyV1::tint_teammates},
};

constexpr std::array team_channels{
    std::pair{ControlField::teams_red, &OpenDripJvmHudRadarPolicyV1::teammate_red},
    std::pair{ControlField::teams_green, &OpenDripJvmHudRadarPolicyV1::teammate_green},
    std::pair{ControlField::teams_blue, &OpenDripJvmHudRadarPolicyV1::teammate_blue},
};

constexpr std::array macro_key_fields{
    ControlField::macros_rod_key, ControlField::macros_throwable_key, ControlField::macros_pearl_key,
    ControlField::macros_apple_key, ControlField::macros_head_key, ControlField::macros_potion_key,
};

const char* default_healing_effect(GameVersion version) {
    return version == GameVersion::legacy ? "potion.heal" : "effect.minecraft.instant_health";
}

constexpr std::array item_esp_category_fields{
    std::array{ControlField::item_esp_diamond_enabled, ControlField::item_esp_diamond_red,
        ControlField::item_esp_diamond_green, ControlField::item_esp_diamond_blue},
    std::array{ControlField::item_esp_emerald_enabled, ControlField::item_esp_emerald_red,
        ControlField::item_esp_emerald_green, ControlField::item_esp_emerald_blue},
    std::array{ControlField::item_esp_iron_enabled, ControlField::item_esp_iron_red,
        ControlField::item_esp_iron_green, ControlField::item_esp_iron_blue},
    std::array{ControlField::item_esp_gold_enabled, ControlField::item_esp_gold_red,
        ControlField::item_esp_gold_green, ControlField::item_esp_gold_blue},
    std::array{ControlField::item_esp_golden_apple_enabled, ControlField::item_esp_golden_apple_red,
        ControlField::item_esp_golden_apple_green, ControlField::item_esp_golden_apple_blue},
    std::array{ControlField::item_esp_weapons_enabled, ControlField::item_esp_weapons_red,
        ControlField::item_esp_weapons_green, ControlField::item_esp_weapons_blue},
    std::array{ControlField::item_esp_other_enabled, ControlField::item_esp_other_red,
        ControlField::item_esp_other_green, ControlField::item_esp_other_blue},
};

// Local first-use policy. Both captures select the shared world filter at
// config+0x6c4 == 0 and read its strength from +0x6c8. Neither stores the
// original profile's values. Explicit host settings and drafts take precedence.
constexpr int32_t default_graphics_mode = 0; // Fancy
constexpr float default_bloom = 0.5f;

constexpr DroppedItemOptions default_item_esp{
    {8, {{
        {true, {0.20f, 0.90f, 1.00f}}, {true, {0.20f, 1.00f, 0.35f}},
        {true, {0.80f, 0.85f, 0.90f}}, {true, {1.00f, 0.75f, 0.20f}},
        {true, {1.00f, 0.94f, 0.30f}}, {true, {1.00f, 0.45f, 0.22f}},
        {false, {0.78f, 0.78f, 0.78f}},
    }}},
    0, default_graphics_mode, default_bloom, false,
};

constexpr OpenDripJvmPlayerTagsV1 default_name_tags{
    sizeof(OpenDripJvmPlayerTagsV1), 64, 1.0f, 1.0f, 1.0f,
    0, 0, 0, 0, // Enabled, invisible players, exclusions, fixed scale.
    1, 1, 0, 1, // Health, distance, custom color, translucent background.
    0,           // Legacy host font.
};

constexpr OpenDripJvmModule3V1 default_tracers{
    sizeof(OpenDripJvmModule3V1), 1, 64, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f,
    0, 0, 0, 0, // Enabled, invisible players, exclusions, hide onscreen.
    0, 0, 1,    // Distance color, pulse, fixed color.
};

constexpr OpenDripJvmPlayerModelV1 default_outlines{
    sizeof(OpenDripJvmPlayerModelV1), 64, 0.90f, 0.32f, 0.24f, 0.5f, 1.0f,
    0, 0, 0, 0, 0, // Enabled, invisible players, exclusions, fixed color, extended effect.
};

constexpr OpenDripJvmModule14V1 default_chams{
    sizeof(OpenDripJvmModule14V1), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
    0, 1, 1, 0, 0, // Enabled, polygon offset, tint, exclusions, associated target.
};

// Local OpenDrip first-enable defaults; the native config object is outside
// both captures. Scalar values and picker RGB follow the page snapshot defaults.
constexpr OpenDripJvmHudRadarV1 default_radar{
    sizeof(OpenDripJvmHudRadarV1), 0, 0.75f, 64, 0, 0,
    0.86f, 0.20f, 0.98f,
    1.0f, 1.0f, 1.0f,
    1.0f, 0.0f, 0.0f,
};

constexpr OpenDripJvmTrajectoryV1 default_trajectory{
    sizeof(OpenDripJvmTrajectoryV1),
    0, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0, // Enabled, preview, line, block/entity hit, solid, GL line, radar, arrows/fireballs/others.
    0.0f, 1.0f, 0.0f,                // Near/base line: page Close color.
    0.0f, 1.0f, 1.0f,                // Block marker: page Show block hit color.
    {1.0f, 0.784f, 0.0f},            // Arrows: page Show arrows color.
    {1.0f, 0.0f, 0.0f},              // Fireballs: page Show fireballs color.
    {1.0f, 1.0f, 1.0f},              // Throwables: page Show others color.
};

// Local OpenDrip first-enable defaults for modules whose native configuration
// is outside both captures. Values are chosen for each module's function when
// enabled; every module itself still starts disabled.
constexpr OpenDripJvmHudFireballWarningV1 default_fireball_warning{
    sizeof(OpenDripJvmHudFireballWarningV1), 1, 0, 1, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, nullptr,
};
constexpr OpenDripJvmReachRangeV1 default_reach_range{sizeof(OpenDripJvmReachRangeV1), 1, 3.0f, 3.2f};
constexpr OpenDripJvmFastBreakV1 default_fast_break{
    sizeof(OpenDripJvmFastBreakV1), 0, 2.0f, 1, 0, 0, 0,
};
constexpr OpenDripJvmFastPlaceV1 default_fast_place{sizeof(OpenDripJvmFastPlaceV1), 0, 1};
constexpr OpenDripJvmModule37V1 default_timer{
    sizeof(OpenDripJvmModule37V1), 0, 0, 1.5f, 1, 0, 0, 0, 0,
};
constexpr OpenDripJvmLagRangeV1 default_lag_range{
    sizeof(OpenDripJvmLagRangeV1), 200, 1, 1, 0, 1, 1, 1,
};
constexpr OpenDripJvmModule13V1 default_bridge_assist{
    sizeof(OpenDripJvmModule13V1), 1, 1, 0.19f, 1, 0, 0,
};
constexpr OpenDripJvmModule44V1 default_hit_select{sizeof(OpenDripJvmModule44V1), 5, 1, 1};

constexpr std::array block_esp_category_fields{
    std::array{ControlField::block_esp_emerald_ore, ControlField::block_esp_emerald_ore_red,
        ControlField::block_esp_emerald_ore_green, ControlField::block_esp_emerald_ore_blue},
    std::array{ControlField::block_esp_diamond_ore, ControlField::block_esp_diamond_ore_red,
        ControlField::block_esp_diamond_ore_green, ControlField::block_esp_diamond_ore_blue},
    std::array{ControlField::block_esp_gold_ore, ControlField::block_esp_gold_ore_red,
        ControlField::block_esp_gold_ore_green, ControlField::block_esp_gold_ore_blue},
    std::array{ControlField::block_esp_iron_ore, ControlField::block_esp_iron_ore_red,
        ControlField::block_esp_iron_ore_green, ControlField::block_esp_iron_ore_blue},
    std::array{ControlField::block_esp_lapis_ore, ControlField::block_esp_lapis_ore_red,
        ControlField::block_esp_lapis_ore_green, ControlField::block_esp_lapis_ore_blue},
    std::array{ControlField::block_esp_redstone_ore, ControlField::block_esp_redstone_ore_red,
        ControlField::block_esp_redstone_ore_green, ControlField::block_esp_redstone_ore_blue},
    std::array{ControlField::block_esp_quartz_ore, ControlField::block_esp_quartz_ore_red,
        ControlField::block_esp_quartz_ore_green, ControlField::block_esp_quartz_ore_blue},
    std::array{ControlField::block_esp_spawner, ControlField::block_esp_spawner_red,
        ControlField::block_esp_spawner_green, ControlField::block_esp_spawner_blue},
    std::array{ControlField::block_esp_chest, ControlField::block_esp_chest_red,
        ControlField::block_esp_chest_green, ControlField::block_esp_chest_blue},
    std::array{ControlField::block_esp_ender_chest, ControlField::block_esp_ender_chest_red,
        ControlField::block_esp_ender_chest_green, ControlField::block_esp_ender_chest_blue},
    std::array{ControlField::block_esp_bed, ControlField::block_esp_bed_red,
        ControlField::block_esp_bed_green, ControlField::block_esp_bed_blue},
    std::array{ControlField::block_esp_obsidian, ControlField::block_esp_obsidian_red,
        ControlField::block_esp_obsidian_green, ControlField::block_esp_obsidian_blue},
    std::array{ControlField::block_esp_ancient_debris, ControlField::block_esp_ancient_debris_red,
        ControlField::block_esp_ancient_debris_green, ControlField::block_esp_ancient_debris_blue},
};
static_assert(block_esp_category_fields.size() == static_cast<size_t>(opendrip::BlockHighlightCategory::count));

constexpr BlockHighlightOptions default_block_esp{
    {0, 5, 1.0f, 0, {{
        {true, {0.20f, 1.00f, 0.35f}},  // Emerald
        {true, {0.20f, 0.90f, 1.00f}},  // Diamond
        {false, {1.00f, 0.75f, 0.20f}}, // Gold
        {false, {0.80f, 0.85f, 0.90f}}, // Iron
        {false, {0.25f, 0.46f, 1.00f}}, // Lapis
        {false, {0.96f, 0.22f, 0.20f}}, // Redstone
        {false, {0.98f, 0.90f, 0.81f}}, // Quartz
        {true, {0.77f, 0.48f, 1.00f}},  // Spawner
        {true, {1.00f, 0.70f, 0.30f}},  // Chest
        {true, {0.55f, 0.36f, 0.90f}},  // Ender chest
        {true, {1.00f, 0.30f, 0.42f}},  // Bed
        {false, {0.51f, 0.37f, 0.85f}}, // Obsidian
        {true, {0.95f, 0.56f, 0.34f}},  // Ancient debris
    }}},
    0, default_graphics_mode, default_bloom,
};

constexpr std::array options_input_fields{
    std::pair{ControlField::options_clear_jump_delay, &opendrip::Module28Options::clear_jump_delay},
    std::pair{ControlField::options_resume_food_use, &opendrip::Module28Options::resume_food_use},
    std::pair{ControlField::options_clear_miss_time, &opendrip::Module28Options::clear_miss_time},
};

constexpr OpenDripJvmPlayerBoxesV1 default_player_boxes{
    sizeof(OpenDripJvmPlayerBoxesV1), 3, default_graphics_mode, 64,
    1.0f, 1.0f, 1.0f, 0.5f, default_bloom,
    1, 0, 0, 0,
};
constexpr OpenDripJvmPlayerSkeletonV1 default_player_skeleton{
    sizeof(OpenDripJvmPlayerSkeletonV1), 64, default_graphics_mode,
    0, 0, 0, 0,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
};
constexpr OpenDripJvmPlayerScreenOverlayV2 default_player_screen{
    sizeof(OpenDripJvmPlayerScreenOverlayV2), 64, 1, 0.0f, 1.0f,
    1.0f, 1.0f, 1.0f,
    0, 0, 0, 0, 0, 0, 0, 0, 0,
};

template<typename Visit>
void visit_item_esp_fields(DroppedItemOptions& options, Visit visit) {
    visit(ControlField::item_esp_range, options.collection.range);
    visit(ControlField::item_esp_box_mode, options.box_mode);
    visit(ControlField::item_esp_allow_axe, options.allow_axe);
    visit(ControlField::item_esp_effect, options.effect_mode);
    visit(ControlField::item_esp_effect_strength, options.effect_strength);
    static_assert(item_esp_category_fields.size() == std::tuple_size_v<opendrip::DroppedItemCategories>);
    for (size_t index = 0; index < item_esp_category_fields.size(); ++index) {
        const auto& fields = item_esp_category_fields[index];
        auto& category = options.collection.categories[index];
        visit(fields[0], category.enabled);
        for (size_t channel = 0; channel < category.rgb.size(); ++channel) {
            visit(fields[channel + 1], category.rgb[channel]);
        }
    }
}

template<typename Visit>
void visit_name_tags_fields(OpenDripJvmPlayerTagsV1& options, OpenDripJvmPlayerTagEquipmentV2& equipment, Visit visit) {
    visit(ControlField::name_tags_range, options.range_limit);
    visit(ControlField::name_tags_invisible, options.show_invisible);
    visit(ControlField::name_tags_excluded, options.hide_excluded);
    visit(ControlField::name_tags_fixed_scale, options.fixed_scale);
    visit(ControlField::name_tags_health, options.show_health);
    visit(ControlField::name_tags_distance, options.show_distance);
    visit(ControlField::name_tags_custom_color, options.custom_color);
    visit(ControlField::name_tags_red, options.red);
    visit(ControlField::name_tags_green, options.green);
    visit(ControlField::name_tags_blue, options.blue);
    visit(ControlField::name_tags_background, options.translucent_background);
    visit(ControlField::name_tags_legacy_font, options.legacy_host_text);
    visit(ControlField::name_tags_armor, equipment.show_armor);
    visit(ControlField::name_tags_held, equipment.show_held);
    visit(ControlField::name_tags_annotations, equipment.show_annotations);
}

template<typename Visit>
void visit_tracers_fields(OpenDripJvmModule3V1& options, Visit visit) {
    visit(ControlField::tracers_mode, options.mode);
    visit(ControlField::tracers_range, options.distance_limit);
    visit(ControlField::tracers_invisible, options.show_invisible);
    visit(ControlField::tracers_excluded, options.hide_excluded);
    visit(ControlField::tracers_hide_onscreen, options.hide_onscreen);
    visit(ControlField::tracers_distance_color, options.color_by_distance);
    visit(ControlField::tracers_pulse, options.pulse_nearby);
    visit(ControlField::tracers_fixed_rgb, options.fixed_rgb);
    visit(ControlField::tracers_red, options.red);
    visit(ControlField::tracers_green, options.green);
    visit(ControlField::tracers_blue, options.blue);
    visit(ControlField::tracers_scale, options.scale_adjustment);
    visit(ControlField::tracers_dist_adjust, options.distance_adjustment);
}

template<typename Visit>
void visit_outlines_fields(OpenDripJvmPlayerModelV1& options, Visit visit) {
    visit(ControlField::outlines_range, options.distance_limit);
    visit(ControlField::outlines_invisible, options.show_invisible);
    visit(ControlField::outlines_excluded, options.hide_excluded);
    visit(ControlField::outlines_fixed_rgb, options.fixed_rgb);
    visit(ControlField::outlines_red, options.red);
    visit(ControlField::outlines_green, options.green);
    visit(ControlField::outlines_blue, options.blue);
    visit(ControlField::outlines_width, options.outline_width);
    visit(ControlField::outlines_extended, options.extended_effect);
    visit(ControlField::outlines_strength, options.effect_strength);
}

template<typename Visit>
void visit_chams_fields(OpenDripJvmModule14V1& options, Visit visit) {
    visit(ControlField::chams_offset, options.polygon_offset);
    visit(ControlField::chams_tint, options.tint);
    visit(ControlField::chams_hide_excluded, options.hide_excluded);
    visit(ControlField::chams_highlight_associated, options.highlight_associated);
    visit(ControlField::chams_visible_red, options.visible_red);
    visit(ControlField::chams_visible_green, options.visible_green);
    visit(ControlField::chams_visible_blue, options.visible_blue);
    visit(ControlField::chams_occluded_red, options.occluded_red);
    visit(ControlField::chams_occluded_green, options.occluded_green);
    visit(ControlField::chams_occluded_blue, options.occluded_blue);
}

template<typename Visitor>
void visit_block_esp_fields(BlockHighlightOptions& options, Visitor visit) {
    visit(ControlField::block_esp_scan_mode, options.palette.mode);
    visit(ControlField::block_esp_box_mode, options.box_mode);
    visit(ControlField::block_esp_chunk_span, options.palette.span);
    visit(ControlField::block_esp_outline_width, options.palette.outline_width);
    visit(ControlField::block_esp_validate, options.palette.validation);
    visit(ControlField::block_esp_effect_mode, options.effect_mode);
    visit(ControlField::block_esp_effect_strength, options.effect_strength);
    for (size_t i = 0; i < block_esp_category_fields.size(); ++i) {
        const auto& fields = block_esp_category_fields[i];
        auto& color = options.palette.colors[i];
        visit(fields[0], color.enabled);
        for (size_t channel = 0; channel < color.rgb.size(); ++channel) {
            visit(fields[channel + 1], color.rgb[channel]);
        }
    }
}

template<typename Visitor>
void visit_player_boxes_fields(OpenDripJvmPlayerBoxesV1& options, Visitor visit) {
    visit(ControlField::player_esp_world_boxes, options.enabled);
    visit(ControlField::player_esp_world_box_mode, options.mode);
    visit(ControlField::player_esp_world_box_effect, options.effect_mode);
    visit(ControlField::player_esp_world_box_range, options.distance_limit);
    visit(ControlField::player_esp_world_box_invisible, options.show_invisible);
    visit(ControlField::player_esp_world_box_excluded, options.hide_excluded);
    visit(ControlField::player_esp_world_box_fixed_rgb, options.fixed_gpu_rgb);
    visit(ControlField::player_esp_world_box_red, options.red);
    visit(ControlField::player_esp_world_box_green, options.green);
    visit(ControlField::player_esp_world_box_blue, options.blue);
    visit(ControlField::player_esp_world_box_width, options.outline_width);
    visit(ControlField::player_esp_world_box_strength, options.effect_strength);
}

template<typename Visitor>
void visit_player_skeleton_fields(OpenDripJvmPlayerSkeletonV1& options, Visitor visit) {
    visit(ControlField::player_esp_skeleton, options.enabled);
    visit(ControlField::player_esp_skeleton_effect, options.effect_mode);
    visit(ControlField::player_esp_skeleton_range, options.distance_limit);
    visit(ControlField::player_esp_skeleton_invisible, options.show_invisible);
    visit(ControlField::player_esp_skeleton_excluded, options.hide_excluded);
    visit(ControlField::player_esp_skeleton_red, options.red);
    visit(ControlField::player_esp_skeleton_green, options.green);
    visit(ControlField::player_esp_skeleton_blue, options.blue);
    visit(ControlField::player_esp_skeleton_cpu_red, options.cpu_red);
    visit(ControlField::player_esp_skeleton_cpu_green, options.cpu_green);
    visit(ControlField::player_esp_skeleton_cpu_blue, options.cpu_blue);
}

template<typename Visitor>
void visit_player_screen_fields(OpenDripJvmPlayerScreenOverlayV2& options, Visitor visit) {
    visit(ControlField::player_esp_screen_box, options.show_box);
    visit(ControlField::player_esp_screen_armor, options.show_armor);
    visit(ControlField::player_esp_screen_held, options.show_held);
    visit(ControlField::player_esp_screen_annotations, options.show_annotations);
    visit(ControlField::player_esp_screen_health, options.show_health_bar);
    visit(ControlField::player_esp_screen_range, options.distance_limit);
    visit(ControlField::player_esp_screen_invisible, options.show_invisible);
    visit(ControlField::player_esp_screen_excluded, options.hide_excluded);
    visit(ControlField::player_esp_screen_box_mode, options.box_mode);
    visit(ControlField::player_esp_screen_rounding, options.rounding);
    visit(ControlField::player_esp_screen_box_width, options.outline_width);
    visit(ControlField::player_esp_screen_box_fixed_rgb, options.fixed_box_rgb);
    visit(ControlField::player_esp_screen_box_red, options.red);
    visit(ControlField::player_esp_screen_box_green, options.green);
    visit(ControlField::player_esp_screen_box_blue, options.blue);
}

bool player_screen_component(ControlField field) {
    using F = ControlField;
    return field == F::player_esp_screen_box || field == F::player_esp_screen_armor ||
           field == F::player_esp_screen_held || field == F::player_esp_screen_health;
}

ControlValues control_values_locked() {
    auto values = runtime.control_drafts;
    const auto put = [&](ControlField field, double value) {
        values[opendrip::control::index(field)] = std::isfinite(value) ? std::optional(value) : std::nullopt;
    };
    const auto& h = runtime.hud_settings;
    put(ControlField::fps, h.show_fps != 0);
    put(ControlField::hud_enabled, runtime.hud_enabled);
    put(ControlField::notices, h.show_notices != 0);
    put(ControlField::rounded, h.rounded != 0);
    put(ControlField::hud_drop_shadow, runtime.hud_drop_shadow.value_or(h.rounded == 0));
    put(ControlField::effects, h.effects != 0);
    put(ControlField::lowercase, h.lowercase_notices != 0);
    put(ControlField::scale, h.scale);
    put(ControlField::red, h.accent_red);
    put(ControlField::green, h.accent_green);
    put(ControlField::blue, h.accent_blue);
    put(ControlField::hud_mode, h.mode);
    for (const auto& [field, member] : hud_header_fields) {
        put(field, runtime.hud_header_options.*member != 0);
    }
    const auto& list = runtime.module_list_appearance();
    put(ControlField::hud_module_list, runtime.module_list_visible);
    put(ControlField::hud_module_details, list.show_suffix);
    put(ControlField::hud_module_keys, list.show_keys);
    put(ControlField::hud_module_lowercase, list.alternate);
    put(ControlField::hud_module_hidden_categories, list.hidden_categories & opendrip::hud_module_category_mask);
    put(ControlField::hud_module_scale, runtime.module_scale);
    for (const auto& field : opendrip::control::definitions) {
        if (opendrip::control::hud_display_key(field.field)) {
            put(field.field, runtime.hud_module_inputs.virtual_keys[field.ordinal - 1]);
        }
    }
    const auto& panel = runtime.hud_panel;
    put(ControlField::chat_enabled, panel.enabled(runtime.hud_enabled));
    put(ControlField::chat_unread, panel.show_unread);
    put(ControlField::chat_hotkey, runtime.panel_hotkey);
    put(ControlField::chat_anchor, panel.status.anchor);
    put(ControlField::chat_panel_scale, panel.unread.panel_scale);
    put(ControlField::chat_text_scale, panel.text_scale);
    put(ControlField::chat_red, panel.unread.icon_red);
    put(ControlField::chat_green, panel.unread.icon_green);
    put(ControlField::chat_blue, panel.unread.icon_blue);
    put(ControlField::chat_local_messages, panel.local_messages);
    const auto& friends = runtime.hud_radar_roster.settings;
    for (const auto& [field, member] : friends_flags) put(field, friends.*member != 0);
    for (const auto& [field, member] : friends_channels) put(field, friends.*member);
    for (const auto& [field, member] : anti_bot_flags) put(field, runtime.player_exclusion_settings.*member != 0);
    for (const auto& [field, member] : team_flags) put(field, runtime.hud_radar_policy.*member != 0);
    for (const auto& [field, member] : team_channels) put(field, runtime.hud_radar_policy.*member);
    auto item_esp = runtime.dropped_items.value_or(default_item_esp);
    auto name_tags = runtime.player_tags.value_or(default_name_tags);
    auto equipment = runtime.player_tag_equipment;
    const auto snapshot = [&](ControlField field, auto value, bool live) {
        const auto index = opendrip::control::index(field);
        if (live || !values[index]) {
            const auto& definition = opendrip::control::definitions[index];
            put(field, definition.type == opendrip::control::FieldType::boolean
                ? static_cast<double>(value != 0) : static_cast<double>(value));
        }
    };
    put(ControlField::item_esp_enabled, runtime.dropped_items.has_value());
    snapshot(ControlField::item_esp_show_count, runtime.item_esp_show_count, runtime.dropped_items.has_value());
    visit_item_esp_fields(item_esp, [&](ControlField field, auto value) {
        snapshot(field, value, runtime.dropped_items.has_value());
    });
    put(ControlField::name_tags_enabled, runtime.player_tags.has_value());
    visit_name_tags_fields(name_tags, equipment, [&](ControlField field, auto value) {
        const bool live = field >= ControlField::name_tags_armor
            ? equipment.size == sizeof(equipment) : runtime.player_tags.has_value();
        snapshot(field, value, live);
    });
    auto tracers = runtime.module3.value_or(default_tracers);
    put(ControlField::tracers_enabled, runtime.module3.has_value());
    visit_tracers_fields(tracers, [&](ControlField field, auto value) {
        snapshot(field, value, runtime.module3.has_value());
    });
    const bool outlines_enabled = runtime.player_model.enabled != 0;
    auto outlines = outlines_enabled ? runtime.player_model : default_outlines;
    put(ControlField::outlines_enabled, outlines_enabled);
    visit_outlines_fields(outlines, [&](ControlField field, auto value) {
        snapshot(field, value, outlines_enabled);
    });
    auto chams = runtime.module14_settings.value_or(default_chams);
    put(ControlField::chams_enabled, runtime.module14_enabled);
    visit_chams_fields(chams, [&](ControlField field, auto value) {
        snapshot(field, value, runtime.module14_settings.has_value());
    });
    put(ControlField::target_indicator_enabled, runtime.associated_marker.has_value());
    snapshot(ControlField::target_indicator_mode, runtime.associated_marker && runtime.associated_marker->mode == 1 ? 1 : 0,
             runtime.associated_marker.has_value());
    snapshot(ControlField::target_indicator_override, runtime.associated_marker_override, runtime.associated_marker.has_value());
    snapshot(ControlField::target_indicator_red, runtime.associated_marker_rgb[0], runtime.associated_marker.has_value());
    snapshot(ControlField::target_indicator_green, runtime.associated_marker_rgb[1], runtime.associated_marker.has_value());
    snapshot(ControlField::target_indicator_blue, runtime.associated_marker_rgb[2], runtime.associated_marker.has_value());
    auto blocks = runtime.block_highlights.value_or(default_block_esp);
    put(ControlField::block_esp_enabled, runtime.block_highlights.has_value());
    visit_block_esp_fields(blocks, [&](ControlField field, auto value) {
        snapshot(field, value, runtime.block_highlights.has_value());
    });
    const auto inputs = runtime.module28_options.value_or(opendrip::Module28Options{});
    put(ControlField::options_inputs_enabled, runtime.module28_options.has_value());
    for (const auto& [field, member] : options_input_fields) {
        snapshot(field, inputs.*member, runtime.module28_options.has_value());
    }
    using F = ControlField;
    const auto* soup = runtime.mushroom_stew ? &*runtime.mushroom_stew : nullptr;
    put(F::auto_soup_enabled, soup != nullptr);
    snapshot(F::auto_soup_mode, soup ? soup->options.mode : 0, soup != nullptr);
    snapshot(F::auto_soup_virtual_key, soup ? soup->options.virtual_key : 0, soup != nullptr);
    snapshot(F::auto_soup_health_threshold, soup ? soup->options.health_threshold : 10, soup != nullptr);
    snapshot(F::auto_soup_delay_ticks, soup ? soup->options.delay_ticks : 0, soup != nullptr);
    snapshot(F::auto_soup_drop_bowl, soup && soup->options.drop_bowl, soup != nullptr);
    snapshot(F::auto_soup_include_axe, soup && soup->include_axe, soup != nullptr);
    if (runtime.version == GameVersion::modern) {
        const auto* totem = runtime.offhand_totem ? &*runtime.offhand_totem : nullptr;
        put(F::auto_totem_enabled, totem != nullptr);
        snapshot(F::auto_totem_health_threshold, totem ? totem->health_threshold : 10, totem != nullptr);
        snapshot(F::auto_totem_delay_ms, totem ? totem->delay_ms : 100, totem != nullptr);
        snapshot(F::auto_totem_restore_offhand, !totem || totem->restore, totem != nullptr);
    }
    const auto* chest = runtime.module15_transfer_settings ? &*runtime.module15_transfer_settings : nullptr;
    put(F::chest_stealer_enabled, chest != nullptr);
    snapshot(F::chest_stealer_speed, chest ? chest->options.speed : 5, chest != nullptr);
    snapshot(F::chest_stealer_block_limit, chest ? chest->options.plan.group11_limit : 64, chest != nullptr);
    snapshot(F::chest_stealer_other_limit, chest ? chest->options.plan.other_group_limit : 16, chest != nullptr);
    snapshot(F::chest_stealer_shift_click, chest && chest->options.shift_click, chest != nullptr);
    snapshot(F::chest_stealer_title_filter, !chest || chest->options.title_filter, chest != nullptr);
    snapshot(F::chest_stealer_allow_axe, chest && chest->allow_axe, chest != nullptr);
    const auto* refill = runtime.module33_refill_settings ? &*runtime.module33_refill_settings : nullptr;
    put(F::refill_enabled, refill != nullptr);
    snapshot(F::refill_trigger_key, refill ? refill->options.trigger_key : 0, refill != nullptr);
    snapshot(F::refill_item_mode, refill ? refill->options.item_mode : 1, refill != nullptr);
    snapshot(F::refill_speed, refill ? refill->options.speed : 5, refill != nullptr);
    snapshot(F::refill_shift_click, refill && refill->options.shift_click, refill != nullptr);
    snapshot(F::refill_merge_stacks, refill && refill->options.merge_stacks, refill != nullptr);
    snapshot(F::refill_automatic, refill && refill->options.automatic, refill != nullptr);
    snapshot(F::refill_allow_axe, refill && refill->allow_axe, refill != nullptr);
    snapshot(F::refill_warning, runtime.refill_warning, refill != nullptr);
    const auto* sprint_reset = runtime.module1_options ? &*runtime.module1_options : nullptr;
    put(F::sprint_reset_enabled, sprint_reset != nullptr);
    snapshot(F::sprint_reset_mode, sprint_reset ? sprint_reset->mode : 0, sprint_reset != nullptr);
    snapshot(F::sprint_reset_delay_millis, sprint_reset ? sprint_reset->delay_millis : 0, sprint_reset != nullptr);
    snapshot(F::sprint_reset_duration_millis, sprint_reset ? sprint_reset->duration_millis : 55, sprint_reset != nullptr);
    snapshot(F::sprint_reset_require_held_weapon, sprint_reset ? sprint_reset->require_held_weapon : true, sprint_reset != nullptr);
    const auto* auto_clicker = runtime.module7_settings ? &*runtime.module7_settings : nullptr;
    put(F::auto_clicker_enabled, auto_clicker != nullptr);
    snapshot(F::auto_clicker_mode, auto_clicker ? auto_clicker->mode : 1, auto_clicker != nullptr);
    snapshot(F::auto_clicker_right_mode, auto_clicker ? auto_clicker->right_mode : 0, auto_clicker != nullptr);
    snapshot(F::auto_clicker_left_rate, auto_clicker ? auto_clicker->left_rate : 10.0f, auto_clicker != nullptr);
    snapshot(F::auto_clicker_right_rate, auto_clicker ? auto_clicker->right_rate : 8.0f, auto_clicker != nullptr);
    snapshot(F::auto_clicker_short_release, auto_clicker ? auto_clicker->short_release : 0, auto_clicker != nullptr);
    snapshot(F::auto_clicker_weapon_only, auto_clicker ? auto_clicker->weapon_only : 1, auto_clicker != nullptr);
    snapshot(F::auto_clicker_allow_axe, auto_clicker ? auto_clicker->allow_axe : 0, auto_clicker != nullptr);
    snapshot(F::auto_clicker_hold_to_mine, auto_clicker ? auto_clicker->hold_to_mine : 1, auto_clicker != nullptr);
    snapshot(F::auto_clicker_shift_container_click, auto_clicker ? auto_clicker->shift_container_click : 0, auto_clicker != nullptr);
    snapshot(F::auto_clicker_fast_container_click, auto_clicker ? auto_clicker->fast_container_click : 0, auto_clicker != nullptr);
    snapshot(F::auto_clicker_wait_for_fall, auto_clicker ? auto_clicker->wait_for_fall : 0, auto_clicker != nullptr);
    snapshot(F::auto_clicker_require_right_down, auto_clicker ? auto_clicker->require_right_down : 1, auto_clicker != nullptr);
    const auto* right_clicker = runtime.module34_options ? &*runtime.module34_options : nullptr;
    put(F::right_clicker_enabled, right_clicker != nullptr);
    snapshot(F::right_clicker_rate, right_clicker ? right_clicker->rate : 8.0f, right_clicker != nullptr);
    snapshot(F::right_clicker_startup_delay_ms, right_clicker ? right_clicker->startup_delay_ms : 30, right_clicker != nullptr);
    snapshot(F::right_clicker_blocks_only, right_clicker ? right_clicker->blocks_only : true, right_clicker != nullptr);
    snapshot(F::right_clicker_wool_only, right_clicker ? right_clicker->wool_only : false, right_clicker != nullptr);
    snapshot(F::right_clicker_throwables_only, right_clicker ? right_clicker->throwables_only : false, right_clicker != nullptr);
    snapshot(F::right_clicker_shift_inventory, right_clicker ? right_clicker->shift_inventory : false, right_clicker != nullptr);
    snapshot(F::right_clicker_pause_while_left, right_clicker ? right_clicker->pause_while_left : true, right_clicker != nullptr);
    const auto* strafe = runtime.module36_options ? &*runtime.module36_options : nullptr;
    put(F::strafe_enabled, strafe != nullptr);
    snapshot(F::strafe_range, strafe ? strafe->range : 3.0f, strafe != nullptr);
    snapshot(F::strafe_interval_ticks, strafe ? strafe->interval_ticks : 3, strafe != nullptr);
    snapshot(F::strafe_activation_key, strafe ? strafe->activation_key : 0, strafe != nullptr);
    snapshot(F::strafe_require_held_weapon, strafe ? strafe->require_held_weapon : true, strafe != nullptr);
    snapshot(F::strafe_require_attack, strafe ? strafe->require_attack : true, strafe != nullptr);
    snapshot(F::strafe_require_recent_hit, strafe ? strafe->require_recent_hit : true, strafe != nullptr);
    snapshot(F::strafe_exclude_listed, strafe ? strafe->exclude_listed : true, strafe != nullptr);
    snapshot(F::strafe_exclude_teammates, strafe ? strafe->exclude_teammates : true, strafe != nullptr);
    snapshot(F::strafe_exclude_classified_players, strafe ? strafe->exclude_classified_players : false, strafe != nullptr);
    const auto* macros = runtime.module26_settings ? &runtime.module26_settings->options : nullptr;
    put(F::macros_enabled, macros != nullptr);
    for (size_t key = 0; key < macro_key_fields.size(); ++key) {
        snapshot(macro_key_fields[key], macros ? macros->action_keys[key] : 0, macros != nullptr);
    }
    snapshot(F::macros_repeat_delay_ms, macros ? macros->repeat_delay : 150, macros != nullptr);
    snapshot(F::macros_health_threshold, macros ? macros->health_threshold : 12, macros != nullptr);
    put(F::misplace_enabled, runtime.misplace_enabled);
    snapshot(F::misplace_minimum, runtime.misplace_enabled ? runtime.hud_module_inputs.misplace_range.minimum : 3.0f,
             runtime.misplace_enabled);
    snapshot(F::misplace_maximum, runtime.misplace_enabled ? runtime.hud_module_inputs.misplace_range.maximum : 3.0f,
             runtime.misplace_enabled);
    snapshot(F::misplace_disadvantage_mode, runtime.misplace_disadvantage_mode, runtime.misplace_enabled);
    const auto& velocity = runtime.module38_options;
    const auto velocity_values = velocity.value_or(opendrip::Module38Options{});
    put(F::velocity_enabled, velocity.has_value());
    snapshot(F::velocity_mode, velocity_values.mode, velocity.has_value());
    snapshot(F::velocity_chance, velocity_values.chance, velocity.has_value());
    snapshot(F::velocity_horizontal_min, velocity_values.horizontal_min, velocity.has_value());
    snapshot(F::velocity_horizontal_max, velocity_values.horizontal_max, velocity.has_value());
    snapshot(F::velocity_away_min, velocity_values.away_min, velocity.has_value());
    snapshot(F::velocity_away_max, velocity_values.away_max, velocity.has_value());
    snapshot(F::velocity_hurt_offset, velocity_values.hurt_offset, velocity.has_value());
    snapshot(F::velocity_require_nearby, velocity_values.require_nearby, velocity.has_value());
    snapshot(F::velocity_require_attack, velocity_values.require_attack, velocity.has_value());
    snapshot(F::velocity_require_sprinting, velocity_values.require_sprinting, velocity.has_value());
    snapshot(F::velocity_check_target_hurt, velocity_values.check_target_hurt, velocity.has_value());
    const auto& block_in = runtime.module39.options();
    const auto block_in_values = block_in.value_or(opendrip::Module39Options{0, true, true, true, 5.0f, 0, 0});
    put(F::block_in_enabled, block_in.has_value());
    snapshot(F::block_in_virtual_key, block_in_values.activation_key, block_in.has_value());
    snapshot(F::block_in_orient_to_bed, block_in_values.orient_to_bed, block_in.has_value());
    snapshot(F::block_in_restore_view, block_in_values.restore_view, block_in.has_value());
    snapshot(F::block_in_suppress_movement, block_in_values.suppress_movement, block_in.has_value());
    snapshot(F::block_in_speed, block_in_values.speed, block_in.has_value());
    snapshot(F::block_in_aim_delay, block_in_values.aim_delay, block_in.has_value());
    snapshot(F::block_in_post_use_delay, block_in_values.post_use_delay, block_in.has_value());
    const auto& trigger = runtime.secondary_policy;
    put(F::triggerbot_enabled, trigger.has_value());
    snapshot(F::triggerbot_minimum_cooldown_percent, trigger ? trigger->minimum_cooldown_percent : 90, trigger.has_value());
    snapshot(F::triggerbot_reach, trigger && std::isfinite(trigger->selection.reach) ? trigger->selection.reach : 3.0f, trigger.has_value());
    snapshot(F::triggerbot_bounds_margin, trigger && std::isfinite(trigger->selection.bounds_margin) ? trigger->selection.bounds_margin : 0, trigger.has_value());
    snapshot(F::triggerbot_range_extension_percent, trigger ? trigger->selection.range_extension : 0, trigger.has_value());
    const int trigger_target_mode = !trigger ? 0
        : !trigger->selection.living_entities ? 0 : trigger->selection.entities_only ? 1 : 2;
    snapshot(F::triggerbot_living_entities, trigger_target_mode, trigger.has_value());
    snapshot(F::triggerbot_use_reach, trigger ? trigger->selection.use_reach : 0, trigger.has_value());
    snapshot(F::triggerbot_expand_bounds, trigger ? trigger->selection.expand_bounds : 0, trigger.has_value());
    snapshot(F::triggerbot_exclude_listed, trigger ? trigger->selection.exclude_listed : true, trigger.has_value());
    snapshot(F::triggerbot_exclude_teammates, trigger ? trigger->selection.exclude_teammates : true, trigger.has_value());
    snapshot(F::triggerbot_exclude_classified_players, trigger ? trigger->selection.exclude_classified_players : true, trigger.has_value());
    snapshot(F::triggerbot_use_fixed_legacy_cooldown, trigger ? trigger->use_fixed_legacy_cooldown : 0, trigger.has_value());
    snapshot(F::triggerbot_require_held_weapon, trigger ? trigger->require_held_weapon : true, trigger.has_value());
    snapshot(F::triggerbot_allow_axe, trigger ? trigger->allow_axe : 0, trigger.has_value());
    snapshot(F::triggerbot_require_manual_attack_idle, trigger ? trigger->require_manual_attack_idle : true, trigger.has_value());
    snapshot(F::triggerbot_require_falling, trigger ? trigger->require_falling : 0, trigger.has_value());
    snapshot(F::triggerbot_wait_for_descent, trigger ? trigger->wait_for_descent : 0, trigger.has_value());
    const bool window_actions_known = runtime.secondary_window_actions_configured || trigger.has_value();
    snapshot(F::triggerbot_window_actions, !window_actions_known || runtime.secondary_window_actions, trigger.has_value());
    const auto& aim = runtime.tracked_association_options;
    put(F::aim_assist_enabled, aim.has_value());
    snapshot(F::aim_assist_target_mode, aim ? aim->target_mode : 0, aim.has_value());
    snapshot(F::aim_assist_range, aim ? aim->range : 4, aim.has_value());
    snapshot(F::aim_assist_angular_limit, aim ? aim->angular_limit : 45, aim.has_value());
    snapshot(F::aim_assist_retention_millis, aim ? aim->retention_millis : 200, aim.has_value());
    snapshot(F::aim_assist_reach, aim && std::isfinite(aim->reach) ? aim->reach : 3, aim.has_value());
    snapshot(F::aim_assist_require_attack, aim ? aim->require_attack : true, aim.has_value());
    snapshot(F::aim_assist_require_held_item, aim ? aim->require_held_item : true, aim.has_value());
    snapshot(F::aim_assist_allow_axe, aim ? aim->allow_axe : 0, aim.has_value());
    snapshot(F::aim_assist_pause_on_block_hit, aim ? aim->pause_on_block_hit : true, aim.has_value());
    snapshot(F::aim_assist_retain_until_attack_release, aim ? aim->retain_until_attack_release : 0, aim.has_value());
    snapshot(F::aim_assist_allow_invisible, aim ? aim->allow_invisible : 0, aim.has_value());
    snapshot(F::aim_assist_minimum_range, aim ? aim->minimum_range : 0, aim.has_value());
    snapshot(F::aim_assist_extended_reach, aim ? aim->extended_reach : 0, aim.has_value());
    snapshot(F::aim_assist_require_line_of_sight, aim ? aim->require_line_of_sight : true, aim.has_value());
    snapshot(F::aim_assist_exclude_teammates, aim ? aim->exclude_teammates : true, aim.has_value());
    snapshot(F::aim_assist_exclude_listed, aim ? aim->exclude_listed : true, aim.has_value());
    snapshot(F::aim_assist_exclude_classified_players, aim ? aim->exclude_classified_players : true, aim.has_value());
    const auto& turn = runtime.tracked_association_turn;
    snapshot(F::aim_assist_turn, turn.has_value() || (!aim && !runtime.tracked_association_turn_configured),
             aim.has_value());
    const bool turn_live = aim.has_value() && turn.has_value();
    snapshot(F::aim_assist_point_mode, turn ? turn->point_mode : 0, turn_live);
    snapshot(F::aim_assist_horizontal_speed, turn ? turn->horizontal_speed : 15.0f, turn_live);
    snapshot(F::aim_assist_vertical_speed, turn ? turn->vertical_speed : 10.0f, turn_live);
    snapshot(F::aim_assist_deadzone_degrees, turn ? turn->deadzone_degrees : 0.5f, turn_live);
    snapshot(F::aim_assist_adjust_pitch, turn ? turn->adjust_pitch : true, turn_live);
    const auto& backtrack = runtime.backtrack;
    put(F::backtrack_enabled, backtrack.has_value());
    snapshot(F::backtrack_hold_millis, backtrack ? backtrack->policy.hold_millis : 100, backtrack.has_value());
    snapshot(F::backtrack_minimum_distance, backtrack ? backtrack->policy.minimum_distance : 2, backtrack.has_value());
    snapshot(F::backtrack_maximum_distance, backtrack ? backtrack->policy.maximum_distance : 6, backtrack.has_value());
    snapshot(F::backtrack_require_weapon, backtrack ? backtrack->policy.require_weapon : true, backtrack.has_value());
    snapshot(F::backtrack_allow_axe, backtrack ? backtrack->allow_axe : 0, backtrack.has_value());
    snapshot(F::backtrack_require_recent_attack, backtrack ? backtrack->policy.require_recent_attack : true, backtrack.has_value());
    snapshot(F::backtrack_exclude_listed, backtrack ? backtrack->policy.exclude_listed : true, backtrack.has_value());
    snapshot(F::backtrack_exclude_teammates, backtrack ? backtrack->policy.exclude_teammates : true, backtrack.has_value());
    snapshot(F::backtrack_exclude_classified_players, backtrack ? backtrack->policy.exclude_classified_players : true, backtrack.has_value());
    const auto& trail = runtime.position_trail;
    put(F::fake_lag_enabled, trail.has_value());
    snapshot(F::fake_lag_virtual_key, trail ? trail->capture.activation_key : 0, trail.has_value());
    snapshot(F::fake_lag_mode, trail ? trail->capture.mode : 1, trail.has_value());
    snapshot(F::fake_lag_event_limit, trail ? trail->capture.event_limit : 20, trail.has_value());
    snapshot(F::fake_lag_effect_mode, trail ? trail->effect_mode : 1, trail.has_value());
    snapshot(F::fake_lag_show_trail, trail ? trail->capture.show_trail : true, trail.has_value());
    snapshot(F::fake_lag_exclude_listed, trail ? trail->exclude_listed : true, trail.has_value());
    snapshot(F::fake_lag_exclude_classified_players, trail ? trail->exclude_classified_players : true, trail.has_value());
    snapshot(F::fake_lag_red, trail ? trail->rgb[0] : 0.25f, trail.has_value());
    snapshot(F::fake_lag_green, trail ? trail->rgb[1] : 0.75f, trail.has_value());
    snapshot(F::fake_lag_blue, trail ? trail->rgb[2] : 1.0f, trail.has_value());
    const auto& trail_policy = runtime.position_trail_policy;
    const bool trail_policy_known = trail.has_value() || trail_policy.size != 0;
    snapshot(F::fake_lag_delay_millis, trail_policy_known ? trail_policy.delay_millis : 50, trail.has_value());
    snapshot(F::fake_lag_require_weapon, trail_policy_known ? trail_policy.require_weapon : 0, trail.has_value());
    snapshot(F::fake_lag_alternate, trail_policy_known ? trail_policy.alternate : 0, trail.has_value());
    snapshot(F::fake_lag_cancel_on_recent_attack, trail_policy_known ? trail_policy.cancel_on_recent_attack : 1, trail.has_value());
    snapshot(F::fake_lag_cancel_on_hurt, trail_policy_known ? trail_policy.cancel_on_hurt : 1, trail.has_value());
    snapshot(F::fake_lag_allow_axe, trail_policy_known ? trail_policy.allow_axe : 0, trail.has_value());
    snapshot(F::fake_lag_bidirectional, runtime.fake_lag_bidirectional, trail.has_value());
    const bool auto_item = runtime.blocking_axe_enabled();
    put(F::auto_item_enabled, auto_item);
    const auto& blocking_axe = runtime.blocking_axe;
    snapshot(F::auto_item_axe_switch, blocking_axe.has_value() || !auto_item, auto_item);
    snapshot(F::auto_item_exclude_listed, blocking_axe ? blocking_axe->exclude_listed : 1, blocking_axe.has_value());
    snapshot(F::auto_item_exclude_teammates, blocking_axe ? blocking_axe->exclude_teammates : 1, blocking_axe.has_value());
    snapshot(F::auto_item_exclude_classified_players, blocking_axe ? blocking_axe->exclude_classified : 1, blocking_axe.has_value());
    const auto& blocking_axe_hold_duration_ms = runtime.blocking_axe_hold_duration_ms;
    snapshot(F::auto_item_axe_hold, blocking_axe_hold_duration_ms.has_value(), auto_item);
    snapshot(F::auto_item_axe_hold_ms, blocking_axe_hold_duration_ms ? *blocking_axe_hold_duration_ms : 150, blocking_axe_hold_duration_ms.has_value());
    const auto& blocking_axe_buckets = runtime.blocking_axe_buckets;
    snapshot(F::auto_item_water, blocking_axe_buckets ? blocking_axe_buckets->water : false, auto_item);
    snapshot(F::auto_item_lava, blocking_axe_buckets ? blocking_axe_buckets->lava : 0, auto_item);
    snapshot(F::auto_item_water_setting, blocking_axe_buckets ? blocking_axe_buckets->water_setting : 8, blocking_axe_buckets.has_value());
    const auto& blocking_axe_selection = runtime.blocking_axe_selection;
    snapshot(F::auto_item_weapon, blocking_axe_selection ? blocking_axe_selection->weapons : false, auto_item);
    snapshot(F::auto_item_tool, blocking_axe_selection ? blocking_axe_selection->tools : 0, auto_item);
    snapshot(F::auto_item_require_sneak, blocking_axe_selection ? blocking_axe_selection->require_crouch : 0, blocking_axe_selection.has_value());
    snapshot(F::auto_item_mining_ticks, blocking_axe_selection ? blocking_axe_selection->mining_delay : 2, blocking_axe_selection.has_value());
    const bool world_boxes = runtime.player_boxes.enabled != 0;
    const bool skeleton = runtime.player_skeleton.enabled != 0;
    const bool screen = runtime.player_screen_overlay.has_value();
    const bool player_esp = world_boxes || skeleton || screen;
    put(ControlField::player_esp_enabled, player_esp);
    auto box_values = world_boxes ? runtime.player_boxes : default_player_boxes;
    auto skeleton_values = skeleton ? runtime.player_skeleton : default_player_skeleton;
    auto screen_values = runtime.player_screen_overlay.value_or(default_player_screen);
    // Seed the shared color only where there is no live value or saved CPU channel.
    // The picker updates both keys. Replaying a preset must keep each explicit value.
    if (!skeleton) {
        const bool screen_box = !world_boxes && screen && screen_values.show_box;
        skeleton_values.cpu_red = screen_box ? screen_values.red : box_values.red;
        skeleton_values.cpu_green = screen_box ? screen_values.green : box_values.green;
        skeleton_values.cpu_blue = screen_box ? screen_values.blue : box_values.blue;
    }
    box_values.enabled = world_boxes || !player_esp;
    visit_player_boxes_fields(box_values, [&](ControlField field, auto value) {
        snapshot(field, value, field == ControlField::player_esp_world_boxes ? player_esp : world_boxes);
    });
    visit_player_skeleton_fields(skeleton_values, [&](ControlField field, auto value) {
        snapshot(field, value, field == ControlField::player_esp_skeleton ? player_esp : skeleton);
    });
    auto screen_defaults = default_player_screen;
    visit_player_screen_fields(screen_defaults, [&](ControlField field, auto value) {
        snapshot(field, value, player_screen_component(field) && player_esp);
    });
    if (screen) {
        visit_player_screen_fields(screen_values, [&](ControlField field, auto value) {
            if (std::isfinite(static_cast<double>(value))) snapshot(field, value, true);
        });
    }
    snapshot(ControlField::player_esp_skeleton_gpu_color,
             skeleton ? static_cast<int32_t>(runtime.player_skeleton_gpu_color) : 0, skeleton);
    put(ControlField::bed_labels_enabled, runtime.bed_labels && runtime.bed_labels->enabled);
    put(ControlField::bed_labels_distance, runtime.bed_labels && runtime.bed_labels->show_distance);
    const auto* warning = runtime.active_fireball_warning();
    const bool fireball_live = warning != nullptr;
    put(ControlField::fireball_enabled, fireball_live);
    {
        const auto& s = warning ? warning->settings : default_fireball_warning;
        snapshot(ControlField::fireball_mode, s.mode, fireball_live);
        snapshot(ControlField::fireball_text, s.show_text != 0, fireball_live);
        snapshot(ControlField::fireball_red, s.red, fireball_live);
        snapshot(ControlField::fireball_green, s.green, fireball_live);
        snapshot(ControlField::fireball_blue, s.blue, fireball_live);
        snapshot(ControlField::fireball_scale, s.scale_adjustment, fireball_live);
        snapshot(ControlField::fireball_distance, s.distance_adjustment, fireball_live);
    }
    put(ControlField::radar_enabled, active_radar() != nullptr);
    put(ControlField::radar_fixed_player_color, runtime.hud_radar_policy.use_player_name_color == 0);
    const bool radar_live = runtime.hud_radar.has_value();
    const auto radar = runtime.hud_radar ? runtime.hud_radar->settings : default_radar;
    snapshot(ControlField::radar_mode, radar.entity_mode, radar_live);
    snapshot(ControlField::radar_radius, radar.radius, radar_live);
    snapshot(ControlField::radar_scale, radar.scale, radar_live);
    snapshot(ControlField::radar_fireballs, radar.show_fireballs != 0, radar_live);
    snapshot(ControlField::radar_player_red, radar.player_red, radar_live);
    snapshot(ControlField::radar_player_green, radar.player_green, radar_live);
    snapshot(ControlField::radar_player_blue, radar.player_blue, radar_live);
    snapshot(ControlField::radar_other_red, radar.other_red, radar_live);
    snapshot(ControlField::radar_other_green, radar.other_green, radar_live);
    snapshot(ControlField::radar_other_blue, radar.other_blue, radar_live);
    snapshot(ControlField::radar_fireball_red, radar.fireball_red, radar_live);
    snapshot(ControlField::radar_fireball_green, radar.fireball_green, radar_live);
    snapshot(ControlField::radar_fireball_blue, radar.fireball_blue, radar_live);
    put(ControlField::trajectory_enabled, runtime.active_trajectory() != nullptr);
    const bool trajectory_live = runtime.trajectory.has_value();
    const auto trajectory = runtime.trajectory ? *runtime.trajectory : default_trajectory;
    snapshot(ControlField::trajectory_preview, trajectory.preview_bow != 0, trajectory_live);
    snapshot(ControlField::trajectory_line, trajectory.show_line != 0, trajectory_live);
    snapshot(ControlField::trajectory_block, trajectory.show_block_hit != 0, trajectory_live);
    snapshot(ControlField::trajectory_entity, trajectory.show_entity_hit != 0, trajectory_live);
    snapshot(ControlField::trajectory_solid, trajectory.solid_marker != 0, trajectory_live);
    snapshot(ControlField::trajectory_gl_line, trajectory.use_gl_line != 0, trajectory_live);
    snapshot(ControlField::trajectory_radar, trajectory.associate_radar != 0, trajectory_live);
    snapshot(ControlField::trajectory_arrows, trajectory.show_arrows != 0, trajectory_live);
    snapshot(ControlField::trajectory_fireballs, trajectory.show_fireballs != 0, trajectory_live);
    snapshot(ControlField::trajectory_throwables, trajectory.show_throwables != 0, trajectory_live);
    snapshot(ControlField::trajectory_line_red, trajectory.line_red, trajectory_live);
    snapshot(ControlField::trajectory_line_green, trajectory.line_green, trajectory_live);
    snapshot(ControlField::trajectory_line_blue, trajectory.line_blue, trajectory_live);
    snapshot(ControlField::trajectory_marker_red, trajectory.marker_red, trajectory_live);
    snapshot(ControlField::trajectory_marker_green, trajectory.marker_green, trajectory_live);
    snapshot(ControlField::trajectory_marker_blue, trajectory.marker_blue, trajectory_live);
    snapshot(ControlField::trajectory_arrow_red, trajectory.arrow_rgb[0], trajectory_live);
    snapshot(ControlField::trajectory_arrow_green, trajectory.arrow_rgb[1], trajectory_live);
    snapshot(ControlField::trajectory_arrow_blue, trajectory.arrow_rgb[2], trajectory_live);
    snapshot(ControlField::trajectory_fireball_red, trajectory.fireball_rgb[0], trajectory_live);
    snapshot(ControlField::trajectory_fireball_green, trajectory.fireball_rgb[1], trajectory_live);
    snapshot(ControlField::trajectory_fireball_blue, trajectory.fireball_rgb[2], trajectory_live);
    snapshot(ControlField::trajectory_throwable_red, trajectory.throwable_rgb[0], trajectory_live);
    snapshot(ControlField::trajectory_throwable_green, trajectory.throwable_rgb[1], trajectory_live);
    snapshot(ControlField::trajectory_throwable_blue, trajectory.throwable_rgb[2], trajectory_live);
    snapshot(ControlField::trajectory_override_colors, runtime.trajectory_override_colors, trajectory_live);
    for (size_t channel = 0; channel < runtime.trajectory_palette.size(); ++channel) {
        values[opendrip::control::index(ControlField::trajectory_distant_red) + channel] =
            runtime.trajectory_palette[channel];
    }
    put(ControlField::brightness, runtime.mode == Mode::on);
    put(ControlField::sprint, runtime.module35_enabled);
    const bool reach_live = runtime.reach_range_settings.has_value();
    put(ControlField::reach_enabled, reach_live);
    {
        const auto& s = runtime.reach_range_settings ? *runtime.reach_range_settings : default_reach_range;
        snapshot(ControlField::reach_min, s.minimum, reach_live);
        snapshot(ControlField::reach_max, s.maximum, reach_live);
    }
    const auto& reach_hit = runtime.reach_hit_policy;
    snapshot(ControlField::reach_vertical_check, reach_hit ? reach_hit->exclude_eye_level : 0, reach_hit.has_value());
    snapshot(ControlField::reach_max_hits, reach_hit ? reach_hit->combo_limit : 0, reach_hit.has_value());
    snapshot(ControlField::reach_sprint_check, reach_hit ? reach_hit->sprint_only : 0, reach_hit.has_value());
    snapshot(ControlField::reach_combo_mode, reach_hit ? reach_hit->combo_only : 0, reach_hit.has_value());
    snapshot(ControlField::reach_hitbox_expand, reach_hit ? reach_hit->bounds_expansion : 0.1f, reach_hit.has_value());
    snapshot(ControlField::reach_hitboxes, reach_hit ? reach_hit->expand_bounds : 0, reach_hit.has_value());
    const auto& reach_history = runtime.reach_history_settings;
    snapshot(ControlField::reach_backtrack_ticks, reach_history ? reach_history->history_length : 0,
             reach_history.has_value());
    snapshot(ControlField::reach_show_trail, reach_history ? reach_history->show_trail : 0,
             reach_history.has_value());
    snapshot(ControlField::reach_trail_red, reach_history ? reach_history->red : 1.0f,
             reach_history.has_value());
    snapshot(ControlField::reach_trail_green, reach_history ? reach_history->green : 0.0f,
             reach_history.has_value());
    snapshot(ControlField::reach_trail_blue, reach_history ? reach_history->blue : 0.0f,
             reach_history.has_value());
    snapshot(ControlField::reach_require_chase, runtime.reach_require_chase, reach_history.has_value());
    const bool break_live = runtime.fast_break.has_value();
    put(ControlField::break_enabled, break_live);
    snapshot(ControlField::break_delay, runtime.fast_break ? runtime.fast_break->hit_delay : default_fast_break.hit_delay,
             break_live);
    snapshot(ControlField::break_multiplier,
             runtime.fast_break ? runtime.fast_break->damage_multiplier : default_fast_break.damage_multiplier, break_live);
    snapshot(ControlField::break_tool, runtime.fast_break ? runtime.fast_break->require_tool : default_fast_break.require_tool,
             break_live);
    snapshot(ControlField::break_instant, runtime.fast_break ? runtime.fast_break->instant : default_fast_break.instant,
             break_live);
    snapshot(ControlField::break_beds, runtime.fast_break ? runtime.fast_break->ignore_beds : default_fast_break.ignore_beds,
             break_live);
    const bool place_live = runtime.fast_place.has_value();
    put(ControlField::place_enabled, place_live);
    snapshot(ControlField::place_delay, runtime.fast_place ? runtime.fast_place->use_delay : default_fast_place.use_delay,
             place_live);
    const bool timer_live = runtime.module37_options.has_value();
    put(ControlField::timer_enabled, timer_live);
    snapshot(ControlField::timer_factor, runtime.module37_options ? runtime.module37_options->factor : default_timer.factor,
             timer_live);
    snapshot(ControlField::timer_interval,
             runtime.module37_options ? runtime.module37_options->interval_ticks : default_timer.interval_ticks, timer_live);
    snapshot(ControlField::timer_key,
             runtime.module37_options ? runtime.module37_options->pause_key : default_timer.pause_key, timer_live);
    snapshot(ControlField::timer_movement,
             runtime.module37_options ? runtime.module37_options->require_movement : default_timer.require_movement, timer_live);
    snapshot(ControlField::timer_falling,
             runtime.module37_options ? runtime.module37_options->require_falling : default_timer.require_falling, timer_live);
    snapshot(ControlField::timer_hurt,
             runtime.module37_options ? runtime.module37_options->require_hurt : default_timer.require_hurt, timer_live);
    snapshot(ControlField::timer_trail,
             runtime.module37_options ? runtime.module37_options->require_position_trail : default_timer.require_position_trail,
             timer_live);
    const bool lag_live = runtime.lag_range.has_value();
    put(ControlField::lag_enabled, lag_live);
    {
        const auto& s = runtime.lag_range ? *runtime.lag_range : default_lag_range;
        snapshot(ControlField::lag_delay, s.delay_millis, lag_live);
        snapshot(ControlField::lag_weapon, s.require_weapon != 0, lag_live);
        snapshot(ControlField::lag_axe, s.allow_axe != 0, lag_live);
        snapshot(ControlField::lag_listed, s.exclude_listed != 0, lag_live);
        snapshot(ControlField::lag_team, s.exclude_teammates != 0, lag_live);
        snapshot(ControlField::lag_classified, s.exclude_classified_players != 0, lag_live);
    }
    const bool bridge_live = runtime.module13_options.has_value();
    put(ControlField::bridge_enabled, bridge_live);
    snapshot(ControlField::bridge_mode,
             runtime.module13_options ? runtime.module13_options->mode : default_bridge_assist.mode, bridge_live);
    snapshot(ControlField::bridge_delay,
             runtime.module13_options ? runtime.module13_options->release_delay : default_bridge_assist.release_delay,
             bridge_live);
    snapshot(ControlField::bridge_edge,
             runtime.module13_options ? runtime.module13_options->edge_distance : default_bridge_assist.edge_distance,
             bridge_live);
    snapshot(ControlField::bridge_sneak,
             runtime.module13_options ? runtime.module13_options->require_physical_sneak
                                      : default_bridge_assist.require_physical_sneak != 0,
             bridge_live);
    snapshot(ControlField::bridge_ground,
             runtime.module13_options ? runtime.module13_options->require_on_ground
                                      : default_bridge_assist.require_on_ground != 0,
             bridge_live);
    const bool hit_live = runtime.module44_options.has_value();
    put(ControlField::hit_enabled, hit_live);
    snapshot(ControlField::hit_hurt,
             runtime.module44_options ? runtime.module44_options->hurt_threshold : default_hit_select.hurt_threshold,
             hit_live);
    snapshot(ControlField::hit_swing,
             runtime.module44_options ? runtime.module44_options->animate_swing : default_hit_select.animate_swing != 0,
             hit_live);
    if (runtime.version == GameVersion::legacy) {
        put(ControlField::freelook_enabled, runtime.freelook_enabled);
        snapshot(ControlField::freelook_key, runtime.view_override.virtual_key, runtime.freelook_enabled);
        snapshot(ControlField::freelook_clamp, runtime.view_override.clamp_pitch != 0, runtime.freelook_enabled);
        const auto& distance = runtime.view_distance;
        const bool distance_live = runtime.freelook_enabled && distance.has_value();
        snapshot(ControlField::freelook_distance, distance ? distance->multiplier : 1.0f, distance_live);
        snapshot(ControlField::freelook_view_clip, distance && distance->bypass_obstruction, distance_live);
        snapshot(ControlField::freelook_scroll_zoom, distance && distance->wheel_zoom, distance_live);
    } else {
        values[opendrip::control::index(ControlField::freelook_enabled)].reset();
        values[opendrip::control::index(ControlField::freelook_key)].reset();
        values[opendrip::control::index(ControlField::freelook_clamp)].reset();
        values[opendrip::control::index(ControlField::freelook_distance)].reset();
        values[opendrip::control::index(ControlField::freelook_view_clip)].reset();
        values[opendrip::control::index(ControlField::freelook_scroll_zoom)].reset();
    }
    return values;
}

template<typename Snapshot>
int control_fields_locked(Snapshot& result) {
    result.count = 0;
    const int status = control_state_locked(result.state);
    if constexpr (std::is_same_v<Snapshot, opendrip::control::FieldSnapshot>) {
        using opendrip::control::NetworkDelayStatus;
        using opendrip::control::SelectionSource;
        result.network_delay = NetworkDelayStatus::unknown;
        result.host = {};
        if (status == OPENDRIP_OK) {
            result.host.profile = opendrip::host_profile();
            result.host.source = runtime.game.requested_host_layout() ? SelectionSource::requested
                               : runtime.game.shared_host_layout() ? SelectionSource::shared
                               : SelectionSource::signature;
            if (!runtime.nio_source || !runtime.nio_source->scalar_dispatch_available()) {
                result.network_delay = NetworkDelayStatus::binding_unavailable;
            } else {
                result.network_delay = opendrip::production_nio_filter_configured()
                    ? NetworkDelayStatus::filter_configured : NetworkDelayStatus::filter_unset;
            }
        }
    }
    if (status == OPENDRIP_OK) {
        const auto values = control_values_locked();
        result.count = static_cast<uint32_t>(std::min(values.size(), std::size(result.values)));
        for (uint32_t index = 0; index < result.count; ++index) {
            result.values[index] = {index, static_cast<uint8_t>(values[index].has_value()), values[index].value_or(0)};
        }
    } else {
        std::fill(std::begin(result.values), std::end(result.values), OpenDripControlValueV1{});
    }
    return status;
}

std::optional<ControlField> control_enabled_field(uint32_t ordinal) {
    switch (ordinal) {
        case 2: return ControlField::triggerbot_enabled;
        case 5: return ControlField::aim_assist_enabled;
        case 8: return ControlField::auto_item_enabled;
        case 11: return ControlField::backtrack_enabled;
        case 16: return ControlField::fake_lag_enabled;
        case 1: return ControlField::sprint_reset_enabled;
        case 7: return ControlField::auto_clicker_enabled;
        case 34: return ControlField::right_clicker_enabled;
        case 36: return ControlField::strafe_enabled;
        case 3: return ControlField::tracers_enabled;
        case 9: return ControlField::auto_soup_enabled;
        case 10: return ControlField::auto_totem_enabled;
        case 12: return ControlField::block_esp_enabled;
        case 13: return ControlField::bridge_enabled;
        case 14: return ControlField::chams_enabled;
        case 15: return ControlField::chest_stealer_enabled;
        case 17: return ControlField::lag_enabled;
        case 18: return ControlField::break_enabled;
        case 19: return ControlField::place_enabled;
        case 20: return ControlField::fireball_enabled;
        case 23: return ControlField::item_esp_enabled;
        case 24: return ControlField::outlines_enabled;
        case 26: return ControlField::macros_enabled;
        case 27: return ControlField::misplace_enabled;
        case 28: return ControlField::options_inputs_enabled;
        case 29: return ControlField::name_tags_enabled;
        case 31: return ControlField::player_esp_enabled;
        case 32: return ControlField::reach_enabled;
        case 33: return ControlField::refill_enabled;
        case 37: return ControlField::timer_enabled;
        case 38: return ControlField::velocity_enabled;
        case 39: return ControlField::block_in_enabled;
        case 40: return ControlField::radar_enabled;
        case 42: return ControlField::trajectory_enabled;
        case 43: return ControlField::target_indicator_enabled;
        case 44: return ControlField::hit_enabled;
        default: return std::nullopt;
    }
}

int apply_control_module_locked(uint32_t ordinal, const ControlValues& values, ControlField changed) {
    using F = ControlField;
    const auto v = [&](F field) { return values[opendrip::control::index(field)].value(); };
    const auto b = [&](F field) { return static_cast<uint8_t>(v(field) != 0); };
    const auto i = [&](F field) { return static_cast<int32_t>(v(field)); };
    const auto f = [&](F field) { return static_cast<float>(v(field)); };
    const auto assign = [&](F field, auto& destination) {
        using Value = std::remove_reference_t<decltype(destination)>;
        destination = static_cast<Value>(v(field));
    };
    if (const auto enabled = control_enabled_field(ordinal); enabled && !b(*enabled)) {
        switch (ordinal) {
            case 2: return set_secondary_association_locked(nullptr);
            case 5: return set_tracked_association_locked(nullptr);
            case 8:
                set_blocking_axe_locked(nullptr);
                set_blocking_axe_hold_locked(nullptr);
                set_blocking_axe_buckets_locked(nullptr);
                return set_blocking_axe_selection_locked(nullptr);
            case 11: return set_backtrack_locked(nullptr);
            case 16: return set_position_trail_locked(nullptr);
            case 1: return set_module1_locked(nullptr);
            case 7: return set_module7_locked(nullptr);
            case 34: return set_module34_locked(nullptr);
            case 36: return set_module36_locked(nullptr);
            case 3: return set_module3_locked(nullptr);
            case 9: return set_mushroom_stew_locked(nullptr);
            case 10: return set_offhand_totem_locked(nullptr);
            case 12: return set_block_highlights_locked(std::nullopt);
            case 13: return set_module13_locked(nullptr);
            case 14: return set_module14_locked(nullptr);
            case 15:
                if (runtime.module15_transfer_settings) {
                    runtime.module15_control_titles = std::move(runtime.module15_transfer_settings->titles);
                }
                return set_module15_transfer_locked(nullptr);
            case 17: return set_lag_range_locked(nullptr);
            case 18: return set_fast_break_locked(nullptr);
            case 19: return set_fast_place_locked(nullptr);
            case 20: return set_fireball_warning_locked(nullptr, true);
            case 23: return set_dropped_items_locked(std::nullopt);
            case 24: return set_player_model_locked(nullptr);
            case 26:
                if (runtime.module26_settings) {
                    runtime.module26_control_effect = std::move(runtime.module26_settings->splash_effect_substring);
                }
                return set_module26_locked(nullptr);
            case 27: return set_misplace_locked(nullptr);
            case 28: return set_module28_locked(std::nullopt);
            case 31:
                configure_player_boxes_locked(nullptr);
                configure_player_skeleton_locked(nullptr, opendrip::PlayerSkeletonGpuColor::dynamic);
                configure_player_screen_overlay_locked(nullptr);
                return OPENDRIP_OK;
            case 32:
                set_reach_range_locked(nullptr);
                set_reach_hit_locked(nullptr);
                return set_reach_history_locked(nullptr);
            case 33:
                if (runtime.module33_refill_settings) {
                    runtime.module33_control_effect = std::move(runtime.module33_refill_settings->effect_substring);
                }
                return set_module33_refill_locked(nullptr);
            case 37: return set_module37_locked(nullptr);
            case 38: return set_module38_locked(nullptr);
            case 39: return set_module39_locked(nullptr);
            case 40:
                if (!runtime.hud_radar) return OPENDRIP_OK;
                break;
            case 42:
                if (!runtime.trajectory) return set_trajectory_locked(nullptr);
                break;
            case 43: return set_associated_marker_locked(nullptr);
            case 44: return set_module44_locked(nullptr);
        }
    }
    switch (ordinal) {
        case 2: {
            const OpenDripJvmSecondaryAssociationV1 settings{sizeof(settings),
                f(F::triggerbot_minimum_cooldown_percent), f(F::triggerbot_reach), f(F::triggerbot_bounds_margin),
                i(F::triggerbot_range_extension_percent), 1, static_cast<uint8_t>(i(F::triggerbot_living_entities)),
                b(F::triggerbot_use_reach), b(F::triggerbot_expand_bounds), b(F::triggerbot_exclude_listed),
                b(F::triggerbot_exclude_teammates), b(F::triggerbot_exclude_classified_players),
                b(F::triggerbot_use_fixed_legacy_cooldown), b(F::triggerbot_require_held_weapon),
                b(F::triggerbot_allow_axe), b(F::triggerbot_require_manual_attack_idle),
                b(F::triggerbot_require_falling), b(F::triggerbot_wait_for_descent)};
            const int result = set_secondary_association_locked(&settings);
            return result == OPENDRIP_OK ? set_secondary_window_actions_locked(b(F::triggerbot_window_actions)) : result;
        }
        case 5: {
            const OpenDripJvmTrackedAssociationV1 settings{sizeof(settings), 1, i(F::aim_assist_target_mode),
                f(F::aim_assist_range), f(F::aim_assist_angular_limit), f(F::aim_assist_retention_millis), f(F::aim_assist_reach),
                b(F::aim_assist_require_attack), b(F::aim_assist_require_held_item), b(F::aim_assist_allow_axe),
                b(F::aim_assist_pause_on_block_hit), b(F::aim_assist_retain_until_attack_release), b(F::aim_assist_allow_invisible),
                b(F::aim_assist_minimum_range), b(F::aim_assist_extended_reach), b(F::aim_assist_require_line_of_sight),
                b(F::aim_assist_exclude_teammates), b(F::aim_assist_exclude_listed), b(F::aim_assist_exclude_classified_players)};
            const int result = set_tracked_association_locked(&settings);
            if (result != OPENDRIP_OK) return result;
            if (changed != F::aim_assist_enabled && changed < F::aim_assist_turn) return OPENDRIP_OK;
            const OpenDripJvmTrackedAssociationTurnV1 turn{sizeof(turn), i(F::aim_assist_point_mode),
                f(F::aim_assist_horizontal_speed), f(F::aim_assist_vertical_speed), f(F::aim_assist_deadzone_degrees),
                b(F::aim_assist_turn), b(F::aim_assist_adjust_pitch)};
            return set_tracked_association_turn_locked(&turn);
        }
        case 8: {
            const OpenDripJvmBlockingAxeV1 axe{sizeof(axe), b(F::auto_item_axe_switch),
                b(F::auto_item_exclude_listed), b(F::auto_item_exclude_teammates), b(F::auto_item_exclude_classified_players)};
            const OpenDripJvmBlockingAxeHoldV1 hold{sizeof(hold), b(F::auto_item_axe_hold), i(F::auto_item_axe_hold_ms)};
            const OpenDripJvmBlockingAxeBucketsV1 buckets{sizeof(buckets), b(F::auto_item_water), b(F::auto_item_lava),
                f(F::auto_item_water_setting)};
            const OpenDripJvmBlockingAxeSelectionV1 selection{sizeof(selection), b(F::auto_item_weapon),
                b(F::auto_item_tool), b(F::auto_item_require_sneak), i(F::auto_item_mining_ticks)};
            if (!runtime.texture_native_class) return OPENDRIP_HOST_FAILURE;
            if (changed == F::auto_item_enabled &&
                !(axe.enabled || hold.enabled || buckets.water || buckets.lava || selection.weapon || selection.tool))
                return OPENDRIP_INVALID_ARGUMENT;
            if (!runtime.blocking_axe_enabled() || changed == F::auto_item_enabled) {
                set_blocking_axe_locked(&axe);
                set_blocking_axe_hold_locked(&hold);
                set_blocking_axe_buckets_locked(&buckets);
                return set_blocking_axe_selection_locked(&selection);
            }
            if (changed < F::auto_item_axe_hold) return set_blocking_axe_locked(&axe);
            if (changed < F::auto_item_water) return set_blocking_axe_hold_locked(&hold);
            if (changed < F::auto_item_weapon) return set_blocking_axe_buckets_locked(&buckets);
            return set_blocking_axe_selection_locked(&selection);
        }
        case 11: {
            const OpenDripJvmBacktrackV1 settings{sizeof(settings), i(F::backtrack_hold_millis),
                f(F::backtrack_minimum_distance), f(F::backtrack_maximum_distance), 1, b(F::backtrack_require_weapon),
                b(F::backtrack_allow_axe), b(F::backtrack_require_recent_attack), b(F::backtrack_exclude_listed),
                b(F::backtrack_exclude_teammates), b(F::backtrack_exclude_classified_players)};
            return set_backtrack_locked(&settings);
        }
        case 16: {
            const OpenDripJvmPositionTrailV1 settings{sizeof(settings), static_cast<uint32_t>(i(F::fake_lag_virtual_key)),
                i(F::fake_lag_mode), i(F::fake_lag_event_limit), i(F::fake_lag_effect_mode), 1, b(F::fake_lag_show_trail),
                b(F::fake_lag_exclude_listed), b(F::fake_lag_exclude_classified_players),
                f(F::fake_lag_red), f(F::fake_lag_green), f(F::fake_lag_blue)};
            const OpenDripJvmPositionTrailPolicyV1 policy{sizeof(policy), i(F::fake_lag_delay_millis),
                b(F::fake_lag_require_weapon), b(F::fake_lag_alternate), b(F::fake_lag_cancel_on_recent_attack),
                b(F::fake_lag_cancel_on_hurt), b(F::fake_lag_allow_axe)};
            if (!runtime.clear_native_class) return OPENDRIP_HOST_FAILURE;
            const int result = set_position_trail_policy_locked(&policy);
            if (result != OPENDRIP_OK) return result;
            runtime.fake_lag_bidirectional = b(F::fake_lag_bidirectional) != 0;
            return set_position_trail_locked(&settings);
        }
        case 1: {
            const OpenDripJvmModule1V1 settings{sizeof(settings),
                i(F::sprint_reset_mode), i(F::sprint_reset_delay_millis), i(F::sprint_reset_duration_millis),
                1, b(F::sprint_reset_require_held_weapon)};
            return set_module1_locked(&settings);
        }
        case 7: {
            const OpenDripJvmModule7V1 settings{sizeof(settings),
                i(F::auto_clicker_mode), i(F::auto_clicker_right_mode), f(F::auto_clicker_left_rate),
                f(F::auto_clicker_right_rate), 1, b(F::auto_clicker_short_release),
                b(F::auto_clicker_weapon_only), b(F::auto_clicker_allow_axe), b(F::auto_clicker_hold_to_mine),
                b(F::auto_clicker_shift_container_click), b(F::auto_clicker_fast_container_click), b(F::auto_clicker_wait_for_fall),
                b(F::auto_clicker_require_right_down)};
            return set_module7_locked(&settings);
        }
        case 34: {
            const OpenDripJvmModule34V1 settings{sizeof(settings),
                f(F::right_clicker_rate), i(F::right_clicker_startup_delay_ms), 1,
                b(F::right_clicker_blocks_only), b(F::right_clicker_wool_only), b(F::right_clicker_throwables_only),
                b(F::right_clicker_shift_inventory), b(F::right_clicker_pause_while_left)};
            return set_module34_locked(&settings);
        }
        case 36: {
            const OpenDripJvmModule36V1 settings{sizeof(settings),
                f(F::strafe_range), i(F::strafe_interval_ticks), i(F::strafe_activation_key),
                1, b(F::strafe_require_held_weapon), b(F::strafe_require_attack),
                b(F::strafe_require_recent_hit), b(F::strafe_exclude_listed), b(F::strafe_exclude_teammates),
                b(F::strafe_exclude_classified_players)};
            return set_module36_locked(&settings);
        }
        case 3: {
            OpenDripJvmModule3V1 options{};
            options.size = sizeof(options);
            options.enabled = 1;
            visit_tracers_fields(options, assign);
            return set_module3_locked(&options);
        }
        case 9: {
            const OpenDripJvmMushroomStewV1 settings{sizeof(settings), 1, b(F::auto_soup_drop_bowl),
                b(F::auto_soup_include_axe), i(F::auto_soup_mode), i(F::auto_soup_virtual_key),
                i(F::auto_soup_health_threshold), i(F::auto_soup_delay_ticks)};
            return set_mushroom_stew_locked(&settings);
        }
        case 10: {
            const OpenDripJvmOffhandTotemV1 settings{sizeof(settings), 1, b(F::auto_totem_restore_offhand),
                i(F::auto_totem_health_threshold), i(F::auto_totem_delay_ms)};
            return set_offhand_totem_locked(&settings);
        }
        case 12: {
            auto options = runtime.block_highlights.value_or(default_block_esp);
            visit_block_esp_fields(options, [&](F field, auto& value) {
                if (!runtime.block_highlights || changed == field) assign(field, value);
            });
            return set_block_highlights_locked(options);
        }
        case 13: {
            const OpenDripJvmModule13V1 s{sizeof(s), i(F::bridge_mode), i(F::bridge_delay), f(F::bridge_edge),
                1, b(F::bridge_sneak), b(F::bridge_ground)};
            return set_module13_locked(&s);
        }
        case 14: {
            OpenDripJvmModule14V1 settings{};
            settings.size = sizeof(settings);
            settings.enabled = 1;
            visit_chams_fields(settings, assign);
            return set_module14_locked(&settings);
        }
        case 15: {
            const auto& titles = runtime.module15_transfer_settings ? runtime.module15_transfer_settings->titles
                                                                    : runtime.module15_control_titles;
            const bool has_titles = !titles[0].empty() || !titles[1].empty();
            const OpenDripJvmModule15TransferV1 settings{sizeof(settings), i(F::chest_stealer_speed),
                i(F::chest_stealer_block_limit), i(F::chest_stealer_other_limit), 1, b(F::chest_stealer_shift_click),
                b(F::chest_stealer_title_filter), b(F::chest_stealer_allow_axe), has_titles ? titles[0].c_str() : "Chest",
                has_titles ? titles[1].c_str() : "箱子"};
            return set_module15_transfer_locked(&settings, true);
        }
        case 17: {
            OpenDripJvmLagRangeV1 s{sizeof(s), i(F::lag_delay), 1, b(F::lag_weapon), b(F::lag_axe),
                b(F::lag_listed), b(F::lag_team), b(F::lag_classified)};
            if (runtime.lag_range) {
                s = *runtime.lag_range;
                if (changed == F::lag_enabled) s.enabled = b(F::lag_enabled);
                if (changed == F::lag_delay) s.delay_millis = i(F::lag_delay);
                if (changed == F::lag_weapon) s.require_weapon = b(F::lag_weapon);
                if (changed == F::lag_axe) s.allow_axe = b(F::lag_axe);
                if (changed == F::lag_listed) s.exclude_listed = b(F::lag_listed);
                if (changed == F::lag_team) s.exclude_teammates = b(F::lag_team);
                if (changed == F::lag_classified) s.exclude_classified_players = b(F::lag_classified);
            }
            return set_lag_range_locked(&s);
        }
        case 18: {
            const OpenDripJvmFastBreakV1 s{sizeof(s), i(F::break_delay), f(F::break_multiplier),
                1, b(F::break_tool), b(F::break_instant), b(F::break_beds)};
            return set_fast_break_locked(&s);
        }
        case 19: {
            const OpenDripJvmFastPlaceV1 s{sizeof(s), i(F::place_delay), 1};
            return set_fast_place_locked(&s);
        }
        case 20: {
            const auto* current = runtime.active_fireball_warning();
            const auto enabled = current && changed != F::fireball_enabled ? current->settings.enabled : b(F::fireball_enabled);
            const auto text = current && changed != F::fireball_text ? current->settings.show_text : b(F::fireball_text);
            const OpenDripJvmHudFireballWarningV1 s{sizeof(s), enabled, i(F::fireball_mode), text,
                f(F::fireball_red), f(F::fireball_green), f(F::fireball_blue), f(F::fireball_scale), f(F::fireball_distance), nullptr};
            return set_fireball_warning_locked(&s, true);
        }
        case 21: {
            if (changed == F::freelook_enabled) runtime.freelook_enabled = b(F::freelook_enabled);
            if (!runtime.freelook_enabled) return OPENDRIP_OK;
            auto s = runtime.view_override;
            s.size = sizeof(s);
            s.virtual_key = static_cast<uint32_t>(i(F::freelook_key));
            s.clamp_pitch = b(F::freelook_clamp);
            const int override_result = set_view_override_locked(&s);
            if (override_result != OPENDRIP_OK) return override_result;
            if (s.virtual_key == 0) return set_view_distance_locked(nullptr);
            const OpenDripJvmViewDistanceV1 distance{sizeof(distance), f(F::freelook_distance),
                b(F::freelook_scroll_zoom), b(F::freelook_view_clip)};
            return set_view_distance_locked(&distance);
        }
        case 23: {
            runtime.item_esp_show_count = b(F::item_esp_show_count) != 0;
            DroppedItemOptions options{};
            visit_item_esp_fields(options, assign);
            return set_dropped_items_locked(options);
        }
        case 24: {
            OpenDripJvmPlayerModelV1 options{};
            options.size = sizeof(options);
            options.enabled = 1;
            visit_outlines_fields(options, assign);
            return set_player_model_locked(&options);
        }
        case 26: {
            const char* effect = default_healing_effect(runtime.version);
            if (runtime.module26_settings) {
                effect = runtime.module26_settings->splash_effect_substring.c_str();
            } else if (runtime.module26_control_effect) {
                effect = runtime.module26_control_effect->c_str();
            }
            OpenDripJvmModule26V1 settings{sizeof(settings), 1, {}, i(F::macros_repeat_delay_ms),
                                          i(F::macros_health_threshold), effect};
            for (size_t key = 0; key < macro_key_fields.size(); ++key) {
                settings.action_keys[key] = i(macro_key_fields[key]);
            }
            return set_module26_locked(&settings);
        }
        case 27: {
            const OpenDripJvmMisplaceV1 settings{sizeof(settings), f(F::misplace_minimum), f(F::misplace_maximum), 1};
            const int result = set_misplace_locked(&settings);
            if (result == OPENDRIP_OK) runtime.misplace_disadvantage_mode = b(F::misplace_disadvantage_mode) != 0;
            return result;
        }
        case 28: {
            opendrip::Module28Options inputs{};
            for (const auto& [field, member] : options_input_fields) {
                assign(field, inputs.*member);
            }
            return set_module28_locked(inputs);
        }
        case 29: {
            OpenDripJvmPlayerTagsV1 options{};
            options.size = sizeof(options);
            options.enabled = b(F::name_tags_enabled);
            OpenDripJvmPlayerTagEquipmentV2 equipment{};
            equipment.size = sizeof(equipment);
            visit_name_tags_fields(options, equipment, assign);
            const int status = set_player_tags_locked(&options);
            if (status == OPENDRIP_OK) runtime.player_tag_equipment = equipment;
            return status;
        }
        case 31: {
            const bool boxes_live = runtime.player_boxes.enabled != 0;
            const bool skeleton_live = runtime.player_skeleton.enabled != 0;
            auto boxes = boxes_live ? runtime.player_boxes : default_player_boxes;
            auto skeleton = skeleton_live ? runtime.player_skeleton : default_player_skeleton;
            auto screen = runtime.player_screen_overlay.value_or(default_player_screen);
            visit_player_boxes_fields(boxes, [&](F field, auto& value) {
                if (!boxes_live || changed == field) assign(field, value);
            });
            visit_player_skeleton_fields(skeleton, [&](F field, auto& value) {
                if (!skeleton_live || changed == field) assign(field, value);
            });
            visit_player_screen_fields(screen, [&](F field, auto& value) {
                if (!runtime.player_screen_overlay || changed == field) assign(field, value);
            });
            screen.enabled = 1;
            const auto color = static_cast<opendrip::PlayerSkeletonGpuColor>(i(F::player_esp_skeleton_gpu_color));
            if (!boxes.enabled && !skeleton.enabled && !draws_player_screen_overlay(&screen) &&
                changed == F::player_esp_enabled) {
                return OPENDRIP_INVALID_ARGUMENT;
            }
            if (!runtime.clear_native_class) {
                return OPENDRIP_HOST_FAILURE;
            }
            if (!valid_player_screen_overlay(&screen)) {
                return OPENDRIP_INVALID_ARGUMENT;
            }
            configure_player_boxes_locked(&boxes);
            configure_player_skeleton_locked(&skeleton, color);
            configure_player_screen_overlay_locked(&screen);
            return OPENDRIP_OK;
        }
        case 32: {
            const OpenDripJvmReachRangeV1 range{sizeof(range), 1, f(F::reach_min), f(F::reach_max)};
            const int range_result = set_reach_range_locked(&range);
            if (range_result != OPENDRIP_OK) return range_result;
            const OpenDripJvmReachHitV1 hit{sizeof(hit), i(F::reach_max_hits), f(F::reach_hitbox_expand),
                1, b(F::reach_sprint_check), b(F::reach_combo_mode),
                static_cast<uint8_t>(b(F::reach_hitboxes)), b(F::reach_vertical_check)};
            const int hit_result = set_reach_hit_locked(&hit);
            if (hit_result != OPENDRIP_OK) return hit_result;
            const OpenDripJvmReachHistoryV1 history{sizeof(history), i(F::reach_backtrack_ticks), 0,
                b(F::reach_show_trail), 0, 0, 0, 0,
                f(F::reach_trail_red), f(F::reach_trail_green), f(F::reach_trail_blue)};
            const int length = i(F::reach_backtrack_ticks);
            const int history_result = set_reach_history_locked(length > 0 ? &history : nullptr);
            if (history_result == OPENDRIP_OK) runtime.reach_require_chase = b(F::reach_require_chase) != 0;
            return history_result;
        }
        case 35: {
            const OpenDripJvmModule35V1 s{sizeof(s), b(F::sprint)};
            return set_module35_locked(&s);
        }
        case 33: {
            const char* effect = default_healing_effect(runtime.version);
            if (runtime.module33_refill_settings) {
                effect = runtime.module33_refill_settings->effect_substring.c_str();
            } else if (runtime.module33_control_effect) {
                effect = runtime.module33_control_effect->c_str();
            }
            const OpenDripJvmModule33RefillV1 settings{sizeof(settings), i(F::refill_trigger_key), i(F::refill_item_mode),
                i(F::refill_speed), 1, b(F::refill_shift_click), b(F::refill_merge_stacks), b(F::refill_automatic),
                b(F::refill_allow_axe), effect};
            const int result = set_module33_refill_locked(&settings);
            if (result == OPENDRIP_OK) runtime.refill_warning = b(F::refill_warning) != 0;
            return result;
        }
        case 37: {
            const OpenDripJvmModule37V1 s{sizeof(s), i(F::timer_key), i(F::timer_interval), f(F::timer_factor),
                1, b(F::timer_movement), b(F::timer_falling), b(F::timer_hurt), b(F::timer_trail)};
            return set_module37_locked(&s);
        }
        case 38: {
            const OpenDripJvmModule38V1 settings{sizeof(settings), i(F::velocity_mode), f(F::velocity_chance),
                f(F::velocity_horizontal_min), f(F::velocity_horizontal_max), f(F::velocity_away_min),
                f(F::velocity_away_max), i(F::velocity_hurt_offset), 1, b(F::velocity_require_nearby),
                b(F::velocity_require_attack), b(F::velocity_require_sprinting), b(F::velocity_check_target_hurt), 0};
            return set_module38_locked(&settings);
        }
        case 39: {
            const OpenDripJvmModule39V1 settings{sizeof(settings), 1,
                static_cast<uint32_t>(i(F::block_in_virtual_key)), b(F::block_in_orient_to_bed), b(F::block_in_restore_view),
                b(F::block_in_suppress_movement), f(F::block_in_speed), i(F::block_in_aim_delay), i(F::block_in_post_use_delay)};
            return set_module39_locked(&settings);
        }
        case 40: {
            const auto& current = runtime.hud_radar;
            const auto enabled = current && changed != F::radar_enabled ? current->settings.enabled : b(F::radar_enabled);
            const auto fireballs = current && changed != F::radar_fireballs ? current->settings.show_fireballs : b(F::radar_fireballs);
            const OpenDripJvmHudRadarV1 s{sizeof(s), enabled, f(F::radar_scale), i(F::radar_radius), i(F::radar_mode), fireballs,
                f(F::radar_player_red), f(F::radar_player_green), f(F::radar_player_blue),
                f(F::radar_other_red), f(F::radar_other_green), f(F::radar_other_blue),
                f(F::radar_fireball_red), f(F::radar_fireball_green), f(F::radar_fireball_blue)};
            configure_hud_radar_locked(s);
            return OPENDRIP_OK;
        }
        case 41: return set_bed_labels_locked(b(F::bed_labels_enabled), b(F::bed_labels_distance));
        case 42: {
            using Settings = OpenDripJvmTrajectoryV1;
            const auto& current = runtime.trajectory;
            const auto flag = [&](F field, uint8_t Settings::*member) {
                return current && changed != field ? (*current).*member : b(field);
            };
            const Settings s{sizeof(s),
                flag(F::trajectory_enabled, &Settings::enabled),
                flag(F::trajectory_preview, &Settings::preview_bow),
                flag(F::trajectory_line, &Settings::show_line),
                flag(F::trajectory_block, &Settings::show_block_hit),
                flag(F::trajectory_entity, &Settings::show_entity_hit),
                flag(F::trajectory_solid, &Settings::solid_marker),
                flag(F::trajectory_gl_line, &Settings::use_gl_line),
                flag(F::trajectory_radar, &Settings::associate_radar),
                flag(F::trajectory_arrows, &Settings::show_arrows),
                flag(F::trajectory_fireballs, &Settings::show_fireballs),
                flag(F::trajectory_throwables, &Settings::show_throwables),
                f(F::trajectory_line_red), f(F::trajectory_line_green), f(F::trajectory_line_blue),
                f(F::trajectory_marker_red), f(F::trajectory_marker_green), f(F::trajectory_marker_blue),
                {f(F::trajectory_arrow_red), f(F::trajectory_arrow_green), f(F::trajectory_arrow_blue)},
                {f(F::trajectory_fireball_red), f(F::trajectory_fireball_green), f(F::trajectory_fireball_blue)},
                {f(F::trajectory_throwable_red), f(F::trajectory_throwable_green), f(F::trajectory_throwable_blue)},
            };
            const int result = set_trajectory_locked(&s);
            if (result == OPENDRIP_OK) runtime.trajectory_override_colors = b(F::trajectory_override_colors) != 0;
            return result;
        }
        case 43: {
            runtime.associated_marker_override = b(F::target_indicator_override) != 0;
            runtime.associated_marker_rgb[0] = f(F::target_indicator_red);
            runtime.associated_marker_rgb[1] = f(F::target_indicator_green);
            runtime.associated_marker_rgb[2] = f(F::target_indicator_blue);
            const OpenDripJvmAssociatedMarkerV1 marker{sizeof(marker), i(F::target_indicator_mode), 1};
            return set_associated_marker_locked(&marker);
        }
        case 44: {
            const OpenDripJvmModule44V1 s{sizeof(s), i(F::hit_hurt), 1, b(F::hit_swing)};
            return set_module44_locked(&s);
        }
        default: return OPENDRIP_INVALID_ARGUMENT;
    }
}

int patch_control_chat_locked(ControlField field, double value) {
    using F = ControlField;
    auto& panel = runtime.hud_panel;
    const auto scale = static_cast<float>(value);
    switch (field) {
        case F::chat_enabled: set_panel_enable_override_locked(value != 0); break;
        case F::chat_unread: panel.show_unread = value != 0; break;
        case F::chat_hotkey: runtime.panel_hotkey = static_cast<uint32_t>(value); break;
        case F::chat_anchor: panel.status.anchor = static_cast<int32_t>(value); break;
        case F::chat_panel_scale:
            if (!valid_panel_scale(scale)) return OPENDRIP_INVALID_ARGUMENT;
            panel.unread.panel_scale = scale;
            break;
        case F::chat_text_scale:
            if (!valid_panel_text_scale(scale)) return OPENDRIP_INVALID_ARGUMENT;
            panel.text_scale = scale;
            break;
        case F::chat_red: panel.unread.icon_red = scale; break;
        case F::chat_green: panel.unread.icon_green = scale; break;
        case F::chat_blue: panel.unread.icon_blue = scale; break;
        case F::chat_local_messages: panel.local_messages = value != 0; break;
        default: return OPENDRIP_INVALID_ARGUMENT;
    }
    ++runtime.control_revision;
    return OPENDRIP_OK;
}

int patch_control_hud_list_locked(ControlField field, double value) {
    using F = ControlField;
    auto& appearance = runtime.module_list_appearance();
    const bool flag = value != 0;
    switch (field) {
        case F::hud_module_list:
            if (flag && !runtime.module_list) {
                const OpenDripJvmHudListV1 list{sizeof(list), appearance.hidden_categories, 0, 1.0f,
                                               appearance.alternate, appearance.show_suffix, appearance.show_keys,
                                               nullptr, 0};
                return set_hud_list_locked(&list, HudModuleListSource::live);
            }
            runtime.module_list_visible = flag;
            break;
        case F::hud_module_details: appearance.show_suffix = flag; break;
        case F::hud_module_keys: appearance.show_keys = flag; break;
        case F::hud_module_lowercase: appearance.alternate = flag; break;
        case F::hud_module_hidden_categories:
            appearance.hidden_categories = (appearance.hidden_categories & ~opendrip::hud_module_category_mask) |
                                           static_cast<uint32_t>(value);
            break;
        default: return OPENDRIP_INVALID_ARGUMENT;
    }
    ++runtime.control_revision;
    return OPENDRIP_OK;
}

int patch_control_hud_locked(ControlField field, double value) {
    using F = ControlField;
    if (field == F::hud_drop_shadow) {
        runtime.hud_drop_shadow = value != 0;
        ++runtime.control_revision;
        return OPENDRIP_OK;
    }
    if (field >= F::hud_module_list && field <= F::hud_module_hidden_categories) {
        return patch_control_hud_list_locked(field, value);
    }
    if (field == F::hud_module_scale) {
        runtime.module_scale = static_cast<float>(value);
        ++runtime.control_revision;
        return OPENDRIP_OK;
    }
    const auto flag = static_cast<uint8_t>(value != 0);
    for (const auto& [header_field, member] : hud_header_fields) {
        if (field == header_field) {
            runtime.hud_header_options.*member = flag;
            ++runtime.control_revision;
            return OPENDRIP_OK;
        }
    }
    auto settings = runtime.hud_settings;
    switch (field) {
        case F::hud_enabled:
            runtime.set_hud_enabled(flag != 0);
            ++runtime.control_revision;
            return OPENDRIP_OK;
        case F::fps: settings.show_fps = flag; break;
        case F::notices: settings.show_notices = flag; break;
        case F::rounded: settings.rounded = flag; break;
        case F::effects: settings.effects = flag; break;
        case F::lowercase: settings.lowercase_notices = flag; break;
        case F::scale: settings.scale = static_cast<float>(value); break;
        case F::red: settings.accent_red = static_cast<float>(value); break;
        case F::green: settings.accent_green = static_cast<float>(value); break;
        case F::blue: settings.accent_blue = static_cast<float>(value); break;
        case F::hud_mode: settings.mode = static_cast<int32_t>(value); break;
        default: return OPENDRIP_INVALID_ARGUMENT;
    }
    if (!valid_hud_settings(&settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const bool scale_changed = settings.scale != runtime.hud_settings.scale;
    const int result = set_hud_settings_locked(settings);
    if (result == OPENDRIP_OK && scale_changed) {
        runtime.hud.invalidate_layout();
    }
    return result;
}

void patch_control_friends_locked(ControlField field, double value) {
    auto& friends = runtime.hud_radar_roster.settings;
    friends.size = sizeof(friends);
    for (const auto& [flag, member] : friends_flags) {
        if (field == flag) friends.*member = value != 0;
    }
    for (const auto& [channel, member] : friends_channels) {
        if (field == channel) friends.*member = static_cast<float>(value);
    }
    ++runtime.control_revision;
}

void patch_control_anti_bot_locked(ControlField field, double value) {
    auto& settings = runtime.player_exclusion_settings;
    settings.size = sizeof(settings);
    for (const auto& [flag, member] : anti_bot_flags) {
        if (field == flag) settings.*member = value != 0;
    }
    ++runtime.control_revision;
}

void patch_control_teams_locked(ControlField field, double value) {
    auto& policy = runtime.hud_radar_policy;
    policy.size = sizeof(policy);
    for (const auto& [flag, member] : team_flags) {
        if (field == flag) policy.*member = value != 0;
    }
    for (const auto& [channel, member] : team_channels) {
        if (field == channel) policy.*member = static_cast<float>(value);
    }
    ++runtime.control_revision;
}

template<typename Snapshot>
int patch_control_field(int32_t version, uint64_t session, uint32_t id, double value, Snapshot& applied) {
    using namespace opendrip::control;
    if (id >= std::size(applied.values) || !session ||
        !supported(definitions[id], version) || !valid(definitions[id], value)) return OPENDRIP_INVALID_ARGUMENT;
    if (definitions[id].type == FieldType::number) value = static_cast<float>(value);
    if (!valid(definitions[id], value)) return OPENDRIP_INVALID_ARGUMENT;
    const std::lock_guard lock(runtime_mutex);
    const int status = control_fields_locked(applied);
    if (status != OPENDRIP_OK) return status;
    if (applied.state.version != version || applied.state.session != session) return OPENDRIP_INVALID_ARGUMENT;
    const auto& field = definitions[id];
    if (hud_display_key(field.field)) {
        set_hud_module_key_locked(field.ordinal, static_cast<uint8_t>(value));
        return control_fields_locked(applied);
    }
    if (field.field == Field::brightness) {
        runtime.mode = value != 0 ? Mode::on : Mode::off;
        ++runtime.control_revision;
        return control_fields_locked(applied);
    }
    if (field.ordinal == 6) {
        patch_control_anti_bot_locked(field.field, value);
        return control_fields_locked(applied);
    }
    if (field.ordinal == 0) {
        patch_control_teams_locked(field.field, value);
        return control_fields_locked(applied);
    }
    if (field.ordinal == 22) {
        patch_control_friends_locked(field.field, value);
        return control_fields_locked(applied);
    }
    if (field.field == Field::radar_fixed_player_color) {
        runtime.hud_radar_policy.use_player_name_color = value == 0;
        ++runtime.control_revision;
        control_fields_locked(applied);
        return OPENDRIP_OK;
    }
    if (trajectory_palette_channel(field.field)) {
        runtime.trajectory_palette[trajectory_palette_index(field.field)] = static_cast<float>(value);
        ++runtime.control_revision;
        return control_fields_locked(applied);
    }
    if (field.ordinal == 4 || field.ordinal == 25) {
        const int result = field.ordinal == 4
            ? patch_control_chat_locked(field.field, value)
            : patch_control_hud_locked(field.field, value);
        control_fields_locked(applied);
        return result;
    }
    auto values = control_values_locked();
    values[id] = value;
    const auto enabled = control_enabled_field(field.ordinal);
    // A disabled module can receive explicit parameters without being enabled.
    const bool staging = enabled && field.field != *enabled && !values[index(*enabled)].value_or(0);
    if (!staging && (!enabled || values[index(*enabled)].value_or(0))) {
        for (const auto& required : definitions) {
            if (required.ordinal == field.ordinal && supported(required, version) &&
                !trajectory_palette_channel(required.field) && !hud_display_key(required.field) &&
                !values[index(required.field)])
                return OPENDRIP_INVALID_ARGUMENT;
        }
    }
    const bool retained_settings = field.ordinal == 29 || (field.ordinal == 40 && runtime.hud_radar) ||
                                   (field.ordinal == 42 && runtime.trajectory);
    const bool draft_only = staging && !retained_settings;
    const int result = draft_only ? OPENDRIP_OK : apply_control_module_locked(field.ordinal, values, field.field);
    if (result == OPENDRIP_OK) {
        for (const auto& cached : definitions) {
            if (cached.ordinal == field.ordinal && !trajectory_palette_channel(cached.field) &&
                !hud_display_key(cached.field)) {
                runtime.control_drafts[index(cached.field)] = values[index(cached.field)];
            }
        }
        ++runtime.control_revision;
    }
    control_fields_locked(applied);
    return result;
}

}

int opendrip_jvm_get_control_fields(OpenDripControlFieldsV1* fields) {
    if (!fields || fields->size != sizeof(*fields)) return OPENDRIP_INVALID_ARGUMENT;
    const std::lock_guard lock(runtime_mutex);
    return control_fields_locked(*fields);
}

int opendrip_jvm_patch_control_field(int32_t version, uint64_t session, uint32_t id, double value,
                                    OpenDripControlFieldsV1* applied) {
    if (!applied || applied->size != sizeof(*applied)) return OPENDRIP_INVALID_ARGUMENT;
    return patch_control_field(version, session, id, value, *applied);
}

int opendrip::control::get_fields(FieldSnapshot& result) {
    const std::lock_guard lock(runtime_mutex);
    return control_fields_locked(result);
}

int opendrip::control::patch_field(int32_t version, uint64_t session, uint32_t id, double value, FieldSnapshot& result) {
    return patch_control_field(version, session, id, value, result);
}

int opendrip::control::inherit_trajectory_channel(int32_t version, uint64_t session, uint32_t id,
                                                  FieldSnapshot& result) {
    if (!session || id >= definitions.size() || !supported(definitions[id], version) ||
        !trajectory_palette_channel(definitions[id].field)) return OPENDRIP_INVALID_ARGUMENT;
    const std::lock_guard lock(runtime_mutex);
    const int status = control_fields_locked(result);
    if (status != OPENDRIP_OK) return status;
    if (result.state.version != version || result.state.session != session) return OPENDRIP_INVALID_ARGUMENT;
    runtime.trajectory_palette[trajectory_palette_index(definitions[id].field)].reset();
    ++runtime.control_revision;
    return control_fields_locked(result);
}

int opendrip::control::chat_messages(uint64_t session, std::string_view message, std::string& response) {
    const std::lock_guard lock(runtime_mutex);
    if (const int status = active_status(); status != OPENDRIP_OK) return status;
    auto& panel = runtime.hud_panel;
    if (session != runtime.control_session || !panel.enabled(runtime.hud_enabled) || !panel.uses_local_messages()) {
        return OPENDRIP_BUSY;
    }
    try {
        if (!message.empty()) {
            if (!valid_hud_panel_message(message)) return OPENDRIP_INVALID_ARGUMENT;
            message = trim_hud_panel_message(message);
            if (message.empty()) return OPENDRIP_INVALID_ARGUMENT;
            panel.local_records.post({-1, 0, 0, 1, "Console", std::string(message)});
            return OPENDRIP_OK;
        }

        response = "{\"messages\":[";
        bool first = true;
        for (const auto& record : panel.local_records.entries()) {
            if (!first) response += ',';
            first = false;
            response += record.kind == 5 ? "{\"source\":\"Game\",\"text\":\"" :
                                            "{\"source\":\"Console\",\"text\":\"";
            for (const auto ch : record.body) {
                if (ch == '"' || ch == '\\') response += '\\';
                response += ch;
            }
            response += "\"}";
        }
        response += "]}";
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        response.clear();
        return OPENDRIP_HOST_FAILURE;
    }
}
