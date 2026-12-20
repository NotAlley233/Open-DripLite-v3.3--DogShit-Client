#ifndef OPENDRIP_JVM_H
#define OPENDRIP_JVM_H

#include <jni.h>
#include <opendrip/client.h>
#include <opendrip/hud_list.h>
#include <opendrip/hud_notice.h>

#ifdef __cplusplus
extern "C" {
#endif

enum OpenDripJvmVersion {
    OPENDRIP_JVM_1_8_9 = 0,
    OPENDRIP_JVM_1_21_4 = 1
};

typedef struct OpenDripJvmHudSettingsV1 {
    uint32_t size;
    float scale;
    float accent_red;
    float accent_green;
    float accent_blue;
    int32_t mode;
    uint8_t show_fps;
    uint8_t show_notices;
    uint8_t rounded;
    uint8_t effects;
    uint8_t lowercase_notices;
} OpenDripJvmHudSettingsV1;

typedef struct OpenDripJvmHudHeaderV1 {
    uint32_t size;
    uint8_t show_badge;
    uint8_t show_title;
    uint8_t show_version;
    uint8_t lowercase;
} OpenDripJvmHudHeaderV1;

typedef struct OpenDripJvmHudUnreadV1 {
    uint32_t size;
    uint32_t unread_count;
    float panel_scale;
    float left_offset;
    float icon_red;
    float icon_green;
    float icon_blue;
    uint8_t records_available;
    uint8_t panel_open;
} OpenDripJvmHudUnreadV1;

typedef struct OpenDripJvmHudPanelSettingsV1 {
    uint32_t size;
    uint8_t enabled;
    uint8_t show_unread;
} OpenDripJvmHudPanelSettingsV1;

typedef struct OpenDripJvmHudPanelCountV1 {
    uint32_t size;
    int32_t count;
    int32_t anchor;
    uint8_t available;
} OpenDripJvmHudPanelCountV1;

typedef struct OpenDripJvmHudPanelRecordV1 {
    uint32_t size;
    int32_t id;
    uint32_t title_argb;
    uint8_t kind;
    uint8_t use_accent;
    const char* title;
    const char* body;
} OpenDripJvmHudPanelRecordV1;

typedef struct OpenDripJvmHudPanelInboxV1 {
    uint32_t size;
    uint8_t ready;
    uint8_t list_available;
} OpenDripJvmHudPanelInboxV1;

enum { OPENDRIP_JVM_HUD_PANEL_SLOT_SIZE = 0x408 };

typedef struct OpenDripJvmHudInventoryHintV1 {
    uint32_t size;
    uint8_t enabled;
    int32_t hotbar_first;
    int32_t hotbar_second;
    int32_t inventory_first;
    int32_t inventory_second;
    const char* first_label;
    const char* second_label;
} OpenDripJvmHudInventoryHintV1;

typedef struct OpenDripJvmHudInventoryWatchV1 {
    uint32_t size;
    const char* first_effect_substring;
    const char* first_label;
    const char* second_label;
} OpenDripJvmHudInventoryWatchV1;

typedef struct OpenDripJvmHudRadarV1 {
    uint32_t size;
    uint8_t enabled;
    float scale;
    int32_t radius;
    int32_t entity_mode;
    uint8_t show_fireballs;
    float player_red;
    float player_green;
    float player_blue;
    float other_red;
    float other_green;
    float other_blue;
    float fireball_red;
    float fireball_green;
    float fireball_blue;
} OpenDripJvmHudRadarV1;

typedef struct OpenDripJvmHudRadarPolicyV1 {
    uint32_t size;
    uint8_t use_player_name_color;
    uint8_t match_team_object;
    uint8_t match_team_prefix;
    uint8_t hide_teammates;
    uint8_t tint_teammates;
    uint8_t override_entity_color;
    int32_t entity_id;
    float teammate_red;
    float teammate_green;
    float teammate_blue;
    float entity_red;
    float entity_green;
    float entity_blue;
} OpenDripJvmHudRadarPolicyV1;

typedef struct OpenDripJvmAssociatedMarkerV1 {
    uint32_t size;
    int32_t mode;
    uint8_t enabled;
} OpenDripJvmAssociatedMarkerV1;

typedef enum OpenDripJvmDroppedItemCategory {
    OPENDRIP_DROPPED_ITEM_DIAMOND,
    OPENDRIP_DROPPED_ITEM_EMERALD,
    OPENDRIP_DROPPED_ITEM_IRON_INGOT,
    OPENDRIP_DROPPED_ITEM_GOLD_INGOT,
    OPENDRIP_DROPPED_ITEM_GOLDEN_APPLE,
    OPENDRIP_DROPPED_ITEM_WEAPONS,
    OPENDRIP_DROPPED_ITEM_OTHER,
    OPENDRIP_DROPPED_ITEM_CATEGORY_COUNT
} OpenDripJvmDroppedItemCategory;

typedef struct OpenDripJvmDroppedItemCategoryV1 {
    int32_t enabled;
    float red, green, blue;
} OpenDripJvmDroppedItemCategoryV1;

typedef struct OpenDripJvmDroppedItemsV1 {
    uint32_t size;
    int32_t enabled, box_mode, range, allow_axe, effect_mode;
    float effect_strength;
    OpenDripJvmDroppedItemCategoryV1 categories[OPENDRIP_DROPPED_ITEM_CATEGORY_COUNT];
} OpenDripJvmDroppedItemsV1;

typedef enum OpenDripJvmBlockHighlightCategory {
    OPENDRIP_BLOCK_HIGHLIGHT_EMERALD_ORE,
    OPENDRIP_BLOCK_HIGHLIGHT_DIAMOND_ORE,
    OPENDRIP_BLOCK_HIGHLIGHT_GOLD_ORE,
    OPENDRIP_BLOCK_HIGHLIGHT_IRON_ORE,
    OPENDRIP_BLOCK_HIGHLIGHT_LAPIS_ORE,
    OPENDRIP_BLOCK_HIGHLIGHT_REDSTONE_ORE,
    OPENDRIP_BLOCK_HIGHLIGHT_QUARTZ_ORE,
    OPENDRIP_BLOCK_HIGHLIGHT_SPAWNER,
    OPENDRIP_BLOCK_HIGHLIGHT_CHEST,
    OPENDRIP_BLOCK_HIGHLIGHT_ENDER_CHEST,
    OPENDRIP_BLOCK_HIGHLIGHT_BED,
    OPENDRIP_BLOCK_HIGHLIGHT_OBSIDIAN,
    OPENDRIP_BLOCK_HIGHLIGHT_ANCIENT_DEBRIS,
    OPENDRIP_BLOCK_HIGHLIGHT_CATEGORY_COUNT
} OpenDripJvmBlockHighlightCategory;

typedef struct OpenDripJvmBlockHighlightColorV1 {
    int32_t enabled;
    float red, green, blue;
} OpenDripJvmBlockHighlightColorV1;

typedef struct OpenDripJvmBlockHighlightsV1 {
    uint32_t size;
    int32_t enabled, mode, box_mode, chunk_span, effect_mode;
    float outline_width, effect_strength;
    uint8_t validate;
    OpenDripJvmBlockHighlightColorV1 colors[OPENDRIP_BLOCK_HIGHLIGHT_CATEGORY_COUNT];
} OpenDripJvmBlockHighlightsV1;

typedef struct OpenDripJvmPlayerSkeletonV1 {
    uint32_t size;
    int32_t distance_limit;
    int32_t effect_mode;
    uint8_t enabled;
    uint8_t show_invisible;
    uint8_t hide_excluded;
    uint8_t gpu_overrides_only;
    float red, green, blue;
    float cpu_red, cpu_green, cpu_blue;
} OpenDripJvmPlayerSkeletonV1;

typedef struct OpenDripJvmPlayerSkeletonV2 {
    uint32_t size;
    int32_t distance_limit;
    int32_t effect_mode;
    uint8_t enabled;
    uint8_t show_invisible;
    uint8_t hide_excluded;
    uint8_t fixed_gpu_rgb;
    float red, green, blue;
    float cpu_red, cpu_green, cpu_blue;
} OpenDripJvmPlayerSkeletonV2;

typedef struct OpenDripJvmPlayerBoxesV1 {
    uint32_t size;
    int32_t mode, effect_mode, distance_limit;
    float red, green, blue;
    float outline_width, effect_strength;
    uint8_t enabled, show_invisible, hide_excluded, fixed_gpu_rgb;
} OpenDripJvmPlayerBoxesV1;

typedef struct OpenDripJvmPlayerModelV1 {
    uint32_t size;
    int32_t distance_limit;
    float red, green, blue;
    float outline_width, effect_strength;
    uint8_t enabled, show_invisible, hide_excluded, fixed_rgb;
    uint8_t extended_effect;
} OpenDripJvmPlayerModelV1;

typedef struct OpenDripJvmModule3V1 {
    uint32_t size;
    int32_t mode, distance_limit;
    float red, green, blue;
    float scale_adjustment, distance_adjustment;
    uint8_t enabled, show_invisible, hide_excluded, hide_onscreen;
    uint8_t color_by_distance, pulse_nearby, fixed_rgb;
} OpenDripJvmModule3V1;

typedef struct OpenDripJvmModule14V1 {
    uint32_t size;
    float visible_red, visible_green, visible_blue;
    float occluded_red, occluded_green, occluded_blue;
    uint8_t enabled, polygon_offset, tint, hide_excluded, highlight_associated;
} OpenDripJvmModule14V1;

typedef struct OpenDripJvmPlayerTagsV1 {
    uint32_t size;
    int32_t range_limit;
    float red, green, blue;
    uint8_t enabled, show_invisible, hide_excluded, fixed_scale;
    uint8_t show_health, show_distance, custom_color, translucent_background;
    uint8_t legacy_host_text;
} OpenDripJvmPlayerTagsV1;

typedef struct OpenDripJvmPlayerTagEquipmentV1 {
    uint32_t size;
    uint8_t show_armor;
    uint8_t show_annotations;
} OpenDripJvmPlayerTagEquipmentV1;

typedef struct OpenDripJvmPlayerTagEquipmentV2 {
    uint32_t size;
    uint8_t show_armor;
    uint8_t show_held;
    uint8_t show_annotations;
} OpenDripJvmPlayerTagEquipmentV2;

typedef struct OpenDripJvmPlayerScreenEquipmentV1 {
    uint32_t size;
    int32_t distance_limit;
    uint8_t enabled, show_invisible, hide_excluded, show_armor, show_held, show_annotations;
} OpenDripJvmPlayerScreenEquipmentV1;

typedef struct OpenDripJvmPlayerScreenOverlayV1 {
    uint32_t size;
    int32_t distance_limit;
    float health_rounding;
    uint8_t enabled, show_invisible, hide_excluded, show_armor, show_held, show_annotations, show_health_bar;
} OpenDripJvmPlayerScreenOverlayV1;

typedef struct OpenDripJvmPlayerScreenOverlayV2 {
    uint32_t size;
    int32_t distance_limit, box_mode;
    float rounding, outline_width;
    float red, green, blue;
    uint8_t enabled, show_invisible, hide_excluded, show_armor, show_held, show_annotations, show_health_bar;
    uint8_t show_box, fixed_box_rgb;
} OpenDripJvmPlayerScreenOverlayV2;

typedef struct OpenDripJvmPositionTrailV1 {
    uint32_t size;
    uint32_t virtual_key;
    int32_t mode;
    int32_t event_limit;
    int32_t effect_mode;
    uint8_t enabled;
    uint8_t show_trail;
    uint8_t exclude_listed;
    uint8_t exclude_classified_players;
    float red, green, blue;
} OpenDripJvmPositionTrailV1;

typedef struct OpenDripJvmPositionTrailPolicyV1 {
    uint32_t size;
    int32_t delay_millis;
    uint8_t require_weapon;
    uint8_t alternate;
    uint8_t cancel_on_recent_attack;
    uint8_t cancel_on_hurt;
    uint8_t allow_axe;
} OpenDripJvmPositionTrailPolicyV1;

typedef struct OpenDripJvmViewOverrideV1 {
    uint32_t size;
    uint32_t virtual_key;
    uint8_t clamp_pitch;
} OpenDripJvmViewOverrideV1;

typedef struct OpenDripJvmViewDistanceV1 {
    uint32_t size;
    float multiplier;
    uint8_t wheel_zoom;
    uint8_t bypass_obstruction;
} OpenDripJvmViewDistanceV1;

typedef struct OpenDripJvmTrackedAssociationV1 {
    uint32_t size;
    uint8_t enabled;
    int32_t target_mode;
    float range;
    float angular_limit;
    float retention_millis;
    float reach;
    uint8_t require_attack;
    uint8_t require_held_item;
    uint8_t allow_axe;
    uint8_t pause_on_block_hit;
    uint8_t retain_until_attack_release;
    uint8_t allow_invisible;
    uint8_t minimum_range;
    uint8_t extended_reach;
    uint8_t require_line_of_sight;
    uint8_t exclude_teammates;
    uint8_t exclude_listed;
    uint8_t exclude_classified_players;
} OpenDripJvmTrackedAssociationV1;

typedef struct OpenDripJvmTrackedAssociationTurnV1 {
    uint32_t size;
    int32_t point_mode;
    float horizontal_speed;
    float vertical_speed;
    float deadzone_degrees;
    uint8_t enabled;
    uint8_t adjust_pitch;
} OpenDripJvmTrackedAssociationTurnV1;

typedef struct OpenDripJvmSecondaryAssociationV1 {
    uint32_t size;
    float minimum_cooldown_percent;
    float reach;
    float bounds_margin;
    int32_t range_extension_percent;
    uint8_t enabled;
    uint8_t living_entities;
    uint8_t use_reach;
    uint8_t expand_bounds;
    uint8_t exclude_listed;
    uint8_t exclude_teammates;
    uint8_t exclude_classified_players;
    uint8_t use_fixed_legacy_cooldown;
    uint8_t require_held_weapon;
    uint8_t allow_axe;
    uint8_t require_manual_attack_idle;
    uint8_t require_falling;
    uint8_t wait_for_descent;
} OpenDripJvmSecondaryAssociationV1;

typedef struct OpenDripJvmReachRangeV1 {
    uint32_t size;
    uint8_t enabled;
    float minimum;
    float maximum;
} OpenDripJvmReachRangeV1;

typedef struct OpenDripJvmBacktrackV1 {
    uint32_t size;
    int32_t hold_millis;
    float minimum_distance;
    float maximum_distance;
    uint8_t enabled;
    uint8_t require_weapon;
    uint8_t allow_axe;
    uint8_t require_recent_attack;
    uint8_t exclude_listed;
    uint8_t exclude_teammates;
    uint8_t exclude_classified_players;
} OpenDripJvmBacktrackV1;

typedef struct OpenDripJvmLagRangeV1 {
    uint32_t size;
    int32_t delay_millis;
    uint8_t enabled;
    uint8_t require_weapon;
    uint8_t allow_axe;
    uint8_t exclude_listed;
    uint8_t exclude_teammates;
    uint8_t exclude_classified_players;
} OpenDripJvmLagRangeV1;

typedef struct OpenDripJvmMisplaceV1 {
    uint32_t size;
    float minimum;
    float maximum;
    uint8_t enabled;
} OpenDripJvmMisplaceV1;

enum OpenDripJvmNativeWriteMode {
    OPENDRIP_JVM_NATIVE_WRITE_TIMED = 0,
    OPENDRIP_JVM_NATIVE_WRITE_HOLD = 1,
    OPENDRIP_JVM_NATIVE_WRITE_PASS = 2,
};

typedef struct OpenDripJvmModule13V1 {
    uint32_t size;
    int32_t mode;
    int32_t release_delay;
    float edge_distance;
    uint8_t enabled;
    uint8_t require_physical_sneak;
    uint8_t require_on_ground;
} OpenDripJvmModule13V1;

typedef struct OpenDripJvmFastBreakV1 {
    uint32_t size;
    int32_t hit_delay;
    float damage_multiplier;
    uint8_t enabled;
    uint8_t require_tool;
    uint8_t instant;
    uint8_t ignore_beds;
} OpenDripJvmFastBreakV1;

typedef struct OpenDripJvmFastPlaceV1 {
    uint32_t size;
    int32_t use_delay;
    uint8_t enabled;
} OpenDripJvmFastPlaceV1;

typedef struct OpenDripJvmModule28V1 {
    uint32_t size;
    uint8_t enabled;
    uint8_t clear_jump_delay;
    uint8_t resume_food_use;
    uint8_t clear_miss_time;
} OpenDripJvmModule28V1;

typedef struct OpenDripJvmModule1V1 {
    uint32_t size;
    int32_t mode;
    int32_t delay_millis;
    int32_t duration_millis;
    uint8_t enabled;
    uint8_t require_held_weapon;
} OpenDripJvmModule1V1;

typedef struct OpenDripJvmModule7V1 {
    uint32_t size;
    int32_t mode;
    int32_t right_mode;
    float left_rate;
    float right_rate;
    uint8_t enabled;
    uint8_t short_release;
    uint8_t weapon_only;
    uint8_t allow_axe;
    uint8_t hold_to_mine;
    uint8_t shift_container_click;
    uint8_t fast_container_click;
    uint8_t wait_for_fall;
    uint8_t require_right_down;
} OpenDripJvmModule7V1;

typedef struct OpenDripJvmModule15TransferV1 {
    uint32_t size;
    int32_t speed;
    int32_t block_limit;
    int32_t other_limit;
    uint8_t enabled;
    uint8_t shift_click;
    uint8_t title_filter;
    uint8_t allow_axe;
    const char* title_contains_a;
    const char* title_contains_b;
} OpenDripJvmModule15TransferV1;

typedef struct OpenDripJvmModule33RefillV1 {
    uint32_t size;
    int32_t trigger_key;
    int32_t item_mode;
    int32_t speed;
    uint8_t enabled;
    uint8_t shift_click;
    uint8_t merge_stacks;
    uint8_t automatic;
    uint8_t allow_axe;
    const char* first_effect_substring;
} OpenDripJvmModule33RefillV1;

typedef struct OpenDripJvmModule34V1 {
    uint32_t size;
    float rate;
    int32_t startup_delay_ms;
    uint8_t enabled;
    uint8_t blocks_only;
    uint8_t wool_only;
    uint8_t throwables_only;
    uint8_t shift_inventory;
    uint8_t pause_while_left;
} OpenDripJvmModule34V1;

typedef struct OpenDripJvmModule35V1 {
    uint32_t size;
    uint8_t enabled;
} OpenDripJvmModule35V1;

typedef struct OpenDripJvmModule36V1 {
    uint32_t size;
    float range;
    int32_t interval_ticks;
    int32_t activation_key;
    uint8_t enabled;
    uint8_t require_held_weapon;
    uint8_t require_attack;
    uint8_t require_recent_hit;
    uint8_t exclude_listed;
    uint8_t exclude_teammates;
    uint8_t exclude_classified_players;
} OpenDripJvmModule36V1;

typedef struct OpenDripJvmModule37V1 {
    uint32_t size;
    int32_t pause_key;
    int32_t interval_ticks;
    float factor;
    uint8_t enabled;
    uint8_t require_movement;
    uint8_t require_falling;
    uint8_t require_hurt;
    uint8_t require_position_trail;
} OpenDripJvmModule37V1;

typedef struct OpenDripJvmModule44V1 {
    uint32_t size;
    int32_t hurt_threshold;
    uint8_t enabled;
    uint8_t animate_swing;
} OpenDripJvmModule44V1;

typedef struct OpenDripJvmModule38V1 {
    uint32_t size;
    int32_t mode;
    float chance;
    float horizontal_min;
    float horizontal_max;
    float away_min;
    float away_max;
    int32_t hurt_offset;
    uint8_t enabled;
    uint8_t require_nearby;
    uint8_t require_attack;
    uint8_t require_sprinting;
    uint8_t check_target_hurt;
    uint8_t use_recent_attack; // Reserved for V1 layout. Module 2 controls the activity gate.
} OpenDripJvmModule38V1;

typedef struct OpenDripJvmReachHitV1 {
    uint32_t size;
    int32_t combo_limit;
    float bounds_expansion;
    uint8_t enabled;
    uint8_t sprint_only;
    uint8_t combo_only;
    uint8_t expand_bounds;
    uint8_t exclude_eye_level;
} OpenDripJvmReachHitV1;

typedef struct OpenDripJvmReachHistoryV1 {
    uint32_t size;
    int32_t history_length;
    int32_t effect_mode;
    uint8_t show_trail;
    uint8_t reset_when_approaching;
    uint8_t exclude_listed;
    uint8_t exclude_teammates;
    uint8_t exclude_classified_players;
    float red, green, blue;
} OpenDripJvmReachHistoryV1;

typedef struct OpenDripJvmBlockingAxeV1 {
    uint32_t size;
    uint8_t enabled;
    uint8_t exclude_listed;
    uint8_t exclude_teammates;
    uint8_t exclude_classified_players;
} OpenDripJvmBlockingAxeV1;

typedef struct OpenDripJvmBlockingAxeHoldV1 {
    uint32_t size;
    uint8_t enabled;
    int32_t duration_ms;
} OpenDripJvmBlockingAxeHoldV1;

typedef struct OpenDripJvmBlockingAxeBucketsV1 {
    uint32_t size;
    uint8_t water;
    uint8_t lava;
    float water_setting;
} OpenDripJvmBlockingAxeBucketsV1;

typedef struct OpenDripJvmBlockingAxeSelectionV1 {
    uint32_t size;
    uint8_t weapon;
    uint8_t tool;
    uint8_t require_sneak;
    int32_t mining_ticks;
} OpenDripJvmBlockingAxeSelectionV1;

typedef struct OpenDripJvmMushroomStewV1 {
    uint32_t size;
    uint8_t enabled;
    uint8_t drop_bowl;
    uint8_t include_axe;
    int32_t mode;
    int32_t virtual_key;
    int32_t health_threshold;
    int32_t delay_ticks;
} OpenDripJvmMushroomStewV1;

typedef struct OpenDripJvmOffhandTotemV1 {
    uint32_t size;
    uint8_t enabled;
    uint8_t restore_offhand;
    int32_t health_threshold;
    int32_t delay_ms;
} OpenDripJvmOffhandTotemV1;

typedef struct OpenDripJvmModule26V1 {
    uint32_t size;
    uint8_t enabled;
    int32_t action_keys[6];
    int32_t repeat_delay_ms;
    int32_t health_threshold;
    const char* splash_effect_substring;
} OpenDripJvmModule26V1;

typedef struct OpenDripJvmModule39V1 {
    uint32_t size;
    uint32_t enabled;
    uint32_t virtual_key;
    uint32_t orient_to_bed;
    uint32_t restore_view;
    uint32_t suppress_movement;
    float speed;
    int32_t aim_delay;
    int32_t post_use_delay;
} OpenDripJvmModule39V1;

typedef struct OpenDripJvmHudRadarRosterV1 {
    uint32_t size;
    uint8_t middle_button;
    uint8_t hide_members;
    uint8_t tint_members;
    float red;
    float green;
    float blue;
} OpenDripJvmHudRadarRosterV1;

typedef struct OpenDripJvmHudPlayerExclusionsV1 {
    uint32_t size;
    uint8_t enabled;
    uint8_t apply_to_radar;
    uint8_t require_roster;
    uint8_t require_visible;
    uint8_t require_grounded;
    uint8_t require_movement;
} OpenDripJvmHudPlayerExclusionsV1;

typedef struct OpenDripJvmHudFireballWarningV1 {
    uint32_t size;
    uint8_t enabled;
    int32_t mode;
    uint8_t show_text;
    float red;
    float green;
    float blue;
    float scale_adjustment;
    float distance_adjustment;
    const char* text;
} OpenDripJvmHudFireballWarningV1;

typedef struct OpenDripJvmHudBedLabelsV1 {
    uint32_t size;
    uint8_t enabled;
    uint8_t show_distance;
    const char* unprotected_text;
} OpenDripJvmHudBedLabelsV1;

typedef struct OpenDripJvmTrajectoryV1 {
    uint32_t size;
    uint8_t enabled;
    uint8_t preview_bow;
    uint8_t show_line;
    uint8_t show_block_hit;
    uint8_t show_entity_hit;
    uint8_t solid_marker;
    uint8_t use_gl_line;
    uint8_t associate_radar;
    uint8_t show_arrows;
    uint8_t show_fireballs;
    uint8_t show_throwables;
    float line_red, line_green, line_blue;
    float marker_red, marker_green, marker_blue;
    float arrow_rgb[3], fireball_rgb[3], throwable_rgb[3];
} OpenDripJvmTrajectoryV1;

typedef struct OpenDripJvmTrajectoryPaletteV1 {
    uint32_t size;
    float distant_rgb[3];
    float charging_rgb[3];
    float entity_rgb[3];
} OpenDripJvmTrajectoryPaletteV1;

typedef struct OpenDripJvmHudListV1 {
    uint32_t size;
    uint32_t hidden_categories;
    uint64_t frame_ms;
    float font_scale;
    uint8_t alternate;
    uint8_t show_suffix;
    uint8_t show_keys;
    const OpenDripHudModule* modules;
    size_t module_count;
} OpenDripJvmHudListV1;

enum OpenDripJvmHudModuleId {
    OPENDRIP_JVM_HUD_MODULE_BACKTRACK = 11,
    OPENDRIP_JVM_HUD_MODULE_LAG_RANGE = 17,
    OPENDRIP_JVM_HUD_MODULE_FIREBALL_WARNING = 20,
    OPENDRIP_JVM_HUD_MODULE_TIMER = 37,
};

// Call after native loading completes, on a JVM thread with JNI access.
// The game classes and native libraries must already be initialized.
// Keep the DLL loaded for the life of the process so in-flight calls can finish.
OPENDRIP_API int opendrip_jvm_start(JavaVM* vm, int version, int brightness);

// The next eligible frame applies each requested change. A nonzero flag
// enables the feature. Stop completes on a swap on the owning thread.
OPENDRIP_API int opendrip_jvm_set_brightness(int enabled);
// Controls the main HUD. The chat panel follows this switch by default.
// Inventory hints, radar, fireball warnings and bed labels use their own settings.
OPENDRIP_API int opendrip_jvm_set_hud(int enabled);
// Copies an entire settings snapshot. Host flags use zero or nonzero.
// Scale is positive, with 0.5 giving one HUD unit per window pixel.
// Accent channels are normalized. The lowercase flag is read at enqueue.
OPENDRIP_API int opendrip_jvm_set_hud_settings(const OpenDripJvmHudSettingsV1* settings);
// Shows the OpenDrip badge and title independently. The version label is
// part of the title and uses the client's compiled version label.
OPENDRIP_API int opendrip_jvm_set_hud_header(const OpenDripJvmHudHeaderV1* header);
// Supplies the lower-left unread count and panel state. Panel scale is
// positive, left_offset is in panel units and icon RGB is normalized.
// Missing records, an open panel or the host chat screen hide the badge.
// An available zero count while the badge can be shown resets its animation.
OPENDRIP_API int opendrip_jvm_set_hud_unread(const OpenDripJvmHudUnreadV1* unread);
// Controls the chat panel independently of the main HUD. show_unread affects
// only the closed panel's badge. Null restores the default linked behavior.
OPENDRIP_API int opendrip_jvm_set_hud_panel_settings(const OpenDripJvmHudPanelSettingsV1* settings);

/* Enable local panel input with a Windows virtual key released in the game window. Zero disables it. */
OPENDRIP_API int opendrip_jvm_set_hud_panel_hotkey(uint32_t key);
// Supplies a signed status count for the open panel. The unread snapshot
// provides panel_open and panel_scale. Anchor 1 aligns on the right. Null
// clears availability. A nonpositive available count resets the badge offset
// while the panel is open and the HUD rows are refreshed.
OPENDRIP_API int opendrip_jvm_set_hud_panel_count(const OpenDripJvmHudPanelCountV1* status);
// Applies the panel frame state. Values 1 and 2 select green and red. Other
// values select neutral gray. This also establishes that the panel list exists.
OPENDRIP_API int opendrip_jvm_set_hud_panel_border_state(uint8_t state);
// Copies two UTF-8 strings into the panel's recent records. Posting or clearing
// activates record-derived unread counts for this client session. ID -1 and
// kind other than 5 creates an unread record. Any other ID also marks the
// existing records read. Dismissing an open panel marks its records read when
// the panel list is available.
OPENDRIP_API int opendrip_jvm_post_hud_panel_record(const OpenDripJvmHudPanelRecordV1* record);
// Clears history. Open history is clamped against the next laid-out record set.
OPENDRIP_API int opendrip_jvm_clear_hud_panel_records(void);
// Configures the in-process panel inbox. Phase 6 consumes slots while ready,
// including when the panel is closed. A change in list_available creates an
// empty panel list or tears it down. Null closes the inbox and discards its
// pending slots.
OPENDRIP_API int opendrip_jvm_set_hud_panel_inbox(const OpenDripJvmHudPanelInboxV1* settings);
// Copies one 0x408-byte little-endian slot. Its first byte selects append (3),
// clear (5), border state (6), or count (7). Unknown tags are consumed silently.
// Type 3 uses offsets 0x08 (int32 ID), 0x0c (kind), 0x10 (ARGB), 0x14 (accent),
// 0x15 (UTF-8 title in 32 bytes), and 0x35 (UTF-8 body in 979 bytes).
// Each string must have a NUL within its field.
// Types 6 and 7 use offset 0x08 for the byte state and int32 count respectively.
// The inbox must be configured. Returns OPENDRIP_BUSY at capacity (63 slots).
OPENDRIP_API int opendrip_jvm_enqueue_hud_panel_slot(const uint8_t* slot, size_t size);
OPENDRIP_API int opendrip_jvm_dismiss_hud_panel(void);
// A positive wheel delta scrolls toward older records. The value matches the
// signed Windows wheel delta and is bounded by the last laid-out history.
OPENDRIP_API int opendrip_jvm_scroll_hud_panel(int32_t wheel_delta);
// Sets the positive font scale used by the open history, independently of the
// panel scale. The default value is 1.
OPENDRIP_API int opendrip_jvm_set_hud_panel_text_scale(float scale);
// Selects native byte editing and CF_TEXT for the window. The default uses UTF-8
// and CF_UNICODETEXT. Drafts and edit history belong to their respective modes.
OPENDRIP_API int opendrip_jvm_set_hud_panel_input_bytes(uint8_t enabled);
// Applies an editor key using Windows virtual-key values and modifier flags.
// Enter queues the trimmed draft for the host, or returns BUSY and keeps the
// draft when the queue is full. Escape dismisses the panel.
OPENDRIP_API int opendrip_jvm_edit_hud_panel(uint32_t key, uint8_t shift, uint8_t control);
// Inserts UTF-8 by default and raw input bytes in byte mode. Paste uses the
// clipboard input limit. Pasting empty text removes the selection.
OPENDRIP_API int opendrip_jvm_insert_hud_panel_text(const char* text, uint8_t paste);
// For both output functions, required includes the terminating NUL, or is
// zero if there is no text. A null destination with capacity zero queries
// the size. Too-small buffers report INVALID_ARGUMENT and retain the text.
// Cut and dequeue take effect only after a successful copy.
OPENDRIP_API int opendrip_jvm_copy_hud_panel_selection(char* destination, size_t capacity, size_t* required, uint8_t cut);
OPENDRIP_API int opendrip_jvm_take_hud_panel_submission(char* destination, size_t capacity, size_t* required);
// Enables native outbound behavior. A valid submission to a full queue clears the draft,
// saves it in history, and consumes a sequence number. Roster updates emit
// tags 1 and 2 while enabled. The default retains a full-queue draft for retry.
OPENDRIP_API int opendrip_jvm_set_hud_panel_outbound(uint8_t enabled);
// Copies and consumes the oldest 0x408-byte slot from the shared outbound queue.
// A null destination and zero capacity query size. Empty queues report zero.
// Insufficient capacity leaves the slot pending. Use this API to take roster
// events, which block the text-only reader until consumed.
// The uint32 payload length at offset 4 bounds the data at offset 8. Slots
// written in native mode can retain earlier data beyond that length after reuse.
OPENDRIP_API int opendrip_jvm_take_hud_panel_outbound_slot(uint8_t* destination, size_t capacity, size_t* required);
// Supplies matching slot counts for the centered inventory hint. The two
// nonempty UTF-8 labels are copied when enabled. Null or enabled = 0 clears it.
OPENDRIP_API int opendrip_jvm_set_hud_inventory_hint(const OpenDripJvmHudInventoryHintV1* hint);
// Selects read-only polling of the local player's 36 inventory slots. The
// second label describes mushroom stew. A nonempty effect-key substring
// enables the first category and requires its label. Strings are copied.
// Either inventory control supersedes the previous source. Null clears it.
OPENDRIP_API int opendrip_jvm_watch_hud_inventory(const OpenDripJvmHudInventoryWatchV1* watch);
// Watch the client world's loaded entities on GUI ticks. Entity modes 0, 1
// and 2 select other players, nonplayers and both, respectively. Fireballs
// have a separate switch. Scale is positive and RGB values are normalized.
// Radius is 1 to 46340. Null or enabled = 0 disables the radar.
OPENDRIP_API int opendrip_jvm_set_hud_radar(const OpenDripJvmHudRadarV1* radar);
// Sets display-name color sampling, either or both team comparisons and an
// optional ordinary-entity ID color. A team tint takes precedence over ID
// color, and hiding a teammate omits that point. Null restores fixed colors.
OPENDRIP_API int opendrip_jvm_set_hud_radar_policy(const OpenDripJvmHudRadarPolicyV1* policy);
// Middle button toggles the player under the crosshair in the game window.
// A hidden member is omitted. Member tint precedes team and entity ID tint.
// Null disables the roster controls and leaves the session's membership intact.
OPENDRIP_API int opendrip_jvm_set_hud_radar_roster(const OpenDripJvmHudRadarRosterV1* roster);
// Changes membership for a case-sensitive raw player name in JNI modified UTF-8.
// The next GUI tick uses the new membership. Null is invalid. Empty is allowed.
OPENDRIP_API int opendrip_jvm_set_hud_radar_roster_name(const char* name, uint8_t member);
// Samples other players on GUI ticks. The four require flags enable checks
// in addition to the name, pitch and entity ID checks. With apply_to_radar
// enabled, the radar omits excluded players before the roster and team rules.
// Null or enabled = 0 pauses sampling and retains the history.
OPENDRIP_API int opendrip_jvm_set_hud_player_exclusions(const OpenDripJvmHudPlayerExclusionsV1* exclusions);
// Shows approaching fireballs in the HUD using the last world camera. Modes
// 0 and 1 select viewport-edge and center-relative arrows. Other modes show
// only the enabled caption. Text is copied, and null uses the default caption.
// Null settings or enabled = 0 disable the warning.
OPENDRIP_API int opendrip_jvm_set_hud_fireball_warning(const OpenDripJvmHudFireballWarningV1* warning);
// Displays bed labels from the loaded client world. Null settings or enabled = 0 clear them.
// Optional unprotected_text is copied. Null text selects the built-in caption.
OPENDRIP_API int opendrip_jvm_set_hud_bed_labels(const OpenDripJvmHudBedLabelsV1* settings);
// Predicts the selected item's trajectory from the local player. Display
// flags draw in the world phase. A hit can provide the radar association
// when the radar's entity color override is enabled. Null disables prediction.
OPENDRIP_API int opendrip_jvm_set_trajectory(const OpenDripJvmTrajectoryV1* trajectory);
// Sets normalized RGB for distant segments, a charging bow, and entity hits.
// Null uses the base line color for all three.
OPENDRIP_API int opendrip_jvm_set_trajectory_palette(const OpenDripJvmTrajectoryPaletteV1* palette);
// Draws the associated entity in the world phase using the radar policy's colors.
// Mode 1 draws the rounded marker. Other modes draw the moving ring.
// The marker uses a tracked association, then a secondary association, then
// a held trajectory hit. The radar policy supplies the fallback entity ID.
// Null settings or enabled = 0 disable the marker.
OPENDRIP_API int opendrip_jvm_set_associated_marker(const OpenDripJvmAssociatedMarkerV1* marker);
// Draws rotating drop markers and world-space stack counts. Range zero disables
// the distance test. Other values are squared as signed 32-bit integers to
// obtain the cutoff for the ordinary distance.
// Effect mode zero uses the blurred composite. Other modes use outlines when
// box_mode is one and translucent boxes otherwise. Null settings disable drawing.
OPENDRIP_API int opendrip_jvm_set_dropped_items(const OpenDripJvmDroppedItemsV1* settings);
OPENDRIP_API int opendrip_jvm_set_block_highlights(const OpenDripJvmBlockHighlightsV1* settings);
OPENDRIP_API int opendrip_jvm_set_player_skeleton(const OpenDripJvmPlayerSkeletonV1* settings);
OPENDRIP_API int opendrip_jvm_set_player_skeleton_v2(const OpenDripJvmPlayerSkeletonV2* settings);
OPENDRIP_API int opendrip_jvm_set_player_boxes(const OpenDripJvmPlayerBoxesV1* settings);
OPENDRIP_API int opendrip_jvm_set_player_model(const OpenDripJvmPlayerModelV1* settings);
// Mode 0 draws world lines, 1 draws arrows on a center ring, and 2 draws projected arrows.
OPENDRIP_API int opendrip_jvm_set_module3(const OpenDripJvmModule3V1* settings);
// Controls the legacy fixed-function player model effects. Modern hosts skip these callbacks.
OPENDRIP_API int opendrip_jvm_set_module14(const OpenDripJvmModule14V1* settings);
OPENDRIP_API int opendrip_jvm_set_player_tags(const OpenDripJvmPlayerTagsV1* settings);
// Configures the armor row of enabled player tags. Null settings hide the row.
OPENDRIP_API int opendrip_jvm_set_player_tag_equipment(const OpenDripJvmPlayerTagEquipmentV1* settings);
// Configures worn armor and the selected item of enabled player tags.
OPENDRIP_API int opendrip_jvm_set_player_tag_equipment_v2(const OpenDripJvmPlayerTagEquipmentV2* settings);
// Configures projected equipment and clears the other screen overlay features.
OPENDRIP_API int opendrip_jvm_set_player_screen_equipment(const OpenDripJvmPlayerScreenEquipmentV1* settings);
// Configures projected equipment and health bars and clears the screen box.
OPENDRIP_API int opendrip_jvm_set_player_screen_overlay(const OpenDripJvmPlayerScreenOverlayV1* settings);
// Adds screen boxes. Mode 0 fills the box and mode 1 uses outlines.
// Any of the screen overlay setters accepts null to disable the screen overlay.
OPENDRIP_API int opendrip_jvm_set_player_screen_overlay_v2(const OpenDripJvmPlayerScreenOverlayV2* settings);
OPENDRIP_API int opendrip_jvm_set_position_trail(const OpenDripJvmPositionTrailV1* settings);
// Configures optional stage-6 capture conditions. A positive delay enables the
// inactive damage check when cancel_on_hurt is set. Null clears the policy.
OPENDRIP_API int opendrip_jvm_set_position_trail_policy(const OpenDripJvmPositionTrailPolicyV1* policy);
// Fixture-only activation of the configured Position Trail capture. It feeds
// the same query used by the native write route without a live nearby player.
OPENDRIP_API int opendrip_jvm_set_test_position_trail_active(int active);
// Fixture-only request to emit the self-filled Block-in reason-one completion.
OPENDRIP_API int opendrip_jvm_set_test_block_in_reason_one(void);
// Queues a local live-test command for the next game frame. Supported commands:
//   world <folder> [name]  - launch an integrated singleplayer world
//   status <0-4> [text]    - publish one client status notification
//   nearby <0|1>           - override the Position Trail nearby-player probe
// This is intended for the local control pipe and automated live tests.
OPENDRIP_API int opendrip_jvm_debug_command(const char* command);
// Configures the read gate and the write delay state. Null settings disable the corresponding module.
OPENDRIP_API int opendrip_jvm_set_backtrack(const OpenDripJvmBacktrackV1* settings);
OPENDRIP_API int opendrip_jvm_set_lag_range(const OpenDripJvmLagRangeV1* settings);
// Sets the Misplace catalog state and range shown in the live HUD list.
// The supported versions return before the module's gameplay path.
// A null argument disables the module's catalog entry.
OPENDRIP_API int opendrip_jvm_set_misplace(const OpenDripJvmMisplaceV1* settings);
// A host's native transport can query the current read decision and write plan.
// hold_trail_reads applies the optional trail read gate outside trail mode 4.
// A write query advances release countdowns and should run once per routed write.
// During another runtime callback these queries can return OPENDRIP_BUSY.
OPENDRIP_API int opendrip_jvm_query_native_read(uint8_t hold_trail_reads, uint8_t* held);
OPENDRIP_API int opendrip_jvm_query_native_write(int32_t* mode, int32_t* delay_millis);
// Fixture-only override for the live SocketDispatcher write plan. mode is
// 0=timed, 1=hold, 2=pass or -1=clear; millis is used by timed mode. Product
// hosts leave it cleared and use the module queries above.
OPENDRIP_API int opendrip_jvm_set_test_write_delay(int32_t mode, int32_t millis);
// Reports the installed SocketDispatcher read0/write0/readv0/writev0 binding.
// Counts are zero when the running VM has not initialized the dispatcher yet.
typedef struct OpenDripJvmNioBindingV1 {
    uint32_t size;
    uint32_t bindings;
    uint32_t callbacks;
    uint32_t ambiguous;
    uint32_t dead;
    // Per-operation entry points in read0, write0, readv0, writev0 order.
    uint32_t slot_bindings[4];
    uint32_t slot_callbacks[4];
    // Entries through the installed wrapper, whether or not a source is live.
    uint32_t slot_wrapper_calls[4];
    // NUL-terminated diagnostic from the last failed installation attempt.
    char error[160];
} OpenDripJvmNioBindingV1;
OPENDRIP_API int opendrip_jvm_get_nio_binding(OpenDripJvmNioBindingV1* status);
// In 1.8.9, holding the configured Windows key rotates the third-person view.
// Null settings or virtual_key = 0 release the view at the next callback.
OPENDRIP_API int opendrip_jvm_set_view_override(const OpenDripJvmViewOverrideV1* settings);
// Configures the 1.8.9 view override's distance, wheel input, and obstruction policy.
// The multiplier must be finite and positive. Null settings restore vanilla distance.
OPENDRIP_API int opendrip_jvm_set_view_distance(const OpenDripJvmViewDistanceV1* settings);
// Selects a tracked entity for radar colors and associated world markers.
// Mode 0 uses players. Mode 1 uses other living entities. Mode 2 uses both.
// Null settings or enabled = 0 clear the tracked association.
OPENDRIP_API int opendrip_jvm_set_tracked_association(const OpenDripJvmTrackedAssociationV1* settings);
// Controls phase 4 movement independently of the association selector. Null settings or enabled = 0 clear pending movement.
OPENDRIP_API int opendrip_jvm_set_tracked_association_turn(const OpenDripJvmTrackedAssociationTurnV1* settings);
// Updates the second association source on qualifying texture binds. Its
// selection is used after the tracked association and before trajectory hits.
OPENDRIP_API int opendrip_jvm_set_secondary_association(const OpenDripJvmSecondaryAssociationV1* settings);
// Enables window press and delayed release on successful secondary association (0 or 1).
// Disabling cancels its queued releases and releases a delivered press at the next swap.
OPENDRIP_API int opendrip_jvm_set_secondary_window_actions(int enabled);
// Configures edge-triggered sneaking when the player holds a placeable block.
// Mode 0 varies the edge distance. Other modes use the configured distance.
// Release delay is measured in GUI ticks. Null settings disable the module.
OPENDRIP_API int opendrip_jvm_set_module13(const OpenDripJvmModule13V1* settings);
// Configures the block-hit delay and breaking progress updates. Null disables them.
OPENDRIP_API int opendrip_jvm_set_fast_break(const OpenDripJvmFastBreakV1* settings);
// Caps the use delay for eligible held items. Null disables the cap.
OPENDRIP_API int opendrip_jvm_set_fast_place(const OpenDripJvmFastPlaceV1* settings);
// Enables stage 1 input handling, with independent jump, food-use and miss-delay options.
// Null or enabled = 0 disables it and releases any held right button.
OPENDRIP_API int opendrip_jvm_set_module28(const OpenDripJvmModule28V1* settings);
// Selects forward release (0), back (1), sneak (2), or sprint-key pause (3).
// Null disables phase callbacks while retaining the current timing state.
OPENDRIP_API int opendrip_jvm_set_module1(const OpenDripJvmModule1V1* settings);
// Configures phase 1 target state and phase 5 click rates (clicks per second).
// right_mode 0 disables right clicks, 1 uses the timer, and 2 uses target hurt time.
// Null disables the module and restores the button state at the next swap.
OPENDRIP_API int opendrip_jvm_set_module7(const OpenDripJvmModule7V1* settings);
// Sets container transfer limits. Title filtering needs at least one nonempty substring.
// Null or enabled = 0 disables transfer and clears its filters on the next swap.
OPENDRIP_API int opendrip_jvm_set_module15_transfer(const OpenDripJvmModule15TransferV1* settings);
// Sets the refill trigger and category (potion 0, stew 1, both 2). Null disables refill.
OPENDRIP_API int opendrip_jvm_set_module33_refill(const OpenDripJvmModule33RefillV1* settings);
// Sets the right-button rate in clicks per second and optional item filters.
// Null or enabled = 0 disables the stage-5 callback.
OPENDRIP_API int opendrip_jvm_set_module34(const OpenDripJvmModule34V1* settings);
// Holds the game's sprint binding on qualifying stage 1 callbacks. Null settings
// disable the module and release the binding on the next swap.
OPENDRIP_API int opendrip_jvm_set_module35(const OpenDripJvmModule35V1* settings);
// Adjusts forward and backward bindings at the configured target range.
// An interval of zero evaluates every stage 1 tick. Null disables the module.
OPENDRIP_API int opendrip_jvm_set_module36(const OpenDripJvmModule36V1* settings);
// Sets the client timer multiplier and phase-6 gates. Null restores 1.0 at the next swap.
OPENDRIP_API int opendrip_jvm_set_module37(const OpenDripJvmModule37V1* settings);
// Gates left-button input after the tracked hit sequence. The optional swing
// restarts local animation for a consumed press. Null disables the gate.
OPENDRIP_API int opendrip_jvm_set_module44(const OpenDripJvmModule44V1* settings);
// Mode 0 scales horizontal motion on the configured hurt-time edge. Mode 1
// uses a jump pulse. Chance and horizontal coefficients use percent units.
// Null settings or enabled = 0 remove the module from stage 1.
OPENDRIP_API int opendrip_jvm_set_module38(const OpenDripJvmModule38V1* settings);
// Supplies an observed module 2 activity timestamp in Unix epoch milliseconds
// to the attack gates of modules 5, 36 and 38. Zero clears the observation.
// Secondary window actions also publish their local press time.
OPENDRIP_API int opendrip_jvm_set_module38_attack_time(uint64_t timestamp_ms);
OPENDRIP_API int opendrip_jvm_set_reach_range(const OpenDripJvmReachRangeV1* settings);
OPENDRIP_API int opendrip_jvm_get_reach_range(float* range);
// Enables the reach range module's local crosshair hit update on qualifying texture binds.
OPENDRIP_API int opendrip_jvm_set_reach_hit(const OpenDripJvmReachHitV1* settings);
// Configures per-player position history for the enabled reach range module.
// A positive history_length retains up to history_length + 1 positions per player.
OPENDRIP_API int opendrip_jvm_set_reach_history(const OpenDripJvmReachHistoryV1* settings);
OPENDRIP_API int opendrip_jvm_set_blocking_axe(const OpenDripJvmBlockingAxeV1* settings);
OPENDRIP_API int opendrip_jvm_set_blocking_axe_hold(const OpenDripJvmBlockingAxeHoldV1* settings);
OPENDRIP_API int opendrip_jvm_set_blocking_axe_buckets(const OpenDripJvmBlockingAxeBucketsV1* settings);
OPENDRIP_API int opendrip_jvm_set_blocking_axe_selection(const OpenDripJvmBlockingAxeSelectionV1* settings);
OPENDRIP_API int opendrip_jvm_set_mushroom_stew(const OpenDripJvmMushroomStewV1* settings);
// Windows virtual keys are listed in action order. Zero leaves a slot unbound.
// The optional effect substring is copied and uses JNI modified UTF-8. An empty
// substring leaves action 6 without a matching item. Null settings disable new actions.
OPENDRIP_API int opendrip_jvm_set_module26(const OpenDripJvmModule26V1* settings);
OPENDRIP_API int opendrip_jvm_set_offhand_totem(const OpenDripJvmOffhandTotemV1* settings);
OPENDRIP_API int opendrip_jvm_set_module39(const OpenDripJvmModule39V1* settings);
// Replaces the HUD module list with a copy of the rows and their UTF-8 labels.
// Pass a snapshot with no modules to clear the list. The main text size is
// font_scale * 10 and must exceed 1. Every entry must supply a name.
// Use the same caller clock for frame_ms and transition_ms. Their difference
// at submission sets the initial age of the current enable/disable transition.
OPENDRIP_API int opendrip_jvm_set_hud_list(const OpenDripJvmHudListV1* list);
// Interprets the copied row IDs as positions in the original module catalog.
// Modules with a known runtime color source can override the supplied colors.
OPENDRIP_API int opendrip_jvm_set_hud_list_catalog(const OpenDripJvmHudListV1* list);
// Uses the client's catalog order, categories, visibility, and observed module
// transitions. Pass null to clear the list. Optional entries override copied
// UTF-8 labels and colors by unique catalog IDs 1 through 44. A null name uses
// the catalog label, and a null alternate name uses the ASCII-folded main label.
// The runtime supplies frame_ms, category, transition_ms, enabled and listed.
OPENDRIP_API int opendrip_jvm_set_hud_list_live(const OpenDripJvmHudListV1* list);
// Supplies a Windows virtual key for the live list entry at a catalog ID
// (1 through 44). Zero clears the binding. The binding is used only for
// display and is resolved on the render thread when show_keys is set and
// the entry has no explicit key label.
OPENDRIP_API int opendrip_jvm_set_hud_module_key(uint32_t module_id, uint32_t virtual_key);
// Queues a notice on the active client and copies any supplied UTF-8 text.
// A null message keeps the row and its glyph with no body text.
// A title selects the titled producer, which uses a space glyph. A nonzero
// lowercase flag or active lowercase setting folds ASCII on both strings.
OPENDRIP_API int opendrip_jvm_post_notice(const OpenDripHudNoticeEventV1* event);
// Replaces the pending phase-6 status and copies its optional UTF-8 messages.
// State 0 or 1 consumes the one-time initial notice. States 2 to 4 select
// red, yellow or accent. Other values clear on the next notification tick.
// Null disables status notices without rearming the one-time notice.
OPENDRIP_API int opendrip_jvm_set_hud_status(const OpenDripHudStatusV1* status);
// Reports the last client-generated status notice. Self status is enabled by
// default and can be disabled with OPENDRIP_SELF_STATUS=0 for fixtures.
typedef struct OpenDripJvmSelfStatusV1 {
    uint32_t size;
    uint32_t state;
    uint32_t count;
    char message[64];
} OpenDripJvmSelfStatusV1;
OPENDRIP_API int opendrip_jvm_get_self_status(OpenDripJvmSelfStatusV1* status);
// Records an external module change. The swap thread also observes enable
// changes from client settings and groups both sources on the notification tick.
OPENDRIP_API int opendrip_jvm_post_module_change(const char* name, int enabled);
OPENDRIP_API int opendrip_jvm_stop(void);

#ifdef __cplusplus
}
#endif

#endif
