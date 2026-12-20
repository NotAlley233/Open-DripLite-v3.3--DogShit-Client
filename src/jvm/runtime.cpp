#include <opendrip/jvm.h>
#include <opendrip/control.h>
#include "../control/field_snapshot.hpp"

#include "minecraft.hpp"
#include "nio_socket_source.hpp"
#include "visual/fireballs_camera.hpp"
#include "jni_objects.hpp"
#include "host_member_cache.hpp"
#include "container_input_queue.hpp"
#include "frame_stage_clock.hpp"
#include "utility/block_in_runtime.hpp"
#include "../modules/utility/block_in_notice.hpp"
#include "visual/chat_panel_clipboard.hpp"
#include "visual/chat_panel_window.hpp"
#include "performance_counter.hpp"
#include "visual/name_tags_legacy_font.hpp"
#include "scheduled_window_route.hpp"
#include "window_input_queue.hpp"
#include "settings/friends_target.hpp"
#include "world_entities.hpp"
#include "../win_filetime.hpp"

#include <GL/gl.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <type_traits>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "../modules/utility/refill_inventory_hint.hpp"
#include "../modules/visual/chat_panel_inbox.hpp"
#include "../modules/visual/hud_font_metrics.hpp"
#include "../modules/visual/hud_module_list.hpp"
#include "../modules/utility/anti_bot.hpp"
#include "../modules/utility/fast_break_fast_place.hpp"
#include "../modules/combat/sprint_reset.hpp"
#include "../modules/combat/secondary_activity.hpp"
#include "../modules/combat/backtrack.hpp"
#include "../modules/combat/lag_range.hpp"
#include "../modules/shared/native_io_query.hpp"
#include "native_write_queue.hpp"
#include "native_read_dispatch.hpp"
#include "nio_thread_filter.hpp"
#include "../modules/visual/tracers_arrows.hpp"
#include "../modules/visual/tracers.hpp"
#include "../modules/settings/options.hpp"
#include "../modules/combat/auto_clicker.hpp"
#include "../modules/combat/auto_clicker_sampling.hpp"
#include "../modules/movement/bridge_assist.hpp"
#include "../modules/visual/chams_render.hpp"
#include "../modules/utility/chest_stealer_transfer.hpp"
#include "../modules/utility/macros.hpp"
#include "../modules/utility/refill.hpp"
#include "../modules/utility/right_clicker.hpp"
#include "../modules/movement/timer.hpp"
#include "../modules/movement/sprint.hpp"
#include "../modules/movement/strafe.hpp"
#include "../modules/movement/strafe_geometry.hpp"
#include "../modules/combat/velocity.hpp"
#include "../modules/combat/hit_select.hpp"
#include "../modules/visual/target_indicator.hpp"
#include "../modules/visual/player_esp_boxes.hpp"
#include "../modules/visual/outlines.hpp"
#include "../modules/visual/name_tags_background.hpp"
#include "../modules/combat/reach_range.hpp"
#include "../modules/combat/reach_history.hpp"
#include "../modules/combat/reach_hit.hpp"
#include "../modules/combat/triggerbot.hpp"
#include "../modules/combat/aim_assist.hpp"
#include "../modules/visual/trajectories_color.hpp"
#include "../modules/visual/trajectories_replay.hpp"
#include "../render/visual/bed_plates.hpp"
#include "../render/visual/item_esp_labels_gl.hpp"
#include "../render/visual/world_glyph_batch.hpp"
#include "../render/visual/hud_overlay.hpp"
#include "../render/visual/chat_panel.hpp"
#include "../render/visual/trajectories_gl.hpp"
#include "../render/visual/target_indicator_gl.hpp"
#include "../render/gl_alpha_test.hpp"
#include "../render/gl_blur_work.hpp"
#include "../render/world_box_gl.hpp"
#include "../render/world_depth_gl.hpp"
#include "../render/world_frustum.hpp"

namespace {

using opendrip::GameVersion;
using opendrip::HudModuleListSource;
using opendrip::hud_module_catalog;
using LegacySwap = void (JNICALL*)(JNIEnv*, jclass, jobject);
using ModernInvoke = void (JNICALL*)(JNIEnv*, jclass, jlong, jlong);
using ModernClear = void (JNICALL*)(JNIEnv*, jclass, jint);
using LegacyClear = void (JNICALL*)(JNIEnv*, jclass, jint, jlong);
using LegacyTranslate = void (JNICALL*)(JNIEnv*, jclass, jfloat, jfloat, jfloat, jlong);
using LegacyRotate = void (JNICALL*)(JNIEnv*, jclass, jfloat, jfloat, jfloat, jfloat, jlong);
using LegacyCapability = void (JNICALL*)(JNIEnv*, jclass, jint, jlong);
using LegacyTexture = void (JNICALL*)(JNIEnv*, jclass, jint, jint, jlong);
using ModernTexture = void (JNICALL*)(JNIEnv*, jclass, jint, jint);

// A Java thread can already have loaded a wrapper address when its native
// method is restored. Retain the original libraries so that call can forward.
std::atomic<LegacySwap> legacy_forward;
std::atomic<ModernInvoke> modern_forward;
std::atomic<ModernClear> modern_clear_forward;
std::atomic<LegacyClear> legacy_clear_forward;
std::atomic<LegacyTranslate> legacy_translate_forward;
std::atomic<LegacyRotate> legacy_rotate_forward;
std::atomic<LegacyTranslate> legacy_scale_forward;
std::atomic<LegacyTranslate> legacy_color3_forward;
std::atomic<LegacyRotate> legacy_color4_forward;
std::atomic<LegacyCapability> legacy_enable_forward;
std::atomic<LegacyCapability> legacy_disable_forward;
std::atomic<LegacyTexture> legacy_texture_forward;
std::atomic<ModernTexture> modern_texture_forward;
std::atomic<bool> module14_requested{false};
std::atomic<bool> view_override_live{false};
jlong glfw_swap_address;

struct Binding {
    const char* class_name;
    const char* method;
    const char* signature;
};

constexpr Binding legacy{
    "Lorg/lwjgl/opengl/WindowsContextImplementation;", "nSwapBuffers", "(Ljava/nio/ByteBuffer;)V"
};
constexpr Binding modern{"Lorg/lwjgl/system/JNI;", "invokePV", "(JJ)V"};
constexpr Binding modern_clear{"Lorg/lwjgl/opengl/GL11C;", "glClear", "(I)V"};
constexpr Binding legacy_clear{"Lorg/lwjgl/opengl/GL11;", "nglClear", "(IJ)V"};
constexpr Binding legacy_translate{"Lorg/lwjgl/opengl/GL11;", "nglTranslatef", "(FFFJ)V"};
constexpr Binding legacy_rotate{"Lorg/lwjgl/opengl/GL11;", "nglRotatef", "(FFFFJ)V"};
constexpr Binding legacy_scale{"Lorg/lwjgl/opengl/GL11;", "nglScalef", "(FFFJ)V"};
constexpr Binding legacy_color3{"Lorg/lwjgl/opengl/GL11;", "nglColor3f", "(FFFJ)V"};
constexpr Binding legacy_color4{"Lorg/lwjgl/opengl/GL11;", "nglColor4f", "(FFFFJ)V"};
constexpr Binding legacy_enable{"Lorg/lwjgl/opengl/GL11;", "nglEnable", "(IJ)V"};
constexpr Binding legacy_disable{"Lorg/lwjgl/opengl/GL11;", "nglDisable", "(IJ)V"};
constexpr Binding legacy_texture{"Lorg/lwjgl/opengl/GL11;", "nglBindTexture", "(IIJ)V"};
constexpr Binding modern_texture{"Lorg/lwjgl/opengl/GL11C;", "glBindTexture", "(II)V"};
constexpr const char* client_version_label = "Deobf by NotAlley";

enum class Mode { idle, on, off, stopping };

constexpr opendrip::HudNoticeClock notice_wall_clock{[](void*) noexcept { return opendrip::windows_unix_millis(); },
                                                    nullptr};

struct PanelInput {
    bool attached = false;
    bool host_can_capture = false;
    bool host_open_allowed = false;
    bool host_chat_open = false;
    bool open_allowed = false;
    bool chat_open = false;
    bool cursor_applied = false;
    wchar_t high_surrogate = 0;
};

struct DroppedItemOptions {
    opendrip::DroppedItemConfig collection;
    int32_t box_mode, effect_mode;
    float effect_strength;
    bool allow_axe;
};

struct Module33RefillSettings {
    opendrip::Module33RefillOptions options;
    bool allow_axe;
    std::string effect_substring;
};

struct Module15TransferSettings {
    opendrip::Module15TransferOptions options;
    bool allow_axe;
    std::array<std::string, 2> titles;
};

struct BlockHighlightOptions {
    opendrip::BlockHighlightPaletteConfig palette;
    int32_t box_mode, effect_mode;
    float effect_strength;
};

struct PositionTrailOptions {
    opendrip::PositionTrailCaptureSettings capture;
    int32_t effect_mode;
    std::array<float, 3> rgb;
    bool exclude_listed;
    bool exclude_classified_players;
};

struct PlayerTagStrings {
    std::string display, health, absorption, distance;
};

struct PlayerTagFrame {
    opendrip::PlayerTagSettings settings{};
    std::vector<PlayerTagStrings> strings;
    std::vector<opendrip::PlayerTagRecord> records;
    std::optional<std::uint64_t> revision;
    bool show_health = false, show_distance = false, custom_color = false, host_font = false;
};

struct MushroomStewSettings {
    opendrip::MushroomStewOptions options;
    bool include_axe;
};

struct Module26Settings {
    opendrip::Module26Options options;
    std::string splash_effect_substring;
};

struct BacktrackSettings {
    opendrip::NativeReadGatePolicy policy;
    bool allow_axe;
};

struct Runtime {
    opendrip::Minecraft game;
    opendrip::GlBlurWork blur_work;
    opendrip::HudOverlay hud;
    opendrip::HudTextWidthCache hud_text_widths;
    opendrip::HudNoticeQueue notices;
    std::array<opendrip::HudModuleState, hud_module_catalog.size()> observed_modules{};
    std::array<bool, hud_module_catalog.size()> notified_modules{};
    opendrip::FrameStageTimers stage_timers;
    opendrip::FrameElapsedClock stage3_clock;
    bool frame_clocks_initialized = false;
    uint64_t control_session = 0;
    uint64_t control_revision = 0;
    std::array<std::optional<double>, static_cast<size_t>(opendrip::control::Field::count)> control_drafts{};
    std::shared_ptr<opendrip::HudModuleList> module_list;
    bool module_list_visible = false;
    float module_scale = 1.0f;
    opendrip::HudModuleListAppearance module_list_draft;

    opendrip::HudModuleListAppearance& module_list_appearance() noexcept {
        return module_list ? module_list->appearance() : module_list_draft;
    }

    opendrip::HudModuleListLiveInputs hud_module_inputs;
    bool misplace_enabled = false;
    bool misplace_disadvantage_mode = false;
    OpenDripJvmHudHeaderV1 hud_header_options{sizeof(OpenDripJvmHudHeaderV1), 0, 0, 0, 0};
    opendrip::HudPanel hud_panel;
    std::unique_ptr<opendrip::HudPanelInbox> hud_panel_inbox;
    uint32_t panel_hotkey = 0;
    PanelInput panel_input;
    std::optional<opendrip::HudInventoryHint> hud_inventory_hint;
    std::optional<opendrip::HudInventoryHint> module33_inventory_hint;
    bool refill_warning = true;
    std::optional<opendrip::HudRadar> hud_radar;
    int32_t stage2_gui_tick = 0;
    int32_t stage2_depth_gui_tick = 0;
    uint64_t stage2_depth_sample = 0;
    std::optional<std::array<float, 2>> world_outline_size;
    OpenDripJvmHudRadarPolicyV1 hud_radar_policy{};
    opendrip::HudRadarRosterState hud_radar_roster;
    OpenDripJvmHudPlayerExclusionsV1 player_exclusion_settings{};
    opendrip::HudPlayerExclusions player_exclusions;
    std::optional<opendrip::FireballWarning> fireball_warning;
    std::optional<opendrip::WorldViewMatrices> fireball_matrices;
    HGLRC fireball_matrix_context = nullptr;
    std::optional<opendrip::HudBedLabels> bed_labels;
    std::optional<opendrip::WorldViewMatrices> bed_label_matrices;
    HGLRC bed_label_context = nullptr;
    std::optional<DroppedItemOptions> dropped_items;
    bool item_esp_show_count = true;
    std::optional<BlockHighlightOptions> block_highlights;
    OpenDripJvmPlayerSkeletonV1 player_skeleton{};
    opendrip::PlayerSkeletonGpuColor player_skeleton_gpu_color = opendrip::PlayerSkeletonGpuColor::dynamic;
    OpenDripJvmPlayerBoxesV1 player_boxes{};
    OpenDripJvmPlayerModelV1 player_model{};
    std::optional<OpenDripJvmModule3V1> module3;
    opendrip::WorldViewMatrices player_overlay_matrices;
    HGLRC player_overlay_context = nullptr;
    std::optional<OpenDripJvmPlayerTagsV1> player_tags;
    OpenDripJvmPlayerTagEquipmentV2 player_tag_equipment{};
    std::optional<OpenDripJvmPlayerScreenOverlayV2> player_screen_overlay;
    PlayerTagFrame player_tag_frame;
    opendrip::WorldGlyphBatch world_glyph_batch;
    opendrip::WorldGlyphBatch world_glyph_build;
    std::uint64_t world_glyph_publication = 0;
    std::uint32_t player_tag_cpu_invocations = 0;
    std::optional<PositionTrailOptions> position_trail;
    OpenDripJvmPositionTrailPolicyV1 position_trail_policy{};
    bool fake_lag_bidirectional = false;
    opendrip::PositionTrailCapture position_trail_capture;
    std::optional<std::mt19937> position_trail_random;
    std::optional<BacktrackSettings> backtrack;
    opendrip::NativeReadGate native_read_gate;
    std::optional<OpenDripJvmLagRangeV1> lag_range;
    opendrip::WriteDelayState write_delay;
    // Fixture-only live NIO write plan override; -1 leaves module queries intact.
    int32_t test_write_mode = -1;
    int32_t test_write_millis = 0;
    std::mt19937 lag_range_random;
    bool native_input_allowed = false;
    int32_t phase1_gui_tick = 0;
    std::unique_ptr<opendrip::WorldBoxGl> world_box_gl;
    std::unique_ptr<opendrip::DroppedItemLabelsGl> dropped_item_labels_gl;
    std::optional<OpenDripJvmTrajectoryV1> trajectory;
    bool trajectory_override_colors = false;
    // Distant, charging and entity RGB. A missing channel follows the base line color.
    std::array<std::optional<float>, 9> trajectory_palette{};
    std::optional<opendrip::TrajectoryHeldPrediction> held_trajectory;
    int32_t trajectory_hit_id = -1;
    std::unique_ptr<opendrip::TrajectoryGl> trajectory_gl;
    std::optional<OpenDripJvmAssociatedMarkerV1> associated_marker;
    std::unique_ptr<opendrip::AssociatedMarkerGl> associated_marker_gl;
    std::array<float, 3> associated_marker_rgb{1.0f, 0.0f, 0.0f};
    bool associated_marker_override = false;
    OpenDripJvmViewOverrideV1 view_override{};
    bool freelook_enabled = false;
    std::optional<OpenDripJvmViewDistanceV1> view_distance;
    jvmtiEnv* view_override_ti = nullptr;
    std::optional<opendrip::TrackedAssociationOptions> tracked_association_options;
    std::optional<opendrip::TrackedAssociationTurnOptions> tracked_association_turn;
    bool tracked_association_turn_configured = false;
    opendrip::TrackedAssociation tracked_association;
    std::optional<opendrip::SecondaryAssociationPolicy> secondary_policy;
    opendrip::SecondaryAssociation secondary_association;
    bool secondary_window_actions = false;
    bool secondary_window_actions_configured = false;
    bool secondary_release_pending = false;
    std::optional<opendrip::BlockingAxeOptions> blocking_axe;
    std::optional<int32_t> blocking_axe_hold_duration_ms;
    std::optional<opendrip::BlockingAxeBucketOptions> blocking_axe_buckets;
    std::optional<opendrip::BlockingAxeSelectionOptions> blocking_axe_selection;
    std::optional<MushroomStewSettings> mushroom_stew;
    std::optional<opendrip::OffhandTotemOptions> offhand_totem;
    bool offhand_totem_deactivating = false;
    bool item_input_chat_open = false;
    opendrip::ScheduledWindowEvents window_events;
    opendrip::ScheduledWindowRoute window_route;
    std::optional<opendrip::Module1Options> module1_options;
    opendrip::Module1 module1{};
    int32_t module1_tick = 0;
    bool module1_seeded = false;
    std::optional<OpenDripJvmModule7V1> module7_settings;
    std::unique_ptr<opendrip::Module7Sampling> module7_sampling;
    opendrip::Module7 module7;
    int32_t module7_tick = 0;
    bool module7_deactivating = false;
    std::optional<opendrip::Module13Options> module13_options;
    opendrip::Module13 module13{};
    int32_t module13_tick = 0;
    bool module13_seeded = false;
    bool module13_deactivating = false;
    std::optional<Module15TransferSettings> module15_transfer_settings;
    std::array<std::string, 2> module15_control_titles;
    opendrip::Module15Transfer module15_transfer;
    opendrip::ContainerInputQueue module15_input;
    std::mt19937 module15_random;
    bool module15_deactivating = false;
    std::optional<Module26Settings> module26_settings;
    std::optional<std::string> module26_control_effect;
    opendrip::Module26 module26{};
    int32_t module26_tick = 0;
    bool module26_seeded = false;
    std::optional<Module33RefillSettings> module33_refill_settings;
    std::optional<std::string> module33_control_effect;
    opendrip::Module33Refill module33_refill;
    opendrip::ContainerInputQueue module33_input;
    std::mt19937 module33_random;
    bool module33_deactivating = false;
    std::optional<opendrip::Module28Options> module28_options;
    opendrip::Module28 module28;
    HWND module28_window = nullptr;
    std::optional<opendrip::Module34Options> module34_options;
    std::unique_ptr<opendrip::Module7Sampling> module34_sampling;
    opendrip::Module34 module34;
    bool module34_deactivating = false;
    std::optional<opendrip::Module37Options> module37_options;
    opendrip::Module37 module37;
    bool module37_deactivating = false;
    opendrip::Module35 module35{};
    int32_t module35_tick = 0;
    bool module35_enabled = false;
    bool module35_deactivating = false;
    std::optional<opendrip::Module36Options> module36_options;
    opendrip::Module36 module36{};
    opendrip::Module36Geometry module36_geometry{};
    int32_t module36_tick = 0;
    bool module36_seeded = false;
    bool module36_deactivating = false;
    std::optional<opendrip::Module38Options> module38_options;
    opendrip::Module38 module38{};
    int32_t module38_tick = 0;
    opendrip::SecondaryActivity secondary_activity;
    bool module38_seeded = false;
    opendrip::Module39Runtime module39;
    bool test_block_in_reason_one = false;
    std::optional<opendrip::Module44Options> module44_options;
    opendrip::Module44 module44;
    int32_t module44_tick = 0;
    bool module44_deactivating = false;
    std::optional<opendrip::FastBreakSettings> fast_break;
    std::optional<opendrip::FastPlaceSettings> fast_place;
    opendrip::InteractionDelayState interaction_delays;
    std::optional<OpenDripJvmReachRangeV1> reach_range_settings;
    opendrip::ReachRange reach_range;
    std::optional<OpenDripJvmReachHistoryV1> reach_history_settings;
    bool reach_require_chase = false;
    opendrip::ReachHistory reach_history;
    std::optional<opendrip::ReachHitPolicy> reach_hit_policy;
    opendrip::ReachHitState reach_hit_state;
    int32_t reach_range_tick = 0;

    OpenDripJvmHudSettingsV1 hud_settings{sizeof(OpenDripJvmHudSettingsV1), 0.5f, 0.8f, 0.8f, 0.8f,
                                         0, 0, 1, 0, 0, 0};
    bool hud_enabled = false;
    std::optional<bool> hud_drop_shadow;
    std::optional<bool> legacy_fixed_alpha;
    bool hud_watermark = true;
    bool self_status_enabled = true;
    bool status_host_owned = false;
    uint32_t self_status_state = 0;
    uint32_t self_status_count = 0;
    std::string self_status_message;
    std::string pending_debug;
    bool test_position_trail_nearby = false;
    bool hud_visible() const noexcept { return hud_enabled || hud_watermark; }
    bool player_esp_enabled() const noexcept {
        return player_skeleton.enabled || player_boxes.enabled || player_screen_overlay.has_value();
    }
    // The phase-14 publication at 0xac0d2 precedes the individual draw gates.
    // Even a screen-only subscriber prepares the shared player mesh and eye history.
    bool uses_player_records() const noexcept {
        return player_esp_enabled() || player_model.enabled || player_tags || module3;
    }
    void set_hud_enabled(bool enabled) noexcept {
        hud_enabled = enabled;
        hud_watermark = false;
        if (!hud_panel.enabled(hud_enabled)) {
            hud_panel.unread.panel_open = 0;
        }
    }
    Mode mode = Mode::idle;
    GameVersion version = GameVersion::legacy;
    jclass native_class = nullptr;
    std::unique_ptr<opendrip::JvmtiNioSocketSource> nio_source;
    jclass clear_native_class = nullptr;
    jclass texture_native_class = nullptr;
    bool view_translate_installed = false;
    bool view_rotate_installed = false;
    bool module14_enabled = false;
    std::optional<OpenDripJvmModule14V1> module14_settings;
    opendrip::Module14Render module14;
    HGLRC module14_context = nullptr;
    bool module14_scale_installed = false;
    bool module14_color3_installed = false;
    bool module14_color4_installed = false;
    bool module14_enable_installed = false;
    bool module14_disable_installed = false;

    opendrip::FireballWarning* active_fireball_warning() noexcept {
        return fireball_warning && fireball_warning->settings.enabled ? &*fireball_warning : nullptr;
    }

    opendrip::HudInventoryHint* active_inventory_hint() noexcept {
        if (hud_inventory_hint) return &*hud_inventory_hint;
        if (module33_refill_settings && module33_inventory_hint) return &*module33_inventory_hint;
        return nullptr;
    }

    opendrip::HudHeader hud_header() const noexcept {
        if (!hud_enabled && hud_watermark) {
            return {true, "Drip Lite DOGSHIT Client Cracked", client_version_label};
        }
        opendrip::HudHeader header{hud_header_options.show_badge != 0};
        if (hud_header_options.show_title) {
            header.title = hud_header_options.lowercase ? "drip lite dogshit client cracked" : "Drip Lite DOGSHIT Client Cracked";
            if (hud_header_options.show_version) {
                header.version = client_version_label;
            }
        }
        return header;
    }

    const OpenDripJvmTrajectoryV1* active_trajectory() const noexcept {
        return trajectory && trajectory->enabled ? &*trajectory : nullptr;
    }

    bool blocking_axe_enabled() const noexcept {
        return blocking_axe || blocking_axe_hold_duration_ms || blocking_axe_buckets || blocking_axe_selection;
    }
};

std::mutex runtime_mutex;
Runtime runtime;
opendrip::WindowInputQueue deferred_window_input;
opendrip::HostMemberCache frame_members;
uint64_t control_next_session = 0;
uint64_t next_hud_depth_sample = 0;
thread_local bool in_runtime_callback = false;
thread_local HGLRC last_swap_context = nullptr;
thread_local bool saw_world_depth_clear = false;
thread_local uint64_t hud_depth_sample = 0;
thread_local bool saw_phase1_texture = false;
thread_local bool phase1_advanced = false;
thread_local bool view_pass_active = false;
thread_local jmethodID replay_camera_method = nullptr;

class RuntimeCallback {
public:
    RuntimeCallback() : previous_(std::exchange(in_runtime_callback, true)) {}
    ~RuntimeCallback() { in_runtime_callback = previous_; }

private:
    bool previous_;
};

class HostSampleScope {
public:
    explicit HostSampleScope(JNIEnv* env) : env_(env), crosshair_(env) {
        runtime.game.clear_host_samples(env_);
    }
    ~HostSampleScope() { runtime.game.clear_host_samples(env_); }

private:
    opendrip::HostMemberScope members_{frame_members};
    JNIEnv* env_;
    opendrip::CrosshairSampleScope crosshair_;
};

bool panel_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
bool view_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
bool trail_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
bool item_input_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
void JNICALL modern_world_clear(JNIEnv* env, jclass type, jint mask);
void JNICALL legacy_world_clear(JNIEnv* env, jclass type, jint mask, jlong function);
void JNICALL legacy_view_translate(JNIEnv* env, jclass type, jfloat x, jfloat y, jfloat z, jlong function);
void JNICALL legacy_view_rotate(JNIEnv* env, jclass type, jfloat angle, jfloat x, jfloat y, jfloat z, jlong function);
void legacy_setup_tracer_camera(JNIEnv* env, jobject renderer, jmethodID setup_camera, jfloat partial);
void JNICALL legacy_model_scale(JNIEnv* env, jclass type, jfloat x, jfloat y, jfloat z, jlong function);
void JNICALL legacy_model_color3(JNIEnv* env, jclass type, jfloat r, jfloat g, jfloat b, jlong function);
void JNICALL legacy_model_color4(JNIEnv* env, jclass type, jfloat r, jfloat g, jfloat b, jfloat a, jlong function);
void JNICALL legacy_model_enable(JNIEnv* env, jclass type, jint capability, jlong function);
void JNICALL legacy_model_disable(JNIEnv* env, jclass type, jint capability, jlong function);
void JNICALL legacy_world_texture(JNIEnv* env, jclass type, jint target, jint texture, jlong function);
void JNICALL modern_world_texture(JNIEnv* env, jclass type, jint target, jint texture);
opendrip::PanelWindow panel_window(panel_message);
opendrip::PanelWindow view_window(view_message);
opendrip::PanelWindow trail_window(trail_message);
opendrip::PanelWindow item_input_window(item_input_message);

template<typename Function>
Function function_pointer(FARPROC address) {
    Function result;
    static_assert(sizeof(result) == sizeof(address));
    std::memcpy(&result, &address, sizeof(result));
    return result;
}

class Module {
public:
    explicit Module(const wchar_t* name) {
        GetModuleHandleExW(0, name, &module_);
    }

    ~Module() {
        if (module_) {
            FreeLibrary(module_);
        }
    }

    FARPROC find(const char* name) const {
        return module_ ? GetProcAddress(module_, name) : nullptr;
    }

    void retain() { module_ = nullptr; }

private:
    HMODULE module_ = nullptr;
};

bool prepare_forward(GameVersion version) {
    if (version == GameVersion::legacy) {
        if (legacy_forward.load()) {
            return true;
        }
        Module lwjgl(L"lwjgl64.dll");
        const auto swap = lwjgl.find("Java_org_lwjgl_opengl_WindowsContextImplementation_nSwapBuffers");
        if (!swap) {
            return false;
        }
        lwjgl.retain();
        legacy_forward.store(function_pointer<LegacySwap>(swap));
        return true;
    }

    if (modern_forward.load()) {
        return true;
    }
    Module lwjgl(L"lwjgl.dll");
    Module glfw(L"glfw.dll");
    const auto invoke = lwjgl.find("Java_org_lwjgl_system_JNI_invokePV__JJ");
    const auto swap = glfw.find("glfwSwapBuffers");
    if (!invoke || !swap) {
        return false;
    }
    glfw_swap_address = reinterpret_cast<jlong>(swap);
    glfw.retain();
    lwjgl.retain();
    modern_forward.store(function_pointer<ModernInvoke>(invoke));
    return true;
}

bool register_method(JNIEnv* env, jclass type, const Binding& binding, void* address) {
    const JNINativeMethod method{
        const_cast<char*>(binding.method), const_cast<char*>(binding.signature), address
    };
    const jint result = env->RegisterNatives(type, &method, 1);
    return !opendrip::clear_jni_error(env) && result == JNI_OK;
}

bool retain_callback_module() {
    HMODULE retained = nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&opendrip_jvm_start), &retained) != FALSE;
}

bool has_native_method(JNIEnv* env, jvmtiEnv* ti, jclass type, const Binding& binding) {
    const auto method = type ? opendrip::host_get_static_method_id(env, type, binding.method, binding.signature) : nullptr;
    constexpr jint native_modifier = 0x0100;
    jint modifiers = 0;
    return !opendrip::clear_jni_error(env) && method &&
           ti->GetMethodModifiers(method, &modifiers) == JVMTI_ERROR_NONE && (modifiers & native_modifier);
}

void install_world_clear(JNIEnv* env, jvmtiEnv* ti, const opendrip::LoadedClasses& classes, GameVersion version) {
    const bool old = version == GameVersion::legacy;
    const auto& binding = old ? legacy_clear : modern_clear;
    const auto type = classes.find(binding.class_name);
    if (!has_native_method(env, ti, type, binding)) {
        return;
    }
    if (old && !legacy_clear_forward.load()) {
        Module lwjgl(L"lwjgl64.dll");
        const auto clear = lwjgl.find("Java_org_lwjgl_opengl_GL11_nglClear");
        if (!clear) {
            return;
        }
        lwjgl.retain();
        legacy_clear_forward.store(function_pointer<LegacyClear>(clear));
    } else if (!old && !modern_clear_forward.load()) {
        Module lwjgl(L"lwjgl_opengl.dll");
        const auto clear = lwjgl.find("Java_org_lwjgl_opengl_GL11C_glClear");
        if (!clear) {
            return;
        }
        lwjgl.retain();
        modern_clear_forward.store(function_pointer<ModernClear>(clear));
    }
    const auto ref = static_cast<jclass>(env->NewGlobalRef(type));
    const auto wrapper = old ? reinterpret_cast<void*>(&legacy_world_clear) : reinterpret_cast<void*>(&modern_world_clear);
    if (!opendrip::clear_jni_error(env) && ref &&
        register_method(env, ref, binding, wrapper)) {
        runtime.clear_native_class = ref;
    } else {
        env->DeleteGlobalRef(ref);
    }
}

bool restore_world_clear(JNIEnv* env) {
    if (!runtime.clear_native_class) {
        return true;
    }
    const bool old = runtime.version == GameVersion::legacy;
    const auto forward = old ? reinterpret_cast<void*>(legacy_clear_forward.load())
                             : reinterpret_cast<void*>(modern_clear_forward.load());
    if (!register_method(env, runtime.clear_native_class, old ? legacy_clear : modern_clear, forward)) {
        return false;
    }
    env->DeleteGlobalRef(runtime.clear_native_class);
    runtime.clear_native_class = nullptr;
    return true;
}

template<typename Function>
bool install_legacy_gl_method(JNIEnv* env, jvmtiEnv* ti, const Binding& binding, const char* export_name,
                              std::atomic<Function>& forward, Function wrapper) {
    const auto type = runtime.clear_native_class;
    if (!has_native_method(env, ti, type, binding)) {
        return false;
    }
    if (!forward.load()) {
        Module lwjgl(L"lwjgl64.dll");
        const auto original = lwjgl.find(export_name);
        if (!original) {
            return false;
        }
        lwjgl.retain();
        forward.store(function_pointer<Function>(original));
    }
    return register_method(env, type, binding, reinterpret_cast<void*>(wrapper));
}

bool restore_legacy_gl_method(JNIEnv* env, bool& installed, const Binding& binding, void* original) {
    if (installed) {
        if (!register_method(env, runtime.clear_native_class, binding, original)) {
            return false;
        }
        installed = false;
    }
    return true;
}

bool restore_view_transform(JNIEnv* env) {
    return restore_legacy_gl_method(env, runtime.view_rotate_installed, legacy_rotate,
                                   reinterpret_cast<void*>(legacy_rotate_forward.load())) &&
           restore_legacy_gl_method(env, runtime.view_translate_installed, legacy_translate,
                                   reinterpret_cast<void*>(legacy_translate_forward.load()));
}

void install_module14_methods(JNIEnv* env, jvmtiEnv* ti) {
    runtime.module14_scale_installed = install_legacy_gl_method(env, ti, legacy_scale,
        "Java_org_lwjgl_opengl_GL11_nglScalef", legacy_scale_forward, &legacy_model_scale);
    runtime.module14_color3_installed = install_legacy_gl_method(env, ti, legacy_color3,
        "Java_org_lwjgl_opengl_GL11_nglColor3f", legacy_color3_forward, &legacy_model_color3);
    runtime.module14_color4_installed = install_legacy_gl_method(env, ti, legacy_color4,
        "Java_org_lwjgl_opengl_GL11_nglColor4f", legacy_color4_forward, &legacy_model_color4);
    runtime.module14_enable_installed = install_legacy_gl_method(env, ti, legacy_enable,
        "Java_org_lwjgl_opengl_GL11_nglEnable", legacy_enable_forward, &legacy_model_enable);
    runtime.module14_disable_installed = install_legacy_gl_method(env, ti, legacy_disable,
        "Java_org_lwjgl_opengl_GL11_nglDisable", legacy_disable_forward, &legacy_model_disable);
}

bool restore_module14_methods(JNIEnv* env) {
    return restore_legacy_gl_method(env, runtime.module14_scale_installed, legacy_scale,
                                   reinterpret_cast<void*>(legacy_scale_forward.load())) &&
           restore_legacy_gl_method(env, runtime.module14_color3_installed, legacy_color3,
                                   reinterpret_cast<void*>(legacy_color3_forward.load())) &&
           restore_legacy_gl_method(env, runtime.module14_color4_installed, legacy_color4,
                                   reinterpret_cast<void*>(legacy_color4_forward.load())) &&
           restore_legacy_gl_method(env, runtime.module14_enable_installed, legacy_enable,
                                   reinterpret_cast<void*>(legacy_enable_forward.load())) &&
           restore_legacy_gl_method(env, runtime.module14_disable_installed, legacy_disable,
                                   reinterpret_cast<void*>(legacy_disable_forward.load()));
}

void install_world_texture(JNIEnv* env, jvmtiEnv* ti, const opendrip::LoadedClasses& classes, GameVersion version) {
    const bool old = version == GameVersion::legacy;
    const auto& binding = old ? legacy_texture : modern_texture;
    const auto type = classes.find(binding.class_name);
    if (!has_native_method(env, ti, type, binding)) {
        return;
    }
    if (old && !legacy_texture_forward.load()) {
        Module lwjgl(L"lwjgl64.dll");
        const auto texture = lwjgl.find("Java_org_lwjgl_opengl_GL11_nglBindTexture");
        if (!texture) {
            return;
        }
        lwjgl.retain();
        legacy_texture_forward.store(function_pointer<LegacyTexture>(texture));
    } else if (!old && !modern_texture_forward.load()) {
        Module lwjgl(L"lwjgl_opengl.dll");
        const auto texture = lwjgl.find("Java_org_lwjgl_opengl_GL11C_glBindTexture");
        if (!texture) {
            return;
        }
        lwjgl.retain();
        modern_texture_forward.store(function_pointer<ModernTexture>(texture));
    }
    const auto ref = static_cast<jclass>(env->NewGlobalRef(type));
    const auto wrapper = old ? reinterpret_cast<void*>(&legacy_world_texture)
                             : reinterpret_cast<void*>(&modern_world_texture);
    if (!opendrip::clear_jni_error(env) && ref && register_method(env, ref, binding, wrapper)) {
        runtime.texture_native_class = ref;
    } else {
        env->DeleteGlobalRef(ref);
    }
}

bool restore_world_texture(JNIEnv* env) {
    if (!runtime.texture_native_class) {
        return true;
    }
    const bool old = runtime.version == GameVersion::legacy;
    const auto forward = old ? reinterpret_cast<void*>(legacy_texture_forward.load())
                             : reinterpret_cast<void*>(modern_texture_forward.load());
    if (!register_method(env, runtime.texture_native_class, old ? legacy_texture : modern_texture, forward)) {
        return false;
    }
    env->DeleteGlobalRef(runtime.texture_native_class);
    runtime.texture_native_class = nullptr;
    return true;
}

uint64_t frame_clock_ns() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count());
}

double frame_clock_seconds() noexcept {
    return static_cast<double>(frame_clock_ns()) / 1'000'000'000.0;
}

void collect_module_changes(uint64_t now_ms) noexcept {
    struct Module {
        size_t ordinal;
        bool enabled;
    };
    // The main frame refreshes module flags in original catalog order, even with the HUD off.
    const Module modules[]{
        {1, runtime.module1_options.has_value()},
        {2, runtime.secondary_policy.has_value()},
        {3, runtime.module3.has_value()},
        {4, runtime.hud_panel.enabled_override.value_or(false)},
        {5, runtime.tracked_association_options.has_value()},
        {6, runtime.player_exclusion_settings.enabled != 0},
        {7, runtime.module7_settings.has_value()},
        {8, runtime.blocking_axe_enabled()},
        {9, runtime.mushroom_stew.has_value()},
        {10, runtime.offhand_totem.has_value()},
        {11, runtime.backtrack.has_value()},
        {12, runtime.block_highlights.has_value()},
        {13, runtime.module13_options.has_value()},
        {14, runtime.module14_enabled},
        {15, runtime.module15_transfer_settings.has_value()},
        {16, runtime.position_trail.has_value()},
        {17, runtime.lag_range.has_value()},
        {18, runtime.fast_break.has_value()},
        {19, runtime.fast_place.has_value()},
        {20, runtime.active_fireball_warning() != nullptr},
        {21, runtime.freelook_enabled},
        {22, runtime.hud_radar_roster.settings.middle_button != 0},
        {23, runtime.dropped_items.has_value()},
        {24, runtime.player_model.enabled != 0},
        {25, runtime.hud_enabled},
        {26, runtime.module26_settings.has_value()},
        {27, runtime.misplace_enabled},
        {29, runtime.player_tags.has_value()},
        {31, runtime.player_esp_enabled()},
        {32, runtime.reach_range_settings.has_value()},
        {33, runtime.module33_refill_settings.has_value()},
        {34, runtime.module34_options.has_value()},
        {35, runtime.module35_enabled},
        {36, runtime.module36_options.has_value()},
        {37, runtime.module37_options.has_value()},
        {38, runtime.module38_options.has_value()},
        {39, runtime.module39.enabled()},
        {40, runtime.hud_radar && runtime.hud_radar->settings.enabled},
        {41, runtime.bed_labels && runtime.bed_labels->enabled},
        {42, runtime.active_trajectory() != nullptr},
        {44, runtime.module44_options.has_value()},
    };
    for (const auto& module : modules) {
        const size_t index = module.ordinal - 1;
        auto& state = runtime.observed_modules[index];
        if (state.observe(module.enabled, now_ms) && runtime.module_list) {
            runtime.module_list->update_live_row(index, state, now_ms);
        }
        auto& previous = runtime.notified_modules[index];
        if (previous == module.enabled) {
            continue;
        }
        try {
            runtime.notices.collect_module_change(hud_module_catalog[index].name, module.enabled,
                                                  runtime.hud_settings.lowercase_notices != 0);
            previous = module.enabled;
        } catch (const std::bad_alloc&) {
        } catch (const std::length_error&) {
        }
    }
}

void update_player_esp_box_suffix() {
    if (runtime.player_boxes.enabled) {
        runtime.hud_module_inputs.player_esp_world_box = true;
    } else if (runtime.player_screen_overlay && runtime.player_screen_overlay->show_box) {
        runtime.hud_module_inputs.player_esp_world_box = false;
    }
}

void update_notices() {
    if (runtime.hud_enabled) {
        try {
            runtime.notices.flush_pending(notice_wall_clock, runtime.hud_settings.lowercase_notices != 0);
        } catch (const std::bad_alloc&) {
            // Keep pending changes for the next tick if queuing fails.
        } catch (const std::length_error&) {
        }
        runtime.notices.prune(notice_wall_clock);
    }
}

void consume_hud_panel_inbox() {
    auto* inbox = runtime.hud_panel_inbox.get();
    if (!inbox || !inbox->ready) {
        return;
    }
    auto& panel = runtime.hud_panel;
    try {
        while (const auto* slot = inbox->front()) {
            if (panel.inbox_list_available.value_or(false)) {
                switch (slot->tag()) {
                    case opendrip::HudPanelSlotTag::record:
                        panel.records.post(slot->record());
                        break;
                    case opendrip::HudPanelSlotTag::clear:
                        panel.records.clear();
                        break;
                    case opendrip::HudPanelSlotTag::border:
                        panel.border_state = slot->border_state();
                        break;
                    case opendrip::HudPanelSlotTag::count:
                        panel.status.count = slot->count();
                        panel.status.available = 1;
                        break;
                    default:
                        break;
                }
            }
            inbox->pop();
        }
    } catch (const std::bad_alloc&) {
        // Retain the uncommitted head for the next phase.
    } catch (const std::length_error&) {
    }
}

void open_panel(opendrip::HudPanel& panel) {
    panel.unread.panel_open = 1;
    panel.scroll_offset = 0.0f;
    panel.clear_drafts();
    runtime.panel_input.cursor_applied = false;
    runtime.panel_input.high_surrogate = 0;
}

void dismiss_panel(opendrip::HudPanel& panel) {
    if (panel.unread.panel_open) {
        panel.unread.panel_open = 0;
        if (panel.has_list()) {
            panel.display_records().mark_all_read();
        }
        runtime.panel_input.cursor_applied = false;
    }
}

void scroll_panel(opendrip::HudPanel& panel, int32_t wheel_delta) {
    panel.scroll_offset = std::clamp(panel.scroll_offset + static_cast<float>(wheel_delta), 0.0f, panel.scroll_limit);
}

int edit_panel(opendrip::HudPanel& panel, uint32_t key, bool shift, bool control) {
    auto& composer = panel.composer();
    if (key == VK_ESCAPE) {
        dismiss_panel(panel);
    } else if (key == VK_RETURN) {
        const bool check_width = panel.byte_input || panel.outbox.native_mode;
        const opendrip::HudTextWidthCache::Scope font_widths(runtime.hud_text_widths);
        if (!panel.has_list() ||
            (check_width && !(opendrip::hud_panel_text_width(composer.draft(), panel.body_text_size()) > 0.0f))) {
            if (check_width) {
                composer.collapse_selection();
            }
            return OPENDRIP_OK;
        }
        if (panel.uses_local_messages()) {
            composer.submit_local(panel.local_records);
        } else if (composer.submit(panel.outbox) == opendrip::HudPanelSubmitResult::full) {
            return OPENDRIP_BUSY;
        }
    } else {
        composer.edit(key, shift, control);
    }
    return OPENDRIP_OK;
}

bool stop_panel_input(JNIEnv* env) {
    auto& input = runtime.panel_input;
    const auto window = panel_window.window();
    if (!panel_window.detach()) {
        return false;
    }
    if (input.attached) {
        runtime.hud_panel.unread.panel_open = 0;
        if (window && GetForegroundWindow() == window) {
            const auto host = runtime.game.panel_host_state(env);
            if (host && !host->screen_open) {
                runtime.game.set_panel_cursor(env, runtime.version, true);
            }
        }
        input = {};
    }
    return true;
}

void refresh_panel_input_host(const std::optional<opendrip::PanelHostState>& host, bool foreground) {
    auto& input = runtime.panel_input;
    input.host_can_capture = host && !host->screen_open && foreground;
    input.host_open_allowed = input.host_can_capture && !runtime.hud_panel.unread.panel_open;
    input.host_chat_open = host && host->chat_open;
}

void update_panel_window(JNIEnv* env, HWND window) {
    if (!runtime.hud_panel.enabled(runtime.hud_enabled) || !runtime.panel_hotkey) {
        stop_panel_input(env);
        return;
    }
    auto& input = runtime.panel_input;
    input.open_allowed = false;
    if (!window) {
        return;
    }
    if (panel_window.window() != window && !stop_panel_input(env)) {
        return;
    }
    if (!panel_window.attach(window)) {
        return;
    }
    if (!input.attached) {
        input.attached = true;
        refresh_panel_input_host(runtime.game.panel_host_state(env), GetForegroundWindow() == window);
    }
    input.open_allowed = input.host_open_allowed && !runtime.hud_panel.unread.panel_open;
    input.chat_open = input.host_chat_open;
    if (input.chat_open) {
        input.high_surrogate = 0;
    }
}

bool panel_input_active(HWND window) {
    return runtime.panel_input.attached && window && panel_window.window() == window &&
           runtime.panel_hotkey && runtime.hud_panel.enabled(runtime.hud_enabled);
}

void apply_panel_cursor(JNIEnv* env) {
    auto& input = runtime.panel_input;
    if (input.cursor_applied) {
        return;
    }
    input.cursor_applied = true;
    const bool open = runtime.hud_panel.unread.panel_open != 0;
    if (open || input.host_can_capture) {
        runtime.game.set_panel_cursor(env, runtime.version, !open);
    }
}

void advance_panel_phase2(JNIEnv* env, HWND window) {
    if (!panel_input_active(window)) {
        return;
    }
    const auto host = runtime.game.panel_host_state(env, true);
    const bool foreground = GetForegroundWindow() == window;
    refresh_panel_input_host(host, foreground);
    if (!host || !host->phase_ready) {
        return;
    }
    auto& panel = runtime.hud_panel;
    if (host->screen_open) {
        panel.unread.panel_open = 0;
    }
    apply_panel_cursor(env);
}

HWND world_window() {
    const auto dc = wglGetCurrentDC();
    return dc ? WindowFromDC(dc) : nullptr;
}

bool world_window_is_foreground() {
    const auto window = world_window();
    return window && GetForegroundWindow() == window;
}

bool window_allows_input() {
    return !runtime.hud_panel.unread.panel_open && world_window_is_foreground();
}

bool native_input_allowed(JNIEnv* env) {
    // Fixtures without a foreground window can still exercise the delayed-write
    // route. Normal injection never sets this variable.
    static const bool fixture_override = [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"OPENDRIP_TEST_INPUT_ALLOWED", value, 2) == 1 && value[0] == L'1';
    }();
    return fixture_override || (window_allows_input() && runtime.game.input_screen_closed(env));
}

void publish_self_status(uint32_t state, std::string_view message) {
    if (!runtime.self_status_enabled || runtime.status_host_owned || state > 4) {
        return;
    }
    try {
        std::string text(message);
        OpenDripHudStatusV1 status{sizeof(status), state, nullptr, nullptr, nullptr, nullptr};
        switch (state) {
        case 0:
        case 1:
            status.initial_message = text.c_str();
            break;
        case 2:
            status.red_message = text.c_str();
            break;
        case 3:
            status.yellow_message = text.c_str();
            break;
        case 4:
            status.accent_message = text.c_str();
            break;
        }
        runtime.notices.set_status(&status);
        runtime.self_status_state = state;
        runtime.self_status_count += 1;
        runtime.self_status_message = std::move(text);
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

opendrip::Module28Buttons module28_buttons(HWND window) {
    return {window,
        [](void* context, bool pressed) { return opendrip::post_right_button(static_cast<HWND>(context), pressed); },
        [](void*) { return GetAsyncKeyState(VK_RBUTTON) < 0; },
    };
}

void reset_module28() {
    runtime.module28.stop(module28_buttons(runtime.module28_window));
    runtime.module28_window = nullptr;
}

HWND requested_view_window() {
    const auto key = runtime.view_override.virtual_key;
    if (!runtime.freelook_enabled || !key || runtime.hud_panel.unread.panel_open) {
        return nullptr;
    }
    const auto window = world_window();
    return window && GetForegroundWindow() == window && GetAsyncKeyState(static_cast<int>(key)) < 0
        ? window : nullptr;
}

void publish_view_state() {
    view_pass_active = runtime.game.view_override_rendering();
    view_override_live.store(runtime.game.view_override_active(), std::memory_order_relaxed);
}

void update_view_override(JNIEnv* env) {
    if (!runtime.view_override_ti) {
        return;
    }
    const bool configured = runtime.freelook_enabled && runtime.view_override.virtual_key != 0;
    // Hotkey polling is frame driven. No mouse events can be consumed before activation.
    const auto window = requested_view_window();
    if (view_window.window() != window && view_window.detach() && window) {
        view_window.attach(window);
    }
    runtime.game.update_view_override(env, window && view_window.window() == window, configured);
    publish_view_state();
}

struct WindowKey {
    int32_t key;
    bool was_down;
    bool pressed;
};

std::optional<WindowKey> read_window_key(UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    bool pressed = false, was_down = false;
    int32_t key;
    const auto flags = static_cast<uintptr_t>(lparam);
    if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN || message == WM_KEYUP || message == WM_SYSKEYUP) {
        pressed = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        was_down = (flags & (uintptr_t{1} << 30)) != 0;
        if (wparam > 255) {
            return std::nullopt;
        }
        key = static_cast<int32_t>(wparam);
        const bool extended = (flags & (uintptr_t{1} << 24)) != 0;
        if (key == VK_SHIFT) {
            key = GetKeyState(VK_RSHIFT) < 0 ? VK_RSHIFT : VK_LSHIFT;
        } else if (key == VK_CONTROL) {
            key = extended ? VK_RCONTROL : VK_LCONTROL;
        } else if (key == VK_MENU) {
            key = extended ? VK_RMENU : VK_LMENU;
        }
    } else if (message >= WM_LBUTTONDOWN && message <= WM_MBUTTONDBLCLK) {
        constexpr std::array buttons{VK_LBUTTON, VK_RBUTTON, VK_MBUTTON};
        const auto index = message - WM_LBUTTONDOWN;
        key = buttons[index / 3];
        pressed = index % 3 == 0;
    } else if (message >= WM_XBUTTONDOWN && message <= WM_XBUTTONDBLCLK) {
        key = VK_MBUTTON + HIWORD(wparam);
        pressed = message == WM_XBUTTONDOWN;
    } else {
        return std::nullopt;
    }
    return WindowKey{key, was_down, pressed};
}

bool trail_message_locked(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    const auto key = read_window_key(message, wparam, lparam);
    if (!key) {
        return false;
    }
    if (runtime.position_trail && runtime.mode != Mode::stopping &&
        trail_window.window() == window && !runtime.hud_panel.unread.panel_open) {
        runtime.position_trail_capture.handle_key(runtime.position_trail->capture, key->key, key->was_down, key->pressed);
    }
    return false;
}

bool trail_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    if (in_runtime_callback || !read_window_key(message, wparam, lparam)) {
        return false;
    }
    std::unique_lock lock(runtime_mutex, std::try_to_lock);
    if (!lock) {
        deferred_window_input.push({opendrip::WindowInputHandler::trail, window, message, wparam, lparam});
        return false;
    }
    return trail_message_locked(window, message, wparam, lparam);
}

bool item_input_message_locked(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    const auto key = read_window_key(message, wparam, lparam);
    if ((!key && message != WM_MOUSEMOVE) || runtime.mode == Mode::stopping ||
        item_input_window.window() != window) {
        return false;
    }
    if (runtime.window_route.window() == window &&
        runtime.window_route.suppress_modal_message(message, key ? key->key : 0)) {
        return true;
    }
    if (!key) {
        return false;
    }
    const bool keyboard_down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    if (keyboard_down && key->was_down && !runtime.hud_panel.unread.panel_open &&
        runtime.window_route.window() == window &&
        runtime.window_route.suppress_key_repeat(key->key)) {
        return true;
    }
    if (key->key == VK_LBUTTON && runtime.blocking_axe_enabled() && !runtime.item_input_chat_open) {
        runtime.game.latch_blocking_axe_attack(key->pressed);
    }
    if (runtime.hud_panel.unread.panel_open) {
        return false;
    }
    const bool stew_handled = runtime.mushroom_stew &&
        runtime.game.mushroom_stew_key(runtime.mushroom_stew->options, key->key, key->was_down, key->pressed);
    if (runtime.module15_transfer_settings) {
        runtime.module15_transfer.key_event(key->key, key->pressed);
    }
    if (runtime.module33_refill_settings && !runtime.item_input_chat_open && key->key > 0) {
        runtime.module33_refill.key_event(runtime.module33_refill_settings->options, key->key, key->pressed);
    }
    const bool item_handled = runtime.module26_settings && !runtime.item_input_chat_open && key->key > 0 &&
        runtime.module26.key(runtime.module26_settings->options, key->key, key->was_down, key->pressed);
    const bool module39_handled = !stew_handled && runtime.module39.key(key->key, key->was_down, key->pressed);
    const bool module44_handled = runtime.module44_options && runtime.module44.key(key->key, key->pressed);
    return stew_handled || (item_handled && (message & 1u) != 0) || module39_handled || module44_handled;
}

bool item_input_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    if (in_runtime_callback) {
        return false;
    }
    const auto key = read_window_key(message, wparam, lparam);
    if (!key && message != WM_MOUSEMOVE) {
        return false;
    }
    std::unique_lock lock(runtime_mutex, std::try_to_lock);
    if (!lock) {
        deferred_window_input.push({opendrip::WindowInputHandler::item, window, message, wparam, lparam});
        return false;
    }
    return item_input_message_locked(window, message, wparam, lparam);
}

void sample_input_phase(JNIEnv* env, GameVersion version, opendrip::Module39Stage stage, double elapsed = 0.0,
                        bool run_stage = true, std::optional<int32_t> phase_one_tick = std::nullopt) {
    const auto window = world_window();
    const bool allowed = window && GetForegroundWindow() == window && !runtime.hud_panel.unread.panel_open;
    try {
        runtime.game.sample_input_phase(env, version, runtime.module39, stage, allowed, elapsed,
                                        {reinterpret_cast<uintptr_t>(window), false}, run_stage, false,
                                        &runtime.window_events, &runtime.window_route, phase_one_tick);
    } catch (const std::bad_alloc&) {
        runtime.module39.request_reset();
    } catch (const std::length_error&) {
        runtime.module39.request_reset();
    }
    if (runtime.test_block_in_reason_one) {
        runtime.test_block_in_reason_one = false;
        runtime.module39.force_reason_one_for_test();
    }
    if (const auto request = runtime.module39.take_notice()) {
        if (request->body == opendrip::Module39NoticeBody::reason_one) {
            publish_self_status(2, "Not enough blocks");
        }
        if (const auto notice = request->hud_event(runtime.hud_settings.lowercase_notices != 0)) {
            try {
                runtime.notices.push(*notice, notice_wall_clock);
            } catch (const std::bad_alloc&) {
            } catch (const std::length_error&) {
            }
        }
    }
}

void sample_module13(JNIEnv* env, GameVersion version, const opendrip::Module13Options* options) {
    const bool allowed = !runtime.hud_panel.unread.panel_open && world_window_is_foreground();
    try {
        runtime.game.sample_module13(env, version, options, runtime.module13, allowed, runtime.window_route);
        return;
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    if (runtime.window_route.clear_sneak(true)) {
        runtime.module13.window_press_released();
    }
}

void reset_module26() noexcept {
    opendrip::Module26Host host{};
    host.context = &runtime.window_route;
    host.post_right = [](void* context, bool pressed) {
        const auto& route = *static_cast<opendrip::ScheduledWindowRoute*>(context);
        return opendrip::post_right_button(route.window(), pressed);
    };
    runtime.module26.reset(host);
}

void cancel_secondary_window_actions() noexcept {
    runtime.window_events.cancel(opendrip::WindowEventOwner::secondary_association);
    runtime.secondary_release_pending = true;
}

void sample_module35(JNIEnv* env, GameVersion version, bool input_allowed, bool deactivating,
                     std::optional<bool>* frame_sprinting = nullptr) {
    try {
        runtime.game.sample_module35(env, version, runtime.module35, input_allowed, deactivating, frame_sprinting);
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

void sample_module36(JNIEnv* env, GameVersion version, bool deactivating) {
    const auto options = runtime.module36_options.value_or(opendrip::Module36Options{});
    const bool allowed = !runtime.hud_panel.unread.panel_open && world_window_is_foreground();
    const auto* exclusions = options.exclude_classified_players && runtime.player_exclusion_settings.enabled
        ? &runtime.player_exclusions : nullptr;
    try {
        runtime.game.sample_module36(env, version, options, runtime.module36, runtime.module36_geometry,
            runtime.hud_radar_policy, runtime.hud_radar_roster, exclusions, allowed, deactivating,
            runtime.secondary_policy.has_value(), runtime.secondary_activity.published(), runtime.window_events,
            runtime.window_route);
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

void sample_offhand_totem(JNIEnv* env, const opendrip::OffhandTotemOptions* options) {
    const bool allowed = !runtime.hud_panel.unread.panel_open && world_window_is_foreground();
    try {
        runtime.game.sample_offhand_totem(env, options, allowed, runtime.module39.scheduled_bindings());
    } catch (const std::bad_alloc&) {
        runtime.game.reset_offhand_totem();
    } catch (const std::length_error&) {
        runtime.game.reset_offhand_totem();
    }
}

void update_input_phases(JNIEnv* env, GameVersion version, opendrip::FrameStageSample phase4) {
    const bool capture_blocking_axe = runtime.blocking_axe_enabled();
    const bool capture_items = runtime.module26_settings.has_value();
    const bool capture_refill = runtime.module33_refill_settings.has_value();
    runtime.item_input_chat_open = (capture_blocking_axe || capture_items || capture_refill) &&
                                  runtime.game.hud_view(env, !capture_refill) == opendrip::HudView::chat;
    const bool capture_stew = runtime.mushroom_stew && runtime.mushroom_stew->options.mode == 1;
    const bool capture_jump = runtime.module38_options && runtime.module38_options->mode == 1;
    const bool capture_sneak = version == GameVersion::modern && runtime.module13_options.has_value();
    const bool capture_movement = runtime.module36_options || runtime.window_route.needs_movement_filter_service();
    const auto window = runtime.module39.enabled() || capture_blocking_axe || capture_stew || capture_jump ||
        capture_sneak || capture_items || capture_movement || runtime.module44_options ||
        runtime.module15_transfer_settings || capture_refill
        ? world_window() : nullptr;
    if (item_input_window.window() != window && item_input_window.detach() && window) {
        item_input_window.attach(window);
    }
    if (!runtime.window_events.empty() || runtime.window_route.needs_movement_filter_service() ||
        (runtime.module39.needs_service() &&
        (phase4.due() || runtime.module39.has_pending_input()))) {
        sample_input_phase(env, version, opendrip::Module39Stage::four, phase4.elapsed_seconds, phase4.due());
    }
}

void update_position_trail_window(HWND window) {
    const auto input_window = runtime.position_trail && runtime.position_trail->capture.mode < 3 ? window : nullptr;
    if (trail_window.window() != input_window) {
        runtime.position_trail_capture.reset();
        if (trail_window.detach() && input_window) {
            trail_window.attach(input_window);
        }
    }
}

void sample_position_trail(JNIEnv* env, GameVersion version, HWND window) {
    const auto* options = runtime.position_trail ? &*runtime.position_trail : nullptr;
    if (!options) {
        return;
    }
    const auto input_window = options->capture.mode < 3 ? window : nullptr;

    try {
        const auto& policy = runtime.position_trail_policy;
        auto settings = options->capture;
        settings.require_weapon = policy.require_weapon != 0;
        settings.alternate_sampling = policy.alternate != 0;
        settings.cancel_on_recent_attack = policy.cancel_on_recent_attack != 0;
        settings.cancel_on_damage = policy.cancel_on_hurt != 0;
        settings.check_damage_while_inactive = policy.delay_millis > 0;
        settings.test_nearby_override = runtime.test_position_trail_nearby;
        opendrip::PositionTrailCaptureFrame frame;
        bool changed = false;
        const auto* roster = options->exclude_listed ? &runtime.hud_radar_roster.members : nullptr;
        const auto* exclusions = options->exclude_classified_players && runtime.player_exclusion_settings.enabled
            ? &runtime.player_exclusions : nullptr;
        if (window && trail_window.window() == input_window && GetForegroundWindow() == window &&
            !runtime.hud_panel.unread.panel_open) {
            frame = runtime.game.position_trail_frame(env, version, policy.allow_axe != 0, changed);
        }
        if (changed) {
            runtime.position_trail_capture.reset();
        }
        runtime.position_trail_capture.stage6(settings, frame, [] {
            return std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
        }, [] {
            auto& random = *runtime.position_trail_random;
            const double low = static_cast<double>(random());
            const double high = static_cast<double>(random());
            return (high * 0x1p32 + low) * 0x1p-64;
        }, [&] {
            return runtime.game.has_nearby_trail_player(env, version, frame.position, roster, exclusions);
        });
    } catch (const std::bad_alloc&) {
        runtime.position_trail_capture.reset();
    } catch (const std::length_error&) {
        runtime.position_trail_capture.reset();
    }
}

bool view_message_locked(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    if ((message != WM_MOUSEMOVE && message != WM_MOUSEWHEEL) || GetForegroundWindow() != window ||
        runtime.mode == Mode::stopping || !runtime.freelook_enabled || !runtime.view_override.virtual_key ||
        !runtime.game.view_override_active() || runtime.hud_panel.unread.panel_open) {
        return false;
    }
    if (message == WM_MOUSEWHEEL) {
        return runtime.view_distance && runtime.game.add_view_wheel(static_cast<int16_t>(HIWORD(wparam)),
                                           runtime.view_distance->wheel_zoom != 0);
    }
    RECT client{};
    if (GetClientRect(window, &client)) {
        const auto x = static_cast<int16_t>(LOWORD(lparam));
        const auto y = static_cast<int16_t>(HIWORD(lparam));
        runtime.game.add_view_motion(x - (client.right + client.left) / 2,
                                     y - (client.bottom + client.top) / 2);
    }
    return false;
}

bool view_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    if ((message != WM_MOUSEMOVE && message != WM_MOUSEWHEEL) ||
        in_runtime_callback || GetForegroundWindow() != window) {
        return false;
    }
    std::unique_lock lock(runtime_mutex, std::try_to_lock);
    if (!lock) {
        deferred_window_input.push({opendrip::WindowInputHandler::view, window, message, wparam, lparam});
        return false;
    }
    return view_message_locked(window, message, wparam, lparam);
}

void update_radar_roster(JNIEnv* env) {
    auto& roster = runtime.hud_radar_roster;
    if (!roster.settings.middle_button) {
        return;
    }
    const opendrip::LocalFrame locals(env);
    const auto player = locals ? runtime.game.radar_target_player(env, runtime.version) : nullptr;
    if (!player || !roster.members.observe_button(GetAsyncKeyState(VK_MBUTTON) < 0)) {
        return;
    }
    try {
        if (auto name = opendrip::radar_player_name(env, runtime.version, player)) {
            const bool added = roster.members.toggle(*name);
            runtime.hud_panel.outbox.publish_roster(*name, added);
            runtime.notices.push_roster_change(*name, added, runtime.hud_settings.lowercase_notices != 0,
                                               notice_wall_clock);
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

void update_player_exclusions(JNIEnv* env) {
    const auto& settings = runtime.player_exclusion_settings;
    const opendrip::PlayerExclusionRules rules{
        settings.require_roster != 0, settings.require_visible != 0,
        settings.require_grounded != 0, settings.require_movement != 0,
    };
    try {
        runtime.game.refresh_player_exclusions(env, runtime.version, rules, runtime.player_exclusions);
        return;
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    runtime.player_exclusions.clear_frame();
}

void panel_character(HWND window, WPARAM character) {
    auto& pending = runtime.panel_input.high_surrogate;
    const wchar_t previous = std::exchange(pending, 0);
    auto& panel = runtime.hud_panel;
    if (panel.byte_input) {
        character = static_cast<uint8_t>(character);
    }
    switch (character) {
        case 8:
        case 127:
            edit_panel(panel, VK_BACK, false, character == 127);
            return;
        case 10:
        case 13:
            edit_panel(panel, VK_RETURN, false, false);
            return;
        case 1:  // Ctrl+A
        case 3:  // Ctrl+C
        case 22: // Ctrl+V
        case 24: // Ctrl+X
        case 27: // Escape closes on release.
            return;
    }
    if (panel.byte_input) {
        const auto byte = static_cast<char>(character);
        panel.composer().insert({&byte, 1}, false);
        return;
    }
    if (character < 32 || character > 0xffff || (character > 127 && !IsWindowUnicode(window))) {
        return;
    }
    const auto unit = static_cast<wchar_t>(character);
    if (IS_HIGH_SURROGATE(unit)) {
        pending = unit;
        return;
    }
    wchar_t units[]{unit, 0};
    int count = 1;
    if (IS_LOW_SURROGATE(unit)) {
        if (!previous) {
            return;
        }
        units[0] = previous;
        units[1] = unit;
        count = 2;
    }
    char utf8[4];
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, units, count, utf8, sizeof(utf8),
                                           nullptr, nullptr);
    if (length > 0) {
        panel.composer().insert({utf8, static_cast<size_t>(length)}, false);
    }
}

void panel_key_down(HWND window, uint32_t key) {
    auto& panel = runtime.hud_panel;
    auto& composer = panel.composer();
    const bool control = GetKeyState(VK_CONTROL) < 0;
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    switch (key) {
        case VK_LEFT:
        case VK_RIGHT:
        case VK_UP:
        case VK_DOWN:
        case VK_HOME:
        case VK_END:
        case VK_DELETE:
            edit_panel(panel, key, shift, control);
            break;
        case 'A':
            if (control) {
                edit_panel(panel, 'A', shift, true);
            }
            break;
        case 'C':
        case 'X':
            if (control && opendrip::write_panel_clipboard(window, composer.selected_text(), panel.byte_input) && key == 'X') {
                composer.erase_selection();
            }
            break;
        case 'V':
            if (control) {
                if (const auto text = opendrip::read_panel_clipboard(window, panel.byte_input)) {
                    composer.insert(*text, true);
                }
            }
            break;
    }
}

struct PanelWindowKey {
    uint32_t value;
    bool pressed;
};

std::optional<PanelWindowKey> panel_window_key(UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    switch (message) {
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP: {
            auto key = static_cast<uint32_t>(wparam);
            const bool extended = (lparam & (1L << 24)) != 0;
            if (key == VK_CONTROL) {
                key = extended ? VK_RCONTROL : VK_LCONTROL;
            } else if (key == VK_MENU) {
                key = extended ? VK_RMENU : VK_LMENU;
            } else if (key == VK_SHIFT) {
                key = GetKeyState(VK_RSHIFT) < 0 ? VK_RSHIFT : VK_LSHIFT;
            }
            return PanelWindowKey{key, message == WM_KEYDOWN || message == WM_SYSKEYDOWN};
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
            return PanelWindowKey{VK_LBUTTON, message == WM_LBUTTONDOWN};
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_RBUTTONDBLCLK:
            return PanelWindowKey{VK_RBUTTON, message == WM_RBUTTONDOWN};
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MBUTTONDBLCLK:
            return PanelWindowKey{VK_MBUTTON, message == WM_MBUTTONDOWN};
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
        case WM_XBUTTONDBLCLK:
            return PanelWindowKey{static_cast<uint32_t>(HIWORD(wparam)) + VK_MBUTTON, message == WM_XBUTTONDOWN};
        default:
            return std::nullopt;
    }
}

bool panel_modal_message(UINT message) noexcept {
    switch (message) {
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_SETCURSOR:
        case WM_CHAR:
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MOUSEWHEEL:
            return true;
        default:
            return false;
    }
}

bool panel_message_locked(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    const auto key = panel_window_key(message, wparam, lparam);
    const bool modal = panel_modal_message(message);
    if ((!key && !modal && message != WM_ACTIVATE) || !panel_input_active(window) ||
        runtime.mode == Mode::stopping || runtime.mode == Mode::idle) {
        return false;
    }
    const RuntimeCallback callback;
    auto& panel = runtime.hud_panel;
    auto& input = runtime.panel_input;
    if (message == WM_KILLFOCUS || (message == WM_ACTIVATE && LOWORD(wparam) == WA_INACTIVE)) {
        input.high_surrogate = 0;
    }
    try {
        if (key && !input.chat_open) {
            if (key->pressed) {
                if (panel.unread.panel_open && key->value != VK_LWIN && key->value != VK_RWIN) {
                    panel_key_down(window, key->value);
                    return true;
                }
            } else {
                if (!panel.unread.panel_open && input.open_allowed && key->value == runtime.panel_hotkey) {
                    open_panel(panel);
                } else if (panel.unread.panel_open && key->value == VK_ESCAPE) {
                    dismiss_panel(panel);
                    return key->value != runtime.panel_hotkey;
                }
            }
        }
        if (message == WM_MOUSEWHEEL) {
            const auto delta = static_cast<int16_t>(HIWORD(wparam));
            if (delta != 0) {
                scroll_panel(panel, delta);
            }
        } else if (message == WM_CHAR && panel.unread.panel_open && !input.chat_open) {
            panel_character(window, wparam);
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    return modal && panel.unread.panel_open;
}

bool panel_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    if (in_runtime_callback) {
        return false;
    }
    const auto key = panel_window_key(message, wparam, lparam);
    const bool modal = panel_modal_message(message);
    if (!key && !modal && message != WM_ACTIVATE) {
        return false;
    }
    std::unique_lock lock(runtime_mutex, std::try_to_lock);
    if (!lock) {
        deferred_window_input.push({opendrip::WindowInputHandler::panel, window, message, wparam, lparam});
        return false;
    }
    return panel_message_locked(window, message, wparam, lparam);
}

bool draws_trajectory(const OpenDripJvmTrajectoryV1& settings) {
    return settings.show_line || settings.show_block_hit || settings.show_entity_hit ||
           settings.show_arrows || settings.show_fireballs || settings.show_throwables;
}

int32_t associated_entity_id(bool use_trajectory, bool use_policy = true) {
    const auto tracked_id = runtime.tracked_association.published_id();
    if (tracked_id != -1) {
        return tracked_id;
    }
    const auto secondary_id = runtime.secondary_association.published_id();
    if (secondary_id != -1) {
        return secondary_id;
    }
    if (use_trajectory && runtime.trajectory_hit_id != -1) {
        return runtime.trajectory_hit_id;
    }
    const auto& policy = runtime.hud_radar_policy;
    return use_policy && policy.size ? policy.entity_id : -1;
}

template<class Settings>
void apply_player_overlay_colors(Settings& settings) {
    const auto& policy = runtime.hud_radar_policy;
    const auto& roster = runtime.hud_radar_roster.settings;
    settings.associated_rgb = {policy.entity_red, policy.entity_green, policy.entity_blue};
    if (roster.tint_members) {
        settings.roster_rgb = std::array{roster.red, roster.green, roster.blue};
    }
    if (policy.tint_teammates) {
        settings.teammate_rgb = std::array{policy.teammate_red, policy.teammate_green, policy.teammate_blue};
    }
}

opendrip::PlayerArrowSettings module3_render_settings(const OpenDripJvmModule3V1& config) {
    opendrip::PlayerArrowSettings settings;
    settings.mode = config.mode;
    settings.distance_limit = config.distance_limit;
    settings.show_invisible = config.show_invisible != 0;
    settings.hide_onscreen = config.hide_onscreen != 0;
    settings.color_by_distance = config.color_by_distance != 0;
    settings.pulse_nearby = config.pulse_nearby != 0;
    settings.scale_adjustment = config.scale_adjustment;
    settings.distance_adjustment = config.distance_adjustment;
    if (config.fixed_rgb) {
        settings.fixed_rgb = std::array{config.red, config.green, config.blue};
    }
    apply_player_overlay_colors(settings);
    return settings;
}

opendrip::Module7Host module7_window_host(HWND window) {
    opendrip::Module7Host host{};
    host.context = window;
    host.right_button_filter = [](void* context) {
        return static_cast<HWND>(context) == runtime.window_route.window()
            ? runtime.window_route.modal_filter(VK_RBUTTON) : -1;
    };
    host.post_button = [](void* context, opendrip::Module7Button button, bool pressed) {
        opendrip::post_mouse_button(static_cast<HWND>(context), button == opendrip::Module7Button::right, pressed);
    };
    return host;
}

uint64_t input_wall_millis() {
    return opendrip::windows_unix_millis();
}

int64_t input_wall_microseconds() {
    return opendrip::unix_filetime_microseconds(opendrip::windows_filetime_ticks());
}

void update_module7_phase_five(JNIEnv* env, GameVersion version, HWND window) {
    if (!runtime.module7_settings) {
        return;
    }

    const auto& settings = *runtime.module7_settings;
    const auto* reach = runtime.reach_range_settings ? &*runtime.reach_range_settings : nullptr;
    const opendrip::Module7Options options{
        {settings.mode, settings.short_release != 0}, settings.weapon_only != 0,
        settings.hold_to_mine != 0, settings.shift_container_click != 0, settings.fast_container_click != 0,
        settings.wait_for_fall != 0, settings.right_mode, settings.require_right_down != 0,
        settings.left_rate, settings.right_rate, reach != nullptr, reach ? reach->maximum : 0.0f,
    };
    const auto host = module7_window_host(window);
    const bool input_allowed = window && GetForegroundWindow() == window && !runtime.hud_panel.unread.panel_open;
    const auto random_unit = [](void* context) { return static_cast<opendrip::Module7Sampling*>(context)->unit(); };
    const opendrip::Module7Sources sources{{
        runtime.module7_sampling.get(), random_unit,
        [](void* context, opendrip::Module7Button button, bool pressed) {
            return static_cast<opendrip::Module7Sampling*>(context)->rate_mix(button, pressed, input_wall_millis());
        },
        [](void* context) { return static_cast<opendrip::Module7Sampling*>(context)->hold_fraction(); },
        [](void*) { return opendrip::performance_millis(); },
    }};
    try {
        runtime.game.sample_module7_phase_five(env, version, options, runtime.module7, input_allowed,
            settings.allow_axe != 0, reinterpret_cast<uintptr_t>(window), host, sources);
    } catch (const std::bad_alloc&) {
        runtime.module7.deactivate(host);
    } catch (const std::length_error&) {
        runtime.module7.deactivate(host);
    }
}

void sample_module34(JNIEnv* env, GameVersion version, HWND window, bool deactivating = false) {
    struct Host {
        HWND window;
        opendrip::Module7Sampling* sampling;
    } host{window, runtime.module34_sampling.get()};
    const opendrip::Module34Sources sources{
        &host,
        [](void*) { return opendrip::performance_millis(); },
        [](void* context) { return static_cast<Host*>(context)->sampling->unit(); },
        [](void* context, bool pressed) {
            return static_cast<Host*>(context)->sampling->rate_mix(opendrip::Module7Button::left, pressed,
                                                                  input_wall_millis());
        },
        [](void* context) { return static_cast<Host*>(context)->sampling->hold_fraction(); },
        [](void* context, bool pressed) { opendrip::post_right_button(static_cast<Host*>(context)->window, pressed); },
    };
    const bool right_down = GetAsyncKeyState(VK_RBUTTON) < 0;
    if (deactivating) {
        runtime.module34.deactivate(right_down, sources);
        return;
    }
    const auto& options = *runtime.module34_options;
    const bool allowed = window && GetForegroundWindow() == window && !runtime.hud_panel.unread.panel_open;
    opendrip::Module34Frame frame;
    frame.right_down = right_down;
    frame.left_down = options.pause_while_left && GetAsyncKeyState(VK_LBUTTON) < 0;
    frame.shift_down = options.shift_inventory && GetAsyncKeyState(VK_SHIFT) < 0;
    runtime.game.sample_module34(env, version, options, runtime.module34, allowed, frame, sources);
}

void sample_module37(JNIEnv* env, GameVersion version, std::optional<uint64_t> phase_six_millis,
                     bool deactivating = false) {
    const auto* options = runtime.module37_options && !deactivating ? &*runtime.module37_options : nullptr;
    runtime.game.sample_module37(env, version, options, runtime.module37, phase_six_millis.has_value(),
        runtime.position_trail && runtime.position_trail_capture.active(), phase_six_millis.value_or(0),
        [](int32_t key) { return GetAsyncKeyState(key) < 0; });
}

struct ContainerTransferOutput {
    opendrip::ContainerInputQueue& input;
    std::mt19937& random;
};

template<class Queries>
Queries container_transfer_outputs(ContainerTransferOutput& target) {
    Queries outputs{};
    outputs.context = &target;
    outputs.set_filter = [](void*, int32_t slot, int32_t value) { runtime.window_route.set_modal_filter(slot, value); };
    outputs.send_shift = [](void* context, bool modern, bool pressed) {
        static_cast<ContainerTransferOutput*>(context)->input.send_shift(runtime.window_route.window(), modern, pressed);
    };
    outputs.schedule_key = [](void* context, opendrip::ContainerKeyRoute route, int32_t key, bool pressed, uint64_t delay) {
        static_cast<ContainerTransferOutput*>(context)->input.enqueue(route, key, pressed, input_wall_millis() + delay);
    };
    outputs.key_down = [](void*, int32_t key) { return GetAsyncKeyState(key) < 0; };
    outputs.clock_ms = [](void*) { return opendrip::performance_millis(); };
    outputs.random_unit = [](void* context) {
        auto& random = static_cast<ContainerTransferOutput*>(context)->random;
        const auto low = static_cast<double>(random());
        const auto high = static_cast<double>(random());
        return (high * 0x1p32 + low) * 0x1p-64;
    };
    return outputs;
}

void click_container_slot(void*, int32_t x, int32_t y) {
    runtime.window_route.click_container_slot(x, y);
}

bool container_input_allowed() {
    const auto window = world_window();
    return window && runtime.window_route.window() == window && runtime.window_route.available() &&
           GetForegroundWindow() == window && !runtime.hud_panel.unread.panel_open;
}

void sample_module15_transfer(JNIEnv* env, GameVersion version, bool phase_five, bool deactivating = false) {
    const auto* settings = runtime.module15_transfer_settings && !deactivating ? &*runtime.module15_transfer_settings : nullptr;
    const std::array<std::string_view, 2> titles = settings
        ? std::array<std::string_view, 2>{settings->titles[0], settings->titles[1]} : std::array<std::string_view, 2>{};
    ContainerTransferOutput target{runtime.module15_input, runtime.module15_random};
    const auto outputs = container_transfer_outputs<opendrip::Module15TransferQueries>(target);
    try {
        runtime.game.sample_module15_transfer(env, version, settings ? &settings->options : nullptr,
            runtime.module15_transfer, phase_five, container_input_allowed(), settings && settings->allow_axe,
            titles, outputs, click_container_slot);
    } catch (const std::bad_alloc&) {
        runtime.module15_deactivating = true;
    } catch (const std::length_error&) {
        runtime.module15_deactivating = true;
    }
}

void sample_module33_refill(JNIEnv* env, GameVersion version, bool phase_five, bool deactivating = false) {
    const auto* settings = runtime.module33_refill_settings && !deactivating ? &*runtime.module33_refill_settings : nullptr;
    auto options = settings ? settings->options : opendrip::Module33RefillOptions{};
    if (const auto& reach = runtime.reach_range_settings) {
        options.extended_range = true;
        options.range = reach->maximum;
    }
    ContainerTransferOutput target{runtime.module33_input, runtime.module33_random};
    const auto outputs = container_transfer_outputs<opendrip::Module33RefillQueries>(target);
    const auto effect = settings ? std::string_view(settings->effect_substring) : std::string_view{};
    try {
        runtime.game.sample_module33_refill(env, version, settings ? &options : nullptr, runtime.module33_refill,
            phase_five, container_input_allowed(), settings && settings->allow_axe, 0, effect, outputs, click_container_slot);
    } catch (const std::bad_alloc&) {
        runtime.module33_deactivating = true;
    } catch (const std::length_error&) {
        runtime.module33_deactivating = true;
    }
}

template<class Transfer>
void dispatch_container_inputs(JNIEnv* env, GameVersion version, bool allowed, const Transfer& transfer,
                               opendrip::ContainerInputQueue& input, bool& deactivating,
                               void (*sample)(JNIEnv*, GameVersion, bool, bool)) {
    if (!input.needs_dispatch() && !transfer.filters_active()) {
        return;
    }
    try {
        const bool dispatched = runtime.game.dispatch_container_input(env, version, allowed, runtime.window_route, input);
        if (!dispatched && transfer.filters_active()) {
            sample(env, version, true, true);
            input.cancel();
        }
    } catch (const std::bad_alloc&) {
        input.cancel();
        deactivating = true;
    } catch (const std::length_error&) {
        input.cancel();
        deactivating = true;
    }
}

void update_timed_modules(JNIEnv* env, GameVersion version, const opendrip::FrameStageSamples& stages, HWND window,
                          uint64_t wall_millis, std::optional<float> partial) {
    const auto* options = runtime.tracked_association_options ? &*runtime.tracked_association_options : nullptr;
    const bool phase6 = stages.phase6.due();
    const bool phase4 = options && stages.phase4.due();
    opendrip::TrackedAssociationFrame frame;
    std::optional<opendrip::LocalFrame> association_refs;
    std::optional<opendrip::TrackedAssociationHostSnapshot> association_host;
    if (options && (phase6 || phase4)) {
        frame.interaction_allowed = !runtime.hud_panel.unread.panel_open && window && GetForegroundWindow() == window;
        if (frame.interaction_allowed) {
            const auto* exclusions = options->exclude_classified_players && runtime.player_exclusion_settings.enabled
                ? &runtime.player_exclusions : nullptr;
            association_refs.emplace(env, 40);
            try {
                if (*association_refs) {
                    association_host = runtime.game.sample_tracked_association(env, version, *options,
                        runtime.hud_radar_policy, runtime.hud_radar_roster, exclusions,
                        phase6 ? &runtime.tracked_association : nullptr, frame, [&] {
                            return GetAsyncKeyState(VK_LBUTTON) < 0 ||
                                   (runtime.secondary_policy && runtime.secondary_activity.active(wall_millis));
                        }, partial.value_or(std::numeric_limits<float>::quiet_NaN()));
                }
            } catch (const std::bad_alloc&) {
                frame.world_available = false;
            } catch (const std::length_error&) {
                frame.world_available = false;
            }
        }
        if (phase6 && !association_host) {
            runtime.tracked_association.phase6(*options, frame, {});
        }
    }
    if (phase6) {
        sample_position_trail(env, version, window);
        update_radar_roster(env);
        update_notices();
        if (runtime.module37_options) {
            sample_module37(env, version, wall_millis);
        }
        consume_hud_panel_inbox();
        runtime.hud_text_widths.advance_phase6();
        runtime.hud.advance_font_cache();
    }
    if (stages.phase5.due()) {
        update_module7_phase_five(env, version, window);
        if (runtime.module15_transfer_settings) {
            sample_module15_transfer(env, version, true);
        }
        if (runtime.module33_refill_settings) {
            sample_module33_refill(env, version, true);
        }
        if (runtime.module34_options) {
            sample_module34(env, version, window);
        }
    }
    if (phase4) {
        const auto candidate = runtime.tracked_association.phase4_candidate_id(*options, frame);
        const auto target = candidate ? runtime.game.tracked_association_turn_target(
            env, version, options->target_mode, *candidate) : nullptr;
        if (!target) {
            runtime.tracked_association.clear_phase4();
            return;
        }
        if (!options->turn || !association_host) {
            return;
        }
        try {
            const auto input = runtime.game.sample_tracked_association_turn(
                env, version, *association_host, *target, options->turn->point_mode,
                partial.value_or(std::numeric_limits<float>::quiet_NaN()));
            if (!input) {
                runtime.tracked_association.clear_phase4();
                return;
            }
            const auto delta = runtime.tracked_association.turn(*options->turn, input->sample,
                                                                 stages.phase4.elapsed_seconds,
                                                                 version == GameVersion::modern);
            if (delta[0] != 0.0f || delta[1] != 0.0f) {
                runtime.game.apply_tracked_association_turn(env, version, *association_host, delta[0], delta[1]);
            }
        } catch (const std::bad_alloc&) {
            runtime.tracked_association.clear_phase4();
        } catch (const std::length_error&) {
            runtime.tracked_association.clear_phase4();
        }
    }
}

std::optional<int32_t> hud_display_dimension(void* context, bool width) {
    return runtime.game.hud_display_dimension(static_cast<JNIEnv*>(context), width);
}

opendrip::GlClearColorCache legacy_clear_color_cache(JNIEnv* env) {
    return {
        env,
        [](void* context, std::array<float, 4>& color) {
            return runtime.game.read_legacy_clear_color(static_cast<JNIEnv*>(context), color);
        },
        [](void* context, const std::array<float, 4>& color) {
            return runtime.game.write_legacy_clear_color(static_cast<JNIEnv*>(context), color);
        },
    };
}

void rebuild_hud_rows(JNIEnv* env, uint64_t wall_millis) {
    if (runtime.module37_options) {
        runtime.hud_module_inputs.timer_factor =
            static_cast<float>(runtime.module37.hud_factor(*runtime.module37_options));
    }
    runtime.hud.rebuild_rows(runtime.notices, runtime.module_list_visible ? runtime.module_list : nullptr,
                             runtime.hud_header(), runtime.hud_settings,
                             notice_wall_clock,
                             {env, hud_display_dimension, wall_millis, runtime.module37.state().hud_color != 0,
                              runtime.write_delay.snapshot().primary_color != 0, &runtime.hud_module_inputs,
                              runtime.module_scale});
}

opendrip::HudRadar* active_radar() noexcept {
    return runtime.hud_radar && runtime.hud_radar->settings.enabled ? &*runtime.hud_radar : nullptr;
}

bool consume_hud_sample(uint64_t& pending, uint64_t observed) noexcept {
    const auto sample = std::exchange(pending, 0);
    return sample != 0 && sample == observed;
}

bool update_stage2_tick(std::optional<int32_t> gui_tick) noexcept {
    // Consume the tick before checking host references or subscriptions.
    const auto tick = gui_tick.value_or(0);
    runtime.hud.observe_gui_tick(gui_tick);
    const bool changed = std::exchange(runtime.stage2_gui_tick, tick) != tick;
    if (changed) {
        runtime.world_outline_size.reset();
    }
    return changed;
}

void sample_world_modules(JNIEnv* env, GameVersion version, bool world_phase, bool stage2_changed,
                          bool depth_stage2_changed = false, uint64_t frame_millis = 0,
                          std::optional<float> stage2_partial = std::nullopt) {
    const bool delay_stage = depth_stage2_changed && (runtime.backtrack || runtime.lag_range);
    auto* entities = &runtime.game.world_entity_frame();
    const auto& exclusion_settings = runtime.player_exclusion_settings;
    if (depth_stage2_changed && exclusion_settings.enabled) {
        update_player_exclusions(env);
    }
    const auto* classified_players = exclusion_settings.enabled ? &runtime.player_exclusions : nullptr;
    if (depth_stage2_changed && version == GameVersion::modern && runtime.offhand_totem) {
        sample_offhand_totem(env, &*runtime.offhand_totem);
    }
    const bool delay_input = delay_stage && native_input_allowed(env);
    if (delay_stage && runtime.backtrack) {
        auto policy = runtime.backtrack->policy;
        policy.count_secondary_activity = runtime.secondary_policy.has_value();
        try {
            runtime.game.sample_backtrack(env, version, policy, runtime.backtrack->allow_axe,
                runtime.hud_radar_policy, runtime.hud_radar_roster, classified_players, entities,
                delay_input, frame_millis, runtime.secondary_activity.published(), runtime.native_read_gate);
        } catch (const std::bad_alloc&) {
            runtime.native_read_gate.reset();
        } catch (const std::length_error&) {
            runtime.native_read_gate.reset();
        }
    }
    if (depth_stage2_changed && runtime.block_highlights) {
        try {
            runtime.game.refresh_block_highlights(env, version, runtime.block_highlights->palette);
        } catch (const std::bad_alloc&) {
        } catch (const std::length_error&) {
        }
    }
    if (depth_stage2_changed && runtime.module15_transfer_settings) {
        sample_module15_transfer(env, version, false);
    }
    if (delay_stage && runtime.lag_range) {
        try {
            runtime.game.sample_lag_range(env, version, *runtime.lag_range, runtime.hud_radar_policy,
                runtime.hud_radar_roster, classified_players, entities, delay_input, frame_millis,
                runtime.write_delay, runtime.lag_range_random);
        } catch (const std::bad_alloc&) {
            runtime.write_delay.reset();
        } catch (const std::length_error&) {
            runtime.write_delay.reset();
        }
    }
    const auto* trajectory = runtime.active_trajectory();
    const auto* screen_overlay = runtime.player_screen_overlay ? &*runtime.player_screen_overlay : nullptr;
    if (depth_stage2_changed && runtime.uses_player_records()) {
        const auto& policy = runtime.hud_radar_policy;
        const auto id = policy.override_entity_color ? associated_entity_id(trajectory && trajectory->associate_radar) : -1;
        const bool hide_excluded = (!runtime.player_skeleton.enabled || runtime.player_skeleton.hide_excluded) &&
                                   (!runtime.player_boxes.enabled || runtime.player_boxes.hide_excluded) &&
                                   (!runtime.player_model.enabled || runtime.player_model.hide_excluded) &&
                                   (!runtime.player_tags || runtime.player_tags->hide_excluded) &&
                                   (!runtime.module3 || runtime.module3->hide_excluded) &&
                                   (!screen_overlay || screen_overlay->hide_excluded);
        const opendrip::PlayerSkeletonCaptureOptions options{
            hide_excluded, id, runtime.player_tags.has_value(),
            (runtime.player_tags && runtime.player_tag_equipment.show_armor) ||
                (screen_overlay && screen_overlay->show_armor),
            (runtime.player_tags && runtime.player_tag_equipment.show_held) ||
                (screen_overlay && screen_overlay->show_held),
        };
        bool refreshed = false;
        try {
            refreshed = runtime.game.refresh_player_skeletons(env, version, policy, runtime.hud_radar_roster,
                                                              classified_players, options);
        } catch (const std::bad_alloc&) {
            runtime.game.clear_player_skeletons();
        } catch (const std::length_error&) {
            runtime.game.clear_player_skeletons();
        }
        if (refreshed && runtime.world_box_gl) {
            try {
                runtime.world_box_gl->initialize_player_gpu_input();
            } catch (const std::bad_alloc&) {
            }
        }
    }
    if (depth_stage2_changed && runtime.module33_refill_settings) {
        sample_module33_refill(env, version, false);
    }
    // A swap-only inventory sample does not consume the next real phase 2.
    const bool module33_enabled = runtime.module33_refill_settings.has_value();
    const bool swap_inventory_sample = !world_phase && stage2_changed && !module33_enabled;
    if (depth_stage2_changed && module33_enabled && !runtime.refill_warning && runtime.module33_inventory_hint) {
        runtime.module33_inventory_hint->counts.reset();
    }
    auto* inventory_hint = runtime.active_inventory_hint();
    if ((depth_stage2_changed || swap_inventory_sample) && inventory_hint &&
        opendrip::hud_inventory_hint_visible(module33_enabled, runtime.refill_warning, inventory_hint->watched)) {
        runtime.game.refresh_inventory_counts(env, version, inventory_hint, depth_stage2_changed);
    }
    if (auto* radar = depth_stage2_changed ? active_radar() : nullptr) {
        const auto* exclusions = exclusion_settings.apply_to_radar ? classified_players : nullptr;
        auto policy = runtime.hud_radar_policy;
        // Radar precedes the trajectory publisher in the phase 2 directory.
        policy.entity_id = associated_entity_id(trajectory && trajectory->associate_radar);
        try {
            runtime.game.refresh_radar(env, version, radar, policy, runtime.hud_radar_roster, exclusions,
                                       stage2_partial.value_or(std::numeric_limits<float>::quiet_NaN()));
        } catch (const std::bad_alloc&) {
            radar->points.clear();
        } catch (const std::length_error&) {
            radar->points.clear();
        }
    }
    if (depth_stage2_changed && runtime.bed_labels && runtime.bed_labels->enabled) {
        auto& beds = *runtime.bed_labels;
        try {
            runtime.game.refresh_bed_labels(env, version, &beds.world);
        } catch (const std::bad_alloc&) {
            beds.world.clear();
        } catch (const std::length_error&) {
            beds.world.clear();
        }
    }
    if (!depth_stage2_changed || !trajectory) {
        return;
    }
    try {
        runtime.game.refresh_trajectory(env, version, *trajectory, runtime.stage2_depth_gui_tick, runtime.held_trajectory,
                                        runtime.trajectory_hit_id);
    } catch (const std::bad_alloc&) {
        runtime.held_trajectory.reset();
        runtime.trajectory_hit_id = -1;
    } catch (const std::length_error&) {
        runtime.held_trajectory.reset();
        runtime.trajectory_hit_id = -1;
    }
}

constexpr opendrip::Module14RenderHost module14_host{
    nullptr,
    [](void*, uint32_t capability, bool enabled) {
        if (enabled) {
            glEnable(capability);
        } else {
            glDisable(capability);
        }
    },
    [](void*, float factor, float units) { glPolygonOffset(factor, units); },
    [](void*, const opendrip::Module14Rgb& rgb) { glColor3f(rgb[0], rgb[1], rgb[2]); },
    [](void*) { glColor4f(1, 1, 1, 1); },
};

bool finish_module14_frame() {
    if (runtime.module14.has_applied_effect()) {
        if (wglGetCurrentContext() != runtime.module14_context) {
            return false;
        }
        runtime.module14.deactivate(module14_host);
    } else {
        runtime.module14.reset_frame();
    }
    runtime.module14_context = nullptr;
    return true;
}

void drain_gl_errors() noexcept {
    if (wglGetCurrentContext()) {
        while (glGetError() != GL_NO_ERROR) {
        }
    }
}

void execute_debug_command(JNIEnv* env, GameVersion version) {
    if (runtime.pending_debug.empty()) {
        return;
    }
    std::string command = std::move(runtime.pending_debug);
    runtime.pending_debug.clear();
    try {
        std::istringstream in(command);
        std::string action;
        in >> action;
        if (action == "world") {
            std::string folder;
            in >> folder;
            std::string name;
            std::getline(in, name);
            const auto first = name.find_first_not_of(" \t");
            name = first == std::string::npos ? folder : name.substr(first);
            if (!folder.empty()) {
                runtime.game.launch_integrated_world(env, version, folder, name);
            }
        } else if (action == "status") {
            uint32_t state = 0;
            if (in >> state) {
                std::string message;
                std::getline(in, message);
                const auto first = message.find_first_not_of(" \t");
                publish_self_status(state, first == std::string::npos
                    ? std::string_view{} : std::string_view(message).substr(first));
            }
        } else if (action == "nearby") {
            int nearby = 0;
            if (in >> nearby) {
                runtime.test_position_trail_nearby = nearby != 0;
            }
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

void replay_deferred_window_input() noexcept {
    opendrip::WindowInputMessage message;
    while (deferred_window_input.pop(message)) {
        switch (message.handler) {
            case opendrip::WindowInputHandler::trail:
                trail_message_locked(message.window, message.message, message.wparam, message.lparam);
                break;
            case opendrip::WindowInputHandler::item:
                item_input_message_locked(message.window, message.message, message.wparam, message.lparam);
                break;
            case opendrip::WindowInputHandler::view:
                view_message_locked(message.window, message.message, message.wparam, message.lparam);
                break;
            case opendrip::WindowInputHandler::panel:
                panel_message_locked(message.window, message.message, message.wparam, message.lparam);
                break;
        }
    }
}

void frame(JNIEnv* env, GameVersion version, uint64_t observed_hud_sample) {
    if (!env || env->ExceptionCheck()) {
        return;
    }
    // Concurrent swaps and re-entry pass through without waiting for frame
    // work on another thread or for a control operation.
    if (in_runtime_callback) {
        return;
    }
    std::unique_lock lock(runtime_mutex, std::defer_lock);
    if (view_pass_active) {
        lock.lock();
    } else if (!lock.try_lock()) {
        return;
    }
    if (!lock || runtime.mode == Mode::idle || runtime.version != version) {
        return;
    }
    if (runtime.mode == Mode::stopping) {
        deferred_window_input.clear();
    } else {
        replay_deferred_window_input();
    }
    const RuntimeCallback callback;
    if (runtime.mode != Mode::stopping && !runtime.frame_clocks_initialized) {
        runtime.game.rebuild_world_frame(env, version, window_allows_input());
        runtime.stage_timers.reset(frame_clock_seconds, opendrip::read_performance_counter_frequency,
                                   opendrip::read_performance_counter_ticks);
        runtime.stage3_clock.reset(frame_clock_seconds, opendrip::read_performance_counter_frequency,
                                   opendrip::read_performance_counter_ticks);
        runtime.frame_clocks_initialized = true;
        drain_gl_errors();
        return;
    }
    const opendrip::HudTextWidthCache::Scope font_widths(runtime.hud_text_widths);
    if (runtime.mode == Mode::stopping) {
        runtime.window_events.clear();
        deferred_window_input.clear();
        runtime.window_route.release_secondary_association();
        const bool module14_stopped = finish_module14_frame();
        if (runtime.module15_transfer_settings || runtime.module15_deactivating) {
            runtime.module15_deactivating = false;
            sample_module15_transfer(env, version, true, true);
            runtime.module15_transfer_settings.reset();
        }
        runtime.module15_input.cancel();
        if (runtime.module33_refill_settings || runtime.module33_deactivating) {
            runtime.module33_deactivating = false;
            sample_module33_refill(env, version, true, true);
            runtime.module33_refill_settings.reset();
            runtime.module33_inventory_hint.reset();
        }
        runtime.module33_input.cancel();
        if (runtime.module34_options || runtime.module34_deactivating) {
            sample_module34(env, version, runtime.window_route.window(), true);
            runtime.module34_options.reset();
            runtime.module34_deactivating = false;
        }
        if (runtime.module7_settings || runtime.module7_deactivating) {
            runtime.module7.deactivate(module7_window_host(runtime.window_route.window()));
            runtime.module7_settings.reset();
            runtime.module7_deactivating = false;
        }
        runtime.window_route.release_right_button();
        runtime.window_route.clear_jump();
        if (runtime.module13_options || runtime.module13_deactivating) {
            sample_module13(env, version, nullptr);
            runtime.module13_options.reset();
            runtime.module13_deactivating = false;
        }
        if (runtime.module35_enabled || runtime.module35_deactivating) {
            sample_module35(env, version, false, true);
            runtime.module35_enabled = false;
            runtime.module35_deactivating = false;
        }
        if (runtime.module36_options || runtime.module36_deactivating) {
            sample_module36(env, version, true);
            runtime.module36_options.reset();
            runtime.module36_deactivating = false;
        }
        if (runtime.module37_options || runtime.module37_deactivating) {
            sample_module37(env, version, std::nullopt, true);
            runtime.module37_options.reset();
            runtime.module37_deactivating = false;
        }
        runtime.module44.deactivate();
        runtime.module44_options.reset();
        runtime.module44_deactivating = false;
        const bool input_stopped = stop_panel_input(env);
        const bool view_stopped = runtime.game.stop_view_override(env) && view_window.detach();
        const bool trail_stopped = trail_window.detach();
        if (runtime.module39.needs_service() || !runtime.window_events.empty()) {
            const bool allowed = !runtime.hud_panel.unread.panel_open && world_window_is_foreground();
            runtime.game.sample_input_phase(env, version, runtime.module39, opendrip::Module39Stage::four,
                                            allowed, 0.0, {reinterpret_cast<uintptr_t>(world_window()), false},
                                            false, true, &runtime.window_events, &runtime.window_route);
        }
        runtime.window_route.dispatch_movement_filters(false);
        const bool item_input_stopped = item_input_window.detach();
        publish_view_state();
        const bool hud_stopped = runtime.hud.stop();
        const bool game_stopped = runtime.game.stop(env);
        const bool trajectory_stopped = !runtime.trajectory_gl || runtime.trajectory_gl->stop();
        const bool marker_stopped = !runtime.associated_marker_gl || runtime.associated_marker_gl->stop();
        const bool world_boxes_stopped = !runtime.world_box_gl || runtime.world_box_gl->stop();
        const bool blur_stopped = runtime.blur_work.stop();
        const bool drop_labels_stopped = !runtime.dropped_item_labels_gl || runtime.dropped_item_labels_gl->stop();
        if (input_stopped && view_stopped && trail_stopped && item_input_stopped && hud_stopped && game_stopped &&
            module14_stopped &&
            !runtime.module15_input.needs_dispatch() && !runtime.module33_input.needs_dispatch() &&
            trajectory_stopped && marker_stopped &&
            world_boxes_stopped && blur_stopped && drop_labels_stopped &&
            restore_world_texture(env) && restore_view_transform(env) && restore_module14_methods(env) &&
            restore_world_clear(env)) {
            const bool restored = version == GameVersion::legacy
                ? register_method(env, runtime.native_class, legacy, reinterpret_cast<void*>(legacy_forward.load()))
                : register_method(env, runtime.native_class, modern, reinterpret_cast<void*>(modern_forward.load()));
            if (restored) {
                if (runtime.view_override_ti) {
                    runtime.view_override_ti->DisposeEnvironment();
                }
                frame_members.clear(env);
                runtime.game.release(env);
                if (runtime.nio_source) {
                    if (env) {
                        runtime.nio_source->release_work(*env);
                    }
                    runtime.nio_source->shutdown();
                    runtime.nio_source.reset();
                }
                env->DeleteGlobalRef(runtime.native_class);
                runtime = {};
                deferred_window_input.clear();
                drain_gl_errors();
            }
        }
    } else {
        const HostSampleScope host_samples(env);
        execute_debug_command(env, version);
        const uint64_t wall_millis = input_wall_millis();
        // Timed updates and stage 16 use the same partial tick from the swap frame.
        const auto partial = runtime.game.frame_partial(env, version);
        collect_module_changes(wall_millis);
        runtime.native_input_allowed = native_input_allowed(env);
        if (runtime.nio_source) {
            runtime.nio_source->pump_work(*env);
        }
        const auto window = world_window();
        if (runtime.module28_window && runtime.module28_window != window) {
            reset_module28();
        }
        if (runtime.window_route.window() != window) {
            if (runtime.window_route.window() && (runtime.module15_transfer_settings || runtime.module15_deactivating)) {
                runtime.module15_deactivating = false;
                sample_module15_transfer(env, version, true, true);
            }
            runtime.module15_input.cancel();
            if (runtime.window_route.window() && (runtime.module33_refill_settings || runtime.module33_deactivating)) {
                runtime.module33_deactivating = false;
                sample_module33_refill(env, version, true, true);
                if (!runtime.module33_refill_settings) {
                    runtime.module33_inventory_hint.reset();
                }
            }
            runtime.module33_input.cancel();
            if (runtime.window_route.window() && (runtime.module34_options || runtime.module34_deactivating)) {
                sample_module34(env, version, runtime.window_route.window(), true);
                runtime.module34_deactivating = false;
            }
            if (runtime.module7_settings || runtime.module7_deactivating) {
                runtime.module7.deactivate(module7_window_host(runtime.window_route.window()));
                runtime.module7_deactivating = false;
            }
            runtime.window_events.clear();
            runtime.game.set_blocking_axe_hold_window(reinterpret_cast<uintptr_t>(window));
            if (runtime.module26_settings) {
                reset_module26();
            }
        }
        runtime.window_route.capture(window);
        if (runtime.secondary_release_pending) {
            runtime.window_route.release_secondary_association();
            runtime.secondary_release_pending = false;
        }
        if (runtime.module15_deactivating) {
            runtime.module15_deactivating = false;
            sample_module15_transfer(env, version, true, true);
        }
        if (runtime.module33_deactivating) {
            runtime.module33_deactivating = false;
            sample_module33_refill(env, version, true, true);
            if (!runtime.module33_refill_settings) {
                runtime.module33_inventory_hint.reset();
            }
        }
        if (runtime.module34_deactivating) {
            sample_module34(env, version, window, true);
            runtime.module34_deactivating = false;
        }
        if (runtime.module7_deactivating) {
            runtime.module7.deactivate(module7_window_host(window));
            runtime.module7_deactivating = false;
        }
        if (runtime.module13_deactivating) {
            sample_module13(env, version, nullptr);
            runtime.module13_deactivating = false;
        }
        if (runtime.module35_deactivating) {
            sample_module35(env, version, false, true);
            runtime.module35_deactivating = false;
        }
        if (runtime.module36_deactivating) {
            sample_module36(env, version, true);
            runtime.module36_deactivating = false;
        }
        if (runtime.module37_deactivating) {
            sample_module37(env, version, std::nullopt, true);
            runtime.module37_deactivating = false;
        }
        if (runtime.module44_deactivating) {
            runtime.module44.deactivate();
            runtime.module44_deactivating = false;
        }
        if (!runtime.module38_options || runtime.module38_options->mode != 1 || !window ||
            GetForegroundWindow() != window || runtime.hud_panel.unread.panel_open) {
            runtime.window_route.clear_jump();
        }
        const auto stages = runtime.stage_timers.sample(frame_clock_seconds, opendrip::read_performance_counter_ticks);
        update_panel_window(env, window);
        if (version == GameVersion::legacy) {
            update_view_override(env);
        }
        update_position_trail_window(window);
        const bool stage2_sampled = consume_hud_sample(runtime.stage2_depth_sample, observed_hud_sample);
        const bool stage2_changed = !stage2_sampled &&
                                    update_stage2_tick(runtime.game.hud_gui_tick(env));
        sample_world_modules(env, version, false, stage2_changed);
        update_timed_modules(env, version, stages, window, wall_millis, partial);
        if (runtime.offhand_totem_deactivating) {
            runtime.offhand_totem_deactivating = false;
            sample_offhand_totem(env, nullptr);
        }
        if (stages.phase4.due() && runtime.hud_visible()) {
            rebuild_hud_rows(env, wall_millis);
        }
        update_input_phases(env, version, stages.phase4);
        const bool container_input = window && GetForegroundWindow() == window && !runtime.hud_panel.unread.panel_open;
        dispatch_container_inputs(env, version, container_input, runtime.module15_transfer, runtime.module15_input,
                                  runtime.module15_deactivating, sample_module15_transfer);
        dispatch_container_inputs(env, version, container_input, runtime.module33_refill, runtime.module33_input,
                                  runtime.module33_deactivating, sample_module33_refill);
        auto* warning = runtime.active_fireball_warning();
        auto* beds = runtime.bed_labels && runtime.bed_labels->enabled ? &*runtime.bed_labels : nullptr;
        auto* inventory_hint = runtime.active_inventory_hint();
        const auto* hint = inventory_hint &&
            opendrip::hud_inventory_hint_visible(runtime.module33_refill_settings.has_value(), runtime.refill_warning,
                                                 inventory_hint->watched)
            ? inventory_hint : nullptr;
        auto* radar = active_radar();
        const bool screen_arrows = runtime.module3 && runtime.module3->mode != 0;
        const bool stage16_subscribed = runtime.hud_visible() || runtime.hud_panel.enabled(runtime.hud_enabled) ||
                                        hint || radar || warning || beds || runtime.uses_player_records();
        const auto view = runtime.game.hud_view(env);
        const bool enter_stage16 = stage16_subscribed && view != opendrip::HudView::hidden;
        const bool draw_hud = enter_stage16 && runtime.game.hud_stage16_eye_source_available(version);
        if (draw_hud && radar) {
            radar->view = partial ? runtime.game.radar_view(env, version, *partial) : std::nullopt;
        }
        if (draw_hud && beds) {
            const bool has_matrices = runtime.bed_label_matrices && runtime.bed_label_context == last_swap_context;
            beds->view = partial && has_matrices && !beds->world.labels().empty()
                ? runtime.game.bed_label_view(env, version, *runtime.bed_label_matrices, *partial) : std::nullopt;
        }
        std::optional<opendrip::PlayerArrowHudFrame> player_arrows;
        std::optional<opendrip::PlayerScreenOverlayHudFrame> screen_overlay;
        if (draw_hud && partial && (screen_arrows || runtime.player_screen_overlay) && runtime.player_overlay_context &&
            wglGetCurrentContext() == runtime.player_overlay_context) {
            const auto* overlay = runtime.player_screen_overlay && runtime.game.hud_host_available(env)
                ? &*runtime.player_screen_overlay : nullptr;
            if (screen_arrows || overlay) {
                const auto camera = runtime.game.player_arrow_camera(env, version, runtime.player_overlay_matrices, *partial);
                const int protocol = opendrip::host_selection();
                if (camera && screen_arrows) {
                    player_arrows.emplace(opendrip::PlayerArrowHudFrame{runtime.game.player_skeletons(),
                        module3_render_settings(*runtime.module3), *camera, protocol, runtime.module3->hide_excluded != 0});
                }
                if (camera && overlay) {
                    opendrip::PlayerScreenEquipmentSettings settings{overlay->distance_limit, overlay->show_invisible != 0,
                        overlay->show_armor != 0, overlay->show_held != 0, overlay->show_annotations != 0,
                        overlay->show_health_bar != 0};
                    settings.health_rounding = overlay->rounding;
                    if (overlay->show_box) {
                        auto& box = settings.box.emplace();
                        box.mode = overlay->box_mode;
                        box.outline_width = overlay->outline_width;
                        if (overlay->fixed_box_rgb) {
                            box.fixed_rgb = std::array{overlay->red, overlay->green, overlay->blue};
                        }
                        apply_player_overlay_colors(box);
                    }
                    screen_overlay.emplace(opendrip::PlayerScreenOverlayHudFrame{runtime.game.player_skeletons(),
                        runtime.game.player_equipment_inputs(), settings, *camera, protocol, overlay->hide_excluded != 0});
                }
            }
        }
        struct HudFrameHost {
            JNIEnv* env;
            GameVersion version;
            HWND window;
            opendrip::FireballWarning* warning;
            const opendrip::WorldViewMatrices* matrices;
            std::optional<float> partial;
        } hud_host{env, version, window, warning,
                   runtime.fireball_matrices && runtime.fireball_matrix_context == last_swap_context
                       ? &*runtime.fireball_matrices : nullptr, partial};
        const auto clear_color_cache = legacy_clear_color_cache(env);
        const opendrip::HudRasterCache raster_cache{
            &hud_host,
            [](void* context, bool fixed_pipeline) {
                const auto& frame = *static_cast<HudFrameHost*>(context);
                auto& game = runtime.game;
                return opendrip::HudRasterInputs{
                    game.read_world_blend_enabled(frame.env, frame.version),
                    game.read_world_depth(frame.env, frame.version),
                    fixed_pipeline ? game.read_legacy_world_alpha(frame.env) : std::nullopt,
                    fixed_pipeline ? std::optional(game.read_legacy_world_lighting(frame.env)) : std::nullopt,
                    game.read_world_cull(frame.env, frame.version),
                };
            },
            [](void* context, const opendrip::WorldRasterScope& state) {
                auto* env = static_cast<HudFrameHost*>(context)->env;
                auto& game = runtime.game;
                if (const auto& blend = state.blend()) game.publish_world_blend(env, *blend);
                if (const auto& depth = state.depth()) game.publish_world_depth(env, *depth);
                if (const auto& cull = state.cull()) game.publish_world_cull(env, *cull);
                if (const auto& alpha = state.alpha()) game.publish_legacy_world_alpha(env, *alpha);
                if (const auto& lighting = state.lighting()) game.publish_legacy_world_lighting(env, *lighting);
            },
        };
        const opendrip::GlTextureCache texture_cache{
            &hud_host,
            [](void* context) {
                const auto& frame = *static_cast<HudFrameHost*>(context);
                return runtime.game.read_world_texture_state(frame.env, frame.version);
            },
            [](void* context, const opendrip::WorldTextureState& textures) {
                runtime.game.publish_world_texture_state(static_cast<HudFrameHost*>(context)->env, textures);
            },
        };
        const opendrip::HudOverlay::HostQueries host{
            &hud_host,
            [](void* context) { return runtime.game.scene_texture(static_cast<HudFrameHost*>(context)->env); },
            [](void* context, bool width) {
                return hud_display_dimension(static_cast<HudFrameHost*>(context)->env, width);
            },
            enter_stage16,
            draw_hud,
            view == opendrip::HudView::chat,
            version == GameVersion::legacy,
            runtime.hud_visible(),
            [](void* context) {
                const auto& frame = *static_cast<HudFrameHost*>(context);
                auto& warning = *frame.warning;
                try {
                    runtime.game.refresh_fireball_warning(frame.env, frame.version, warning, frame.matrices, frame.partial);
                } catch (const std::bad_alloc&) {
                    warning.entities.clear();
                } catch (const std::length_error&) {
                    warning.entities.clear();
                }
            },
            player_arrows ? &*player_arrows : nullptr,
            screen_overlay ? &*screen_overlay : nullptr,
            wall_millis,
            [](void* context) {
                const auto& frame = *static_cast<HudFrameHost*>(context);
                if (panel_input_active(frame.window)) {
                    apply_panel_cursor(frame.env);
                }
            },
            version == GameVersion::legacy ? &clear_color_cache : nullptr,
            &texture_cache,
            &raster_cache,
            runtime.hud_drop_shadow,
        };
        const std::optional<float> list_font_scale = runtime.module_list_visible && runtime.module_list
            ? std::optional{runtime.module_list->font_scale() * runtime.module_scale} : std::nullopt;
        runtime.hud.frame(runtime.hud_header(), runtime.hud_panel, hint, radar, warning, beds,
                          list_font_scale, runtime.hud_settings, host, runtime.blur_work);
        const auto stage3_elapsed = runtime.stage3_clock.sample(frame_clock_seconds,
                                                                opendrip::read_performance_counter_ticks);
        if (runtime.backtrack) {
            runtime.native_read_gate.stage3(runtime.backtrack->policy, wall_millis);
        }
        if (runtime.module14_context) {
            finish_module14_frame();
        }
        if (version == GameVersion::legacy && runtime.freelook_enabled && runtime.view_override.virtual_key) {
            runtime.game.finish_view_override_frame();
        }
        if (runtime.hud_enabled) {
            runtime.hud.sample_fps();
        }
        if (!runtime.game.world_frame_available()) {
            runtime.module28.stop(module28_buttons(runtime.module28_window));
        }
        runtime.game.advance_brightness(env, runtime.mode == Mode::on, stage3_elapsed.value_or(0));
        if (runtime.module37_options && runtime.module37_options->pause_key != 0) {
            sample_module37(env, version, std::nullopt);
        }
        replay_deferred_window_input();
    }
}

void JNICALL legacy_swap(JNIEnv* env, jclass type, jobject peer) {
    const auto context = wglGetCurrentContext();
    const auto hud_sample = std::exchange(hud_depth_sample, 0);
    const auto observed_hud_sample = context && context == last_swap_context ? hud_sample : 0;
    last_swap_context = context;
    saw_world_depth_clear = false;
    saw_phase1_texture = false;
    phase1_advanced = false;
    frame(env, GameVersion::legacy, observed_hud_sample);
    legacy_forward.load()(env, type, peer);
}

void JNICALL modern_invoke(JNIEnv* env, jclass type, jlong argument, jlong target) {
    const auto original = modern_forward.load();
    if (target == glfw_swap_address) {
        const auto context = wglGetCurrentContext();
        const auto hud_sample = std::exchange(hud_depth_sample, 0);
        const auto observed_hud_sample = context && context == last_swap_context ? hud_sample : 0;
        last_swap_context = context;
        saw_world_depth_clear = false;
        saw_phase1_texture = false;
        phase1_advanced = false;
        frame(env, GameVersion::modern, observed_hud_sample);
    }
    original(env, type, argument, target);
}

void draw_trajectory(JNIEnv* env, GameVersion version, const opendrip::FireballWarningCamera& camera,
                     uint64_t frame_millis) {
    const auto& settings = *runtime.trajectory;
    opendrip::TrajectoryGl::begin_world_draw();
    const auto& flights = runtime.game.flying_trajectories();
    const bool has_held = runtime.held_trajectory && !runtime.held_trajectory->path.points.empty();
    if (!has_held && flights.empty()) {
        return;
    }
    try {
        if (!runtime.trajectory_gl) {
            runtime.trajectory_gl = std::make_unique<opendrip::TrajectoryGl>();
        }
        const bool legacy = version == GameVersion::legacy;
        const auto& viewport = runtime.blur_work.world_render()->cached_viewport();
        const std::array viewport_size{viewport[2], viewport[3]};
        opendrip::TrajectoryRenderSettings flight_style;
        flight_style.show_block = flight_style.show_entity = false;
        flight_style.use_gl_line = settings.use_gl_line != 0;
        flight_style.line_alpha = 0.5f;
        flight_style.world_projectile = true;
        const std::array override_rgb{settings.line_red, settings.line_green, settings.line_blue};
        for (const auto& flight : flights) {
            flight_style.line_rgb = runtime.trajectory_override_colors ? override_rgb : flight.rgb;
            flight_style.first_point = flight.age;
            runtime.trajectory_gl->draw(flight.path, camera, flight_style, viewport_size, legacy, frame_millis);
        }
        if (has_held) {
            auto& held = *runtime.held_trajectory;
            const auto replay = runtime.game.replay_trajectory(env, version, camera.partial, held);
            if (replay) {
                const std::array base{settings.line_red, settings.line_green, settings.line_blue};
                const auto palette_color = [&](size_t offset) {
                    const auto& channels = runtime.trajectory_palette;
                    return std::array{channels[offset].value_or(base[0]), channels[offset + 1].value_or(base[1]),
                                      channels[offset + 2].value_or(base[2])};
                };
                const opendrip::TrajectoryLinePalette palette{base, palette_color(0), palette_color(3), palette_color(6)};
                const auto color = opendrip::trajectory_line_color(held.path, palette, held.replay.bow_strength,
                                                                  settings.show_entity_hit != 0);
                opendrip::TrajectoryRenderSettings held_style;
                held_style.show_line = settings.show_line != 0;
                held_style.show_block = settings.show_block_hit != 0;
                held_style.show_entity = settings.show_entity_hit != 0;
                held_style.solid_marker = settings.solid_marker != 0;
                held_style.use_gl_line = settings.use_gl_line != 0;
                if (runtime.trajectory_override_colors) {
                    // Local extension: force every trajectory color to the configured line color.
                    held_style.line_rgb = base;
                    held_style.marker_rgb = base;
                    held_style.distant_rgb = base;
                    held_style.entity_rgb = base;
                    held_style.solid_rgb = base;
                    held_style.line_alpha = 1.0f;
                    held_style.distance_scale = -1.0f;
                } else {
                    held_style.line_rgb = color.rgb;
                    held_style.marker_rgb = {settings.marker_red, settings.marker_green, settings.marker_blue};
                    held_style.line_alpha = color.alpha;
                    held_style.distant_rgb = palette.distant;
                    held_style.entity_rgb = palette.entity;
                    held_style.distance_scale = color.distance;
                }
                held_style.line_camera_position = opendrip::trajectory_held_camera_position(camera.position, replay->yaw);
                runtime.trajectory_gl->draw(replay->path, camera, held_style, viewport_size, legacy, frame_millis,
                                            has_held);
            }
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

void draw_associated_marker(JNIEnv* env, GameVersion version, const opendrip::FireballWarningCamera& camera,
                            uint64_t frame_millis) {
    const auto id = associated_entity_id(runtime.active_trajectory() != nullptr);
    if (id == -1 || runtime.hud_panel.unread.panel_open || !world_window_is_foreground()) {
        return;
    }
    try {
        const auto input = runtime.game.associated_marker_input(env, version, id, runtime.associated_marker->mode,
            camera, runtime.hud_radar_policy, runtime.hud_radar_roster, frame_millis, [] {
                if (opendrip::WorldRasterScope::current()) {
                    opendrip::set_world_cull_test(false);
                    opendrip::disable_world_depth_test();
                    opendrip::set_world_blend_enabled(true);
                    opendrip::set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                }
            }, runtime.associated_marker_override ? std::optional{runtime.associated_marker_rgb} : std::nullopt);
        if (input) {
            if (!runtime.associated_marker_gl) {
                runtime.associated_marker_gl = std::make_unique<opendrip::AssociatedMarkerGl>();
            }
            runtime.associated_marker_gl->draw(opendrip::make_associated_marker(*input), camera);
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

std::array<float, 2> world_outline_size(JNIEnv* env, GameVersion version, const std::array<int, 2>& physical_size) {
    if (!runtime.world_outline_size) {
        runtime.world_outline_size = runtime.game.world_outline_size(env, version).value_or(
            std::array{static_cast<float>(physical_size[0]), static_cast<float>(physical_size[1])});
    }
    return *runtime.world_outline_size;
}

bool draw_block_highlights(JNIEnv* env, GameVersion version, const opendrip::FireballWarningCamera& camera,
                           const BlockHighlightOptions& options, const std::array<int, 2>& physical_size,
                           std::optional<opendrip::PolygonOffsetRestore>& polygon_offset) {
    try {
        const auto selection = opendrip::host_selection();
        const auto* mesh = runtime.game.block_highlight_mesh(env, selection, options.palette, options.effect_mode == 0);
        if (!mesh) {
            return false;
        }
        if (!runtime.world_box_gl) {
            runtime.world_box_gl = std::make_unique<opendrip::WorldBoxGl>(runtime.blur_work);
        }
        const opendrip::BlockHighlightDrawSettings settings{
            selection, options.palette.mode, options.box_mode, options.effect_mode, options.palette.outline_width
        };
        const auto logical_size = world_outline_size(env, version, physical_size);
        return runtime.world_box_gl->draw_block_highlights(*mesh, runtime.game.block_highlight_mesh_revision(),
                                                           camera, settings, physical_size, logical_size, polygon_offset);
    } catch (const std::bad_alloc&) {
        return false;
    } catch (const std::length_error&) {
        return false;
    }
}

bool draw_dropped_item_boxes(JNIEnv* env, GameVersion version, const opendrip::FireballWarningCamera& camera,
                             const DroppedItemOptions& options, const std::array<int, 2>& physical_size) {
    try {
        if (!runtime.game.refresh_dropped_items(env, version, options.collection, options.allow_axe, camera.position)) {
            return false;
        }
        const auto& records = runtime.game.dropped_item_records();
        if (records.empty()) {
            return true;
        }
        if (!runtime.world_box_gl) {
            runtime.world_box_gl = std::make_unique<opendrip::WorldBoxGl>(runtime.blur_work);
        }
        const opendrip::DroppedItemBoxView view{camera.position, camera.eye_height, camera.partial};
        const auto style = opendrip::dropped_item_box_style(options.effect_mode, options.box_mode);
        const auto logical_size = style.composite_count ? world_outline_size(env, version, physical_size)
                                                         : std::array<float, 2>{};
        runtime.world_box_gl->draw_dropped_items(records, camera, view, style, physical_size, logical_size);
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    } catch (const std::length_error&) {
        return false;
    }
}

void draw_position_trail(JNIEnv* env, GameVersion version, const opendrip::FireballWarningCamera& camera,
                         const PositionTrailOptions& options, const std::array<int, 2>& physical_size) {
    const auto& capture = runtime.position_trail_capture;
    if (!options.capture.show_trail || !capture.active() || capture.samples().empty()) {
        return;
    }
    const auto height = runtime.game.position_trail_height(env, version);
    if (!height) {
        return;
    }
    try {
        const opendrip::PositionTrailSettings settings{true, true, options.effect_mode, options.rgb};
        const opendrip::PositionTrailView view{true, opendrip::host_selection(),
                                               camera.position, *height};
        const auto trail = opendrip::layout_position_trail(settings, view, capture.anchor(), capture.samples());
        if (!runtime.world_box_gl) {
            runtime.world_box_gl = std::make_unique<opendrip::WorldBoxGl>(runtime.blur_work);
        }
        const auto logical_size = trail.composite_outline ? world_outline_size(env, version, physical_size)
                                                         : std::array<float, 2>{};
        runtime.world_box_gl->draw_position_trail(trail, camera, physical_size, logical_size);
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

opendrip::PlayerSkeletonSettings player_skeleton_render_settings() {
    const auto& options = runtime.player_skeleton;
    opendrip::PlayerSkeletonSettings settings{};
    settings.distance_limit = options.distance_limit;
    settings.show_invisible = options.show_invisible != 0;
    settings.hide_excluded = options.hide_excluded && runtime.player_exclusion_settings.enabled;
    settings.rgb = {options.cpu_red, options.cpu_green, options.cpu_blue};
    settings.gpu_rgb = {options.red, options.green, options.blue};
    settings.gpu_color = runtime.player_skeleton_gpu_color;
    apply_player_overlay_colors(settings);
    return settings;
}

opendrip::PlayerBoxSettings player_box_render_settings() {
    const auto& options = runtime.player_boxes;
    opendrip::PlayerBoxSettings settings{};
    settings.mode = options.mode;
    settings.effect_mode = options.size ? options.effect_mode : settings.effect_mode;
    settings.distance_limit = options.distance_limit;
    settings.outline_width = options.outline_width;
    settings.show_invisible = options.show_invisible != 0;
    settings.hide_excluded = options.hide_excluded && runtime.player_exclusion_settings.enabled;
    settings.fixed_gpu_rgb = options.fixed_gpu_rgb != 0;
    settings.rgb = {options.red, options.green, options.blue};
    // Modes 0..3 share the same box color in the image, including a 2D-only publication.
    if (!options.enabled && runtime.player_screen_overlay && runtime.player_screen_overlay->show_box) {
        const auto& screen = *runtime.player_screen_overlay;
        settings.fixed_gpu_rgb = screen.fixed_box_rgb != 0;
        settings.rgb = {screen.red, screen.green, screen.blue};
        settings.hide_excluded = screen.hide_excluded && runtime.player_exclusion_settings.enabled;
    }
    apply_player_overlay_colors(settings);
    return settings;
}

opendrip::PlayerModelSettings player_model_render_settings() {
    const auto& options = runtime.player_model;
    opendrip::PlayerModelSettings settings{};
    settings.distance_limit = options.distance_limit;
    settings.show_invisible = options.show_invisible != 0;
    settings.hide_excluded = options.hide_excluded && runtime.player_exclusion_settings.enabled;
    settings.fixed_rgb = options.fixed_rgb != 0;
    settings.rgb = {options.red, options.green, options.blue};
    apply_player_overlay_colors(settings);
    return settings;
}

bool draw_player_overlays(JNIEnv* env, GameVersion version, const opendrip::FireballWarningCamera& camera,
                          const opendrip::WorldViewHistory& history, const std::array<int, 2>& physical_size,
                          bool player_render_ready,
                          const opendrip::PlayerTagGpuPublication* tag_publication,
                          const opendrip::PlayerTagGpuDraw* tag_draw) {
    const auto& records = runtime.game.player_skeletons();
    const auto skeleton = player_skeleton_render_settings();
    const auto boxes = player_box_render_settings();
    const auto model = player_model_render_settings();
    const bool publish = runtime.game.take_player_gpu_publication();
    try {
        if (!runtime.world_box_gl) {
            runtime.world_box_gl = std::make_unique<opendrip::WorldBoxGl>(runtime.blur_work);
        }
        runtime.world_box_gl->prepare_player_mesh();
        if (publish) {
            runtime.world_box_gl->publish_players(records, skeleton, boxes, model, history.eye_height,
                                                   history.previous_eye_height, tag_publication);
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    if (!runtime.world_box_gl || !player_render_ready) {
        return false;
    }
    const auto selection = opendrip::host_selection();
    try {
        runtime.world_box_gl->prepare_players(camera, selection, runtime.player_boxes.enabled ? &boxes : nullptr,
                                              runtime.player_skeleton.enabled ? &skeleton : nullptr,
                                              runtime.player_model.enabled != 0, tag_draw);
    } catch (const std::bad_alloc&) {
    }
    if (records.empty()) {
        return false;
    }
    const auto box_style = opendrip::player_box_style(boxes);
    auto box_pass = opendrip::PlayerBoxPass::none;
    try {
        if (runtime.player_boxes.enabled) {
            const auto logical_size = box_style.composite_count ? world_outline_size(env, version, physical_size)
                                                                 : std::array<float, 2>{};
            if (runtime.world_box_gl->draw_player_boxes(records, camera, boxes, box_style, physical_size, logical_size)) {
                box_pass = box_style.composite_count ? opendrip::PlayerBoxPass::offscreen : opendrip::PlayerBoxPass::direct;
            }
        }
        if (runtime.player_skeleton.enabled) {
            const bool outlined = runtime.player_skeleton.effect_mode == 0;
            const auto logical_size = outlined ? world_outline_size(env, version, physical_size)
                                                : std::array<float, 2>{};
            runtime.world_box_gl->draw_player_skeletons(records, camera, skeleton, outlined, physical_size, logical_size,
                                                        box_pass);
        }
        if (runtime.player_model.enabled) {
            const auto& options = runtime.player_model;
            const opendrip::PlayerModelEffects effects{
                options.outline_width, options.effect_strength, options.extended_effect != 0,
            };
            const auto logical_size = world_outline_size(env, version, physical_size);
            runtime.world_box_gl->draw_player_models(records, camera, model, effects,
                                                     physical_size, logical_size, box_pass);
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    return box_pass != opendrip::PlayerBoxPass::none && boxes.effect_mode == 0;
}

std::string tag_number(float value) {
    const auto integer = value >= -0x1p31f && value < 0x1p31f
        ? static_cast<std::int32_t>(value) : std::numeric_limits<std::int32_t>::min();
    return std::to_string(integer);
}

void prepare_player_tag_frame(PlayerTagFrame& frame, const OpenDripJvmPlayerTagsV1& options,
                              JNIEnv* env, const opendrip::PlayerTagLegacyFont* legacy_font) {
    const auto& samples = runtime.game.player_skeletons();
    const auto& inputs = runtime.game.player_tag_inputs();
    const auto& policy = runtime.hud_radar_policy;
    const auto& roster = runtime.hud_radar_roster.settings;
    frame.settings = {
        true, options.show_invisible != 0, runtime.player_exclusion_settings.enabled != 0, options.hide_excluded != 0,
        options.legacy_host_text != 0, options.show_health != 0, options.show_distance != 0, options.custom_color != 0,
        options.fixed_scale != 0, options.range_limit, opendrip::host_selection(),
        {options.red, options.green, options.blue}, {roster.red, roster.green, roster.blue},
        {policy.teammate_red, policy.teammate_green, policy.teammate_blue},
        {policy.entity_red, policy.entity_green, policy.entity_blue}, roster.tint_members != 0, policy.tint_teammates != 0,
    };
    const auto revision = runtime.game.player_skeleton_revision();
    const auto& settings = frame.settings;
    if (frame.revision == revision && frame.records.size() == samples.size() && samples.size() == inputs.size() &&
        frame.show_health == settings.show_health && frame.show_distance == settings.show_distance &&
        frame.custom_color == settings.custom_color && frame.host_font == (legacy_font != nullptr)) {
        return;
    }
    frame.revision.reset();
    frame.records.clear();
    frame.strings.clear();
    if (samples.size() != inputs.size()) {
        return;
    }
    frame.strings.resize(samples.size());
    frame.records.reserve(samples.size());
    const auto width = [env, legacy_font](std::string_view text) {
        if (legacy_font) {
            if (const auto pixels = legacy_font->measure(env, text)) {
                return static_cast<float>(*pixels);
            }
        }
        return opendrip::hud_formatted_text_width(text, opendrip::player_tag_font_size);
    };
    for (std::size_t index = 0; index < samples.size(); ++index) {
        const auto& sample = samples[index];
        const auto& tag = inputs[index];
        const double distance_squared = sample.scaled_distance_squared * 16.0;
        opendrip::PlayerTagRecord record{
            {}, sample.position, sample.previous_position, distance_squared, sample.scaled_distance_squared,
            0.f, 0.f, 0.f, tag.has_value() && sample.health.has_value(), sample.sneaking, false,
            sample.excluded, sample.teammate, sample.roster_match, sample.associated, sample.invisible,
        };
        if (tag && sample.health) {
            const auto& health = *sample.health;
            auto& strings = frame.strings[index];
            std::string_view display = tag->display_name;
            opendrip::PlayerTagNameParts parts{};
            if (frame.settings.custom_color) {
                parts = opendrip::split_player_tag_name(display, tag->name);
                strings.display.assign(parts.prefix);
                strings.display.append(tag->name).append(parts.suffix);
                display = strings.display;
            }
            std::optional<std::string_view> absorption;
            if (frame.settings.show_health) {
                strings.health = tag_number(health.current);
                if (health.absorption > 0.0f) {
                    strings.absorption = tag_number(std::ceil(health.absorption));
                    absorption = strings.absorption;
                }
            }
            if (frame.settings.show_distance) {
                strings.distance = tag_number(std::sqrt(static_cast<float>(distance_squared)));
            }
            record.words = {display, parts.prefix, tag->name, parts.suffix, strings.health, strings.distance, absorption,
                            width(display), width(parts.prefix), width(tag->name), width(parts.suffix),
                            width(strings.health), width(strings.absorption), width(strings.distance)};
            record.health = health.current;
            record.maximum_health = health.maximum;
            record.height = tag->height;
            record.scoreboard = tag->scoreboard;
        }
        frame.records.push_back(record);
    }
    frame.revision = revision;
    frame.show_health = settings.show_health;
    frame.show_distance = settings.show_distance;
    frame.custom_color = settings.custom_color;
    frame.host_font = legacy_font != nullptr;
}

bool world_glyphs_supported() {
    const auto* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    return version && (version[0] > '4' || (version[0] == '4' && version[1] == '.' && version[2] >= '3'));
}

void append_player_tag_glyphs(opendrip::WorldGlyphBatch& batch) {
    const auto& frame = runtime.player_tag_frame;
    const auto color_codes = frame.settings.version >= 37 ? opendrip::HudTextColorCodes::section_and_rgb
                                                          : opendrip::HudTextColorCodes::section;
    const auto& options = runtime.player_tag_equipment;
    const opendrip::PlayerTagEquipmentSettings settings{
        options.show_armor != 0, options.show_held != 0, options.show_annotations != 0,
        {true, true, true, true, true, true, true, true},
    };
    const auto& inputs = runtime.game.player_tag_inputs();
    const auto& equipment = runtime.game.player_equipment_inputs();
    std::vector<opendrip::PlayerTagLine> lines;
    for (std::size_t index = 0; index < frame.records.size(); ++index) {
        const auto& input = inputs[index];
        if ((settings.show_armor || settings.show_held) && input && index < equipment.size()) {
            for (const auto& command : opendrip::layout_player_tag_equipment(
                     frame.records[index], frame.settings, equipment[index], settings)) {
                batch.append(command);
            }
        }
        lines.clear();
        opendrip::append_player_tag_text(lines, frame.records[index], frame.settings);
        for (const auto& line : lines) {
            batch.append(line, color_codes);
        }
    }
}

void draw_published_world_glyphs(GameVersion version, const opendrip::FireballWarningCamera& camera,
                                 const opendrip::WorldViewHistory& history,
                                 bool publish, bool drop_labels, bool player_tags,
                                 opendrip::WorldGlyphDrawState draw_state) {
    if (publish) {
        try {
            auto& batch = runtime.world_glyph_build;
            batch.clear();
            if (drop_labels && runtime.item_esp_show_count) {
                runtime.hud.font_state() = {true, true};
                for (const auto& label : runtime.game.collect_dropped_item_labels(history)) {
                    batch.append(label);
                }
            }
            if (player_tags) {
                runtime.hud.font_state() = {true, false};
                append_player_tag_glyphs(batch);
            }
            batch.sort();
            std::swap(runtime.world_glyph_batch, runtime.world_glyph_build);
            ++runtime.world_glyph_publication;
        } catch (const std::bad_alloc&) {
        } catch (const std::length_error&) {
        }
    }
    opendrip::enable_world_depth_test();
    if (runtime.world_glyph_batch.empty()) {
        return;
    }
    opendrip::enable_world_cull_test();
    try {
        if (!runtime.dropped_item_labels_gl) {
            runtime.dropped_item_labels_gl = std::make_unique<opendrip::DroppedItemLabelsGl>();
        }
        const auto [yaw, pitch] = *history.yaw_pitch;
        const opendrip::DroppedItemLabelPose pose{yaw, pitch, yaw, pitch, history.eye_height,
                                                 history.previous_eye_height, version == GameVersion::modern,
                                                 opendrip::host_selection()};
        runtime.dropped_item_labels_gl->draw_world_glyphs(runtime.world_glyph_batch, runtime.world_glyph_publication,
                                                         camera, pose, draw_state);
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

void draw_player_tag_phase14(const PlayerTagFrame& frame, const opendrip::FireballWarningCamera& camera,
                             const opendrip::WorldViewHistory& history, bool compute, bool translucent,
                             JNIEnv* env, const opendrip::PlayerTagLegacyFont* legacy_font) {
    const auto count = runtime.world_box_gl ? runtime.world_box_gl->published_player_count() : 0;
    const bool has_alternate = runtime.game.has_player_overlay_alternate();
    if (!frame.settings.enabled || !has_alternate) {
        return;
    }
    runtime.hud.font_state().linear_coverage = true;
    opendrip::enable_world_depth_test();
    opendrip::enable_world_depth_write();
    const auto paths = opendrip::select_player_tag_phase14_paths(
        frame.records, frame.settings, has_alternate,
        compute, count != 0, runtime.player_tag_cpu_invocations);
    const auto [yaw, pitch] = *history.yaw_pitch;
    const opendrip::PlayerTagView view{
        opendrip::world_frustum(camera.model_view, camera.projection),
        camera.partial, yaw, pitch, history.eye_height, history.previous_eye_height, history.perspective, false,
        camera.eye_height,
    };
    const bool legacy = frame.settings.version < 37;
    if (paths.gpu_backgrounds && !runtime.world_box_gl->draw_gpu_player_tag_backgrounds(camera, translucent)) {
        opendrip::set_world_cull_test(false);
        if (translucent) {
            opendrip::set_world_blend_enabled(true);
            opendrip::set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
        const auto backgrounds = runtime.world_box_gl->player_tag_backgrounds(view, frame.settings, translucent);
        runtime.dropped_item_labels_gl->draw_player_tag_backgrounds(
            backgrounds, camera, opendrip::player_tag_gpu_background_clip_bias, legacy,
            runtime.world_box_gl->player_tag_background_blend(translucent));
    }
    if (paths.immediate_text) {
        opendrip::set_world_blend_enabled(true);
        opendrip::set_world_line_smooth(false);
        std::vector<opendrip::PlayerTagLine> lines;
        std::vector<opendrip::PlayerTagImmediateLine> immediate;
        bool cull_enabled = !paths.gpu_backgrounds;
        opendrip::PlayerTagCpuBackgroundState background_state{
            !(paths.gpu_backgrounds && translucent) && runtime.world_box_gl &&
                runtime.world_box_gl->player_blend_is_premultiplied(),
            runtime.world_box_gl && runtime.world_box_gl->player_boxes_restored_back_cull(),
        };
        for (const auto& record : frame.records) {
            const auto pose = opendrip::layout_player_tag_cpu_pose(record, view, frame.settings);
            if (!pose) {
                continue;
            }
            if (paths.cpu_backgrounds) {
                const auto background = opendrip::layout_player_tag_cpu_background(*pose, record.words,
                                                                                   frame.settings, translucent);
                runtime.dropped_item_labels_gl->draw_player_tag_cpu_background(background, camera, legacy,
                                                                               background_state);
            }
            lines.clear();
            opendrip::append_player_tag_immediate_text(lines, record, frame.settings, pose->host_text);
            if (pose->host_text) {
                opendrip::set_world_blend_enabled(false);
                if (legacy_font) {
                    legacy_font->draw(env, camera, *pose, lines,
                                      {cull_enabled, background_state.cull_back, background_state.premultiplied});
                }
            } else {
                immediate.clear();
                for (const auto& line : lines) {
                    immediate.push_back({line, pose->model});
                }
                // Each custom label selects straight alpha first. A submitted glyph leaves culling on and
                // switches the factors to premultiplied for the next label.
                background_state.premultiplied = runtime.dropped_item_labels_gl->draw_immediate_player_tags(
                    immediate, camera, legacy, runtime.hud.font_state().shadow, background_state.cull_back);
                cull_enabled |= background_state.premultiplied;
            }
        }
    }
    opendrip::enable_world_depth_test();
    opendrip::enable_world_depth_write();
}

void draw_reach_history(JNIEnv* env, GameVersion version, const opendrip::FireballWarningCamera& camera,
                        const OpenDripJvmReachHistoryV1& options, const std::array<int, 2>& physical_size) {
    const bool outline = options.effect_mode == 0;
    opendrip::PositionTrailLayout trail{{options.red, options.green, options.blue, outline ? 1.0f : 0.5f}, {}, outline};
    try {
        if (runtime.game.reach_history_models(env, version, runtime.reach_history, camera.position, trail.boxes)) {
            if (!runtime.world_box_gl) {
                runtime.world_box_gl = std::make_unique<opendrip::WorldBoxGl>(runtime.blur_work);
            }
            const auto logical_size = outline ? world_outline_size(env, version, physical_size) : std::array<float, 2>{};
            runtime.world_box_gl->draw_reach_history(trail, camera, physical_size, logical_size);
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

void draw_player_tracers(JNIEnv* env, GameVersion version, const opendrip::FireballWarningCamera& camera,
                         const opendrip::WorldViewHistory& history, const OpenDripJvmModule3V1& options) {
    const auto& records = runtime.game.player_skeletons();
    if (records.empty()) {
        return;
    }
    try {
        opendrip::LegacyTracerCamera legacy_camera;
        const auto view = runtime.game.player_tracer_view(env, version, camera, history, legacy_setup_tracer_camera,
                                                          legacy_camera);
        if (!view) {
            return;
        }
        const auto settings = module3_render_settings(options);
        std::vector<opendrip::PlayerTracer> tracers;
        tracers.reserve(records.size());
        for (const auto& record : records) {
            if (options.hide_excluded && record.excluded) {
                continue;
            }
            if (const auto tracer = opendrip::layout_player_tracer(opendrip::player_arrow_record(record), *view,
                                                                   settings)) {
                tracers.push_back(*tracer);
            }
        }
        if (!runtime.world_box_gl) {
            runtime.world_box_gl = std::make_unique<opendrip::WorldBoxGl>(runtime.blur_work);
        }
        runtime.world_box_gl->draw_player_tracers(tracers, camera, view->version,
            {&legacy_camera, [](void* context) noexcept { static_cast<opendrip::LegacyTracerCamera*>(context)->restore(); }});
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

bool draw_world_modules(JNIEnv* env, GameVersion version, const opendrip::FireballWarningMatrix* projection,
                        const std::array<int, 2>& physical_size,
                        uint64_t frame_millis, bool trajectory, bool watch_warning, bool watch_beds,
                        std::optional<opendrip::WorldRenderScope>& render,
                        std::optional<opendrip::WorldRasterScope>& raster) {
    const auto [width, height] = physical_size;
    const bool marker = runtime.associated_marker.has_value();
    const auto* blocks = runtime.block_highlights ? &*runtime.block_highlights : nullptr;
    const auto* trail = runtime.position_trail ? &*runtime.position_trail : nullptr;
    const auto* drops = runtime.dropped_items ? &*runtime.dropped_items : nullptr;
    const auto* player_arrows = runtime.module3 ? &*runtime.module3 : nullptr;
    const auto* tags = runtime.player_tags ? &*runtime.player_tags : nullptr;
    const auto* reach_history = runtime.reach_range_settings && runtime.reach_history_settings &&
        runtime.reach_history_settings->show_trail ? &*runtime.reach_history_settings : nullptr;
    const opendrip::HudTextWidthCache::Scope font_widths(runtime.hud_text_widths);
    opendrip::WorldViewHistory history{};
    const bool player_tracers = player_arrows && player_arrows->mode == 0;
    const bool needs_glyphs = drops || tags || !runtime.world_glyph_batch.empty();
    const bool player_overlays = runtime.uses_player_records();
    const auto camera = runtime.game.world_camera(env, version, projection,
                                                  needs_glyphs || player_overlays ? &history : nullptr);
    if (!camera || !camera->has_projection) {
        return false;
    }
    const bool cached_blend_enabled = runtime.game.read_world_blend_enabled(env, version);
    const auto cached_depth = runtime.game.read_world_depth(env, version);
    if (!runtime.legacy_fixed_alpha) {
        runtime.legacy_fixed_alpha = opendrip::fixed_alpha_test_available();
    }
    const bool legacy_fixed_pipeline = version == GameVersion::legacy && *runtime.legacy_fixed_alpha;
    const auto cached_alpha = legacy_fixed_pipeline ? runtime.game.read_legacy_world_alpha(env) : std::nullopt;
    const auto cached_lighting = legacy_fixed_pipeline ? std::optional(runtime.game.read_legacy_world_lighting(env))
                                                       : std::nullopt;
    const auto cached_cull = runtime.game.read_world_cull(env, version);
    raster.emplace(cached_depth, cached_cull, cached_blend_enabled, cached_lighting, cached_alpha);
    if (version == GameVersion::legacy) {
        raster->track_legacy_line_smooth();
    }
    const auto clear_color_cache = legacy_clear_color_cache(env);
    render.emplace(runtime.blur_work, physical_size, runtime.game.main_framebuffer(env),
                   version == GameVersion::legacy ? &clear_color_cache : nullptr);
    raster->begin_textures(runtime.game.read_world_texture_state(env, version), legacy_fixed_pipeline);
    opendrip::set_world_alpha_test(false);
    if (width < 5 || height < 5) {
        raster->leave_texture_unit_selected();
        return false;
    }
    if (watch_warning) {
        runtime.fireball_matrices = opendrip::WorldViewMatrices{camera->model_view, camera->projection};
        runtime.fireball_matrix_context = last_swap_context;
    }
    if (watch_beds) {
        runtime.bed_label_matrices = opendrip::WorldViewMatrices{camera->model_view, camera->projection};
        runtime.bed_label_context = last_swap_context;
    }
    const opendrip::LegacyAlphaPause alpha_test(legacy_fixed_pipeline && !cached_alpha);
    if (player_overlays) {
        runtime.player_overlay_matrices = {camera->model_view, camera->projection};
        runtime.player_overlay_context = wglGetCurrentContext();
    }
    if (runtime.world_box_gl) {
        runtime.world_box_gl->begin_frame(physical_size);
    }
    std::optional<opendrip::PolygonOffsetRestore> block_polygon_offset;
    const bool blocks_deferred = blocks && draw_block_highlights(env, version, *camera, *blocks, physical_size,
                                                                 block_polygon_offset) &&
                                 blocks->effect_mode == 0;
    if (trail) {
        draw_position_trail(env, version, *camera, *trail, physical_size);
    }
    const bool drops_ready = drops && draw_dropped_item_boxes(env, version, *camera, *drops, physical_size);
    const bool player_render_ready = player_overlays && runtime.game.player_render_ready(env);
    if (player_render_ready) {
        opendrip::set_world_texture_enabled(false);
        opendrip::enable_world_cull_test();
        opendrip::set_world_lighting(false);
        opendrip::set_world_blend_enabled(false);
        opendrip::set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        opendrip::enable_world_depth_test();
        opendrip::enable_world_depth_write();
        opendrip::set_world_alpha_function(GL_GEQUAL, 0.1f);
    }
    std::optional<opendrip::LocalFrame> tag_font_refs;
    opendrip::PlayerTagLegacyFont legacy_font;
    const opendrip::PlayerTagLegacyFont* host_font = nullptr;
    std::optional<opendrip::PlayerTagGpuPublication> tag_publication;
    if (tags) {
        try {
            if (version == GameVersion::legacy && tags->legacy_host_text) {
                tag_font_refs.emplace(env, 24);
                if (*tag_font_refs && runtime.game.bind_player_tag_legacy_font(env, legacy_font)) {
                    host_font = &legacy_font;
                }
            }
            prepare_player_tag_frame(runtime.player_tag_frame, *tags, env, host_font);
            tag_publication.emplace(opendrip::PlayerTagGpuPublication{
                runtime.player_tag_frame.records, runtime.player_tag_frame.settings,
            });
        } catch (const std::bad_alloc&) {
        } catch (const std::length_error&) {
        }
    }
    const bool world_glyphs = world_glyphs_supported();
    std::optional<opendrip::PlayerTagGpuDraw> tag_draw;
    if (world_glyphs && tag_publication && history.yaw_pitch) {
        const auto [yaw, pitch] = *history.yaw_pitch;
        if (std::isfinite(yaw) && std::isfinite(pitch)) {
            tag_draw = opendrip::PlayerTagGpuDraw{
                yaw, pitch, runtime.player_tag_frame.settings.range_limit, tags->translucent_background != 0,
            };
        }
    }
    const bool boxes_deferred = player_overlays &&
        draw_player_overlays(env, version, *camera, history, physical_size, player_render_ready,
                             tag_publication ? &*tag_publication : nullptr,
                             tag_draw ? &*tag_draw : nullptr);
    if (player_render_ready && tag_publication && history.yaw_pitch) {
        try {
            if (!runtime.dropped_item_labels_gl) {
                runtime.dropped_item_labels_gl = std::make_unique<opendrip::DroppedItemLabelsGl>();
            }
            draw_player_tag_phase14(runtime.player_tag_frame, *camera, history, world_glyphs,
                                    tags->translucent_background != 0, env, host_font);
        } catch (const std::bad_alloc&) {
        } catch (const std::length_error&) {
        }
    }
    if (player_tracers && player_render_ready) {
        draw_player_tracers(env, version, *camera, history, *player_arrows);
    }
    if (reach_history && !runtime.hud_panel.unread.panel_open && world_window_is_foreground() &&
        runtime.game.hud_view(env) == opendrip::HudView::game) {
        draw_reach_history(env, version, *camera, *reach_history, physical_size);
    }
    if (trajectory || marker) {
        const bool restore_cull = runtime.world_box_gl && runtime.world_box_gl->player_boxes_restored_back_cull();
        GLint cull_face = GL_BACK;
        if (restore_cull) {
            glGetIntegerv(GL_CULL_FACE_MODE, &cull_face);
            glCullFace(GL_BACK);
        }
        if (trajectory) {
            draw_trajectory(env, version, *camera, frame_millis);
        }
        if (marker) {
            draw_associated_marker(env, version, *camera, frame_millis);
        }
        if (restore_cull) {
            glCullFace(static_cast<GLenum>(cull_face));
        }
    }
    if (runtime.world_box_gl && (blocks_deferred || drops_ready || boxes_deferred)) {
        const float strength = blocks_deferred ? blocks->effect_strength
                             : drops_ready && drops->effect_mode == 0 ? drops->effect_strength
                             : boxes_deferred ? runtime.player_boxes.effect_strength : drops->effect_strength;
        runtime.world_box_gl->present(strength, physical_size);
    }
    if (world_glyphs && needs_glyphs && history.yaw_pitch) {
        // Glyphs inherit depth writes from the preceding world draws. A box pass also leaves BACK culling.
        const bool boxed = runtime.world_box_gl && runtime.world_box_gl->player_boxes_restored_back_cull();
        draw_published_world_glyphs(version, *camera, history, phase1_advanced && (!tags || tag_publication),
                                    drops != nullptr, tags != nullptr, {boxed, false, true});
    } else if (world_glyphs) {
        // The shared glyph draw entry enables the test even for an empty batch.
        opendrip::enable_world_depth_test();
    }
    return true;
}

void world_depth_cleared(JNIEnv* env, GameVersion version) {
    if (!saw_world_depth_clear && last_swap_context && wglGetCurrentContext() == last_swap_context) {
        // Subsequent clears can still see the hand's perspective matrix.
        saw_world_depth_clear = true;
        if (env && !in_runtime_callback && !env->ExceptionCheck()) {
            std::unique_lock lock(runtime_mutex, std::try_to_lock);
            if (lock && runtime.mode != Mode::idle && runtime.mode != Mode::stopping && runtime.version == version) {
                const RuntimeCallback callback;
                const HostSampleScope host_samples(env);
                const auto frame_millis = input_wall_millis();
                const auto gui_tick = runtime.game.hud_gui_tick(env);
                const bool stage2_changed = update_stage2_tick(gui_tick);
                const auto depth_tick = gui_tick.value_or(0);
                const bool depth_stage2_changed = std::exchange(runtime.stage2_depth_gui_tick, depth_tick) != depth_tick;
                std::optional<float> stage2_partial;
                if (depth_stage2_changed) {
                    runtime.game.rebuild_world_frame(env, version, window_allows_input());
                    stage2_partial = runtime.game.frame_partial(env, version);
                    advance_panel_phase2(env, world_window());
                }
                hud_depth_sample = ++next_hud_depth_sample;
                runtime.stage2_depth_sample = hud_depth_sample;
                const bool watch_warning = runtime.active_fireball_warning() != nullptr;
                const auto* trajectory_settings = runtime.active_trajectory();
                const bool watch_reach_history = runtime.reach_range_settings && runtime.reach_history_settings;
                opendrip::FireballWarningMatrix projection;
                const bool world_overlays = runtime.associated_marker || runtime.block_highlights || runtime.dropped_items ||
                                            runtime.uses_player_records() || runtime.position_trail ||
                                            (watch_reach_history && runtime.reach_history_settings->show_trail);
                if (trajectory_settings || world_overlays || watch_warning || stage2_changed || depth_stage2_changed) {
                    sample_world_modules(env, version, true, stage2_changed, depth_stage2_changed, frame_millis,
                                         stage2_partial);
                }
                if (!runtime.game.world_frame_available()) {
                    return;
                }
                const bool watch_beds = runtime.bed_labels && runtime.bed_labels->enabled;
                if (world_overlays || trajectory_settings || watch_warning || watch_beds) {
                    opendrip::WorldDepthRestore depth;
                    std::optional<opendrip::WorldRenderScope> render;
                    std::optional<opendrip::WorldRasterScope> raster;
                    bool completed_render_pass = false;
                    if (runtime.game.world_draw_ready()) {
                        const bool has_projection = version == GameVersion::modern &&
                                                    runtime.game.capture_warning_projection(env, projection);
                        const auto physical_size = runtime.hud.physical_size(env, hud_display_dimension);
                        completed_render_pass = draw_world_modules(env, version, has_projection ? &projection : nullptr,
                                                                   physical_size, frame_millis, trajectory_settings != nullptr,
                                                                   watch_warning, watch_beds, render, raster);
                    }
                    if (completed_render_pass) {
                        opendrip::prepare_world_depth_clear();
                        opendrip::set_world_alpha_test(true);
                        raster->finish_textures();
                        if (const auto& cached = raster->blend()) {
                            runtime.game.publish_world_blend(env, *cached);
                        }
                        if (const auto& cached = raster->depth(); cached && runtime.game.publish_world_depth(env, *cached)) {
                            depth.keep_current_state();
                        }
                        runtime.game.publish_world_cull(env);
                        if (const auto& cached = raster->alpha()) {
                            runtime.game.publish_legacy_world_alpha(env, *cached);
                        }
                        if (const auto& cached = raster->lighting()) {
                            runtime.game.publish_legacy_world_lighting(env, *cached);
                        }
                        render->publish_clear_values();
                        if (const auto& cached = raster->textures()) {
                            runtime.game.publish_world_texture_state(env, *cached);
                        }
                        render->restore_main_framebuffer(true);
                    }
                    glClear(GL_DEPTH_BUFFER_BIT);
                }
            }
        }
    }
}

void legacy_view_clear(JNIEnv* env, jint mask) {
    if (!view_pass_active && !view_override_live.load(std::memory_order_relaxed)) {
        return;
    }
    constexpr jint world_begin = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
    if ((mask != world_begin && mask != GL_DEPTH_BUFFER_BIT) || !env || env->ExceptionCheck() ||
        in_runtime_callback || !last_swap_context || wglGetCurrentContext() != last_swap_context) {
        return;
    }
    std::unique_lock lock(runtime_mutex, std::defer_lock);
    if (view_pass_active) {
        lock.lock();
    } else if (!lock.try_lock()) {
        return;
    }
    if (!runtime.view_override_ti || !runtime.game.view_override_active()) {
        return;
    }
    std::array<jvmtiFrameInfo, 4> frames{};
    jint count = 0;
    if (runtime.view_override_ti->GetStackTrace(nullptr, 0, static_cast<jint>(frames.size()), frames.data(), &count) !=
            JVMTI_ERROR_NONE ||
        count != static_cast<jint>(frames.size()) || frames.back().method != runtime.game.view_override_world_pass()) {
        return;
    }
    const RuntimeCallback callback;
    if (mask == world_begin && runtime.mode != Mode::stopping) {
        const auto distance = runtime.view_distance ? &*runtime.view_distance : nullptr;
        const bool configured = runtime.freelook_enabled && runtime.view_override.virtual_key != 0;
        const auto window = requested_view_window();
        runtime.game.begin_view_override_pass(env, window && view_window.window() == window, configured, distance);
    } else {
        runtime.game.end_view_override_pass();
    }
    publish_view_state();
}

bool legacy_gl_context(JNIEnv* env) {
    return last_swap_context && !in_runtime_callback && env && !env->ExceptionCheck() &&
           wglGetCurrentContext() == last_swap_context;
}

opendrip::Module14RenderOptions module14_render_options(const OpenDripJvmModule14V1& settings) {
    const auto& roster = runtime.hud_radar_roster.settings;
    const auto& policy = runtime.hud_radar_policy;
    return {
        settings.polygon_offset != 0, settings.tint != 0, roster.tint_members != 0, policy.tint_teammates != 0,
        {settings.visible_red, settings.visible_green, settings.visible_blue},
        {settings.occluded_red, settings.occluded_green, settings.occluded_blue},
        {roster.red, roster.green, roster.blue},
        {policy.teammate_red, policy.teammate_green, policy.teammate_blue},
        {policy.entity_red, policy.entity_green, policy.entity_blue},
    };
}

template<class Callback>
void dispatch_module14_gl(JNIEnv* env, Callback callback) {
    if (!module14_requested.load(std::memory_order_relaxed) || !legacy_gl_context(env)) {
        return;
    }
    const std::unique_lock lock(runtime_mutex, std::try_to_lock);
    if (!lock || !runtime.module14_settings || runtime.mode == Mode::stopping ||
        runtime.version != GameVersion::legacy || (runtime.module14_context && runtime.module14_context != last_swap_context)) {
        return;
    }
    const RuntimeCallback guard;
    runtime.module14_context = last_swap_context;
    callback(*runtime.module14_settings);
}

void collect_module14_records(JNIEnv* env, const OpenDripJvmModule14V1& settings) {
    try {
        const auto* exclusions = runtime.player_exclusion_settings.enabled ? &runtime.player_exclusions : nullptr;
        const auto associated = settings.highlight_associated ? associated_entity_id(true) : -1;
        std::vector<opendrip::Module14Record> records;
        if (runtime.game.sample_module14_entities(env, GameVersion::legacy, runtime.hud_radar_policy,
                runtime.hud_radar_roster, exclusions, settings.hide_excluded != 0, associated, records)) {
            for (const auto& record : records) {
                runtime.module14.remember(record);
            }
        }
    } catch (const std::bad_alloc&) {
        runtime.module14.deactivate(module14_host);
    } catch (const std::length_error&) {
        runtime.module14.deactivate(module14_host);
    }
}

bool legacy_camera_stack(jmethodID replay = nullptr) {
    if (!runtime.view_override_ti || runtime.mode == Mode::stopping || !runtime.game.view_override_rendering()) {
        return false;
    }
    std::array<jvmtiFrameInfo, 6> frames{};
    const jint depth = replay ? 5 : static_cast<jint>(frames.size());
    jint count = 0;
    return runtime.view_override_ti->GetStackTrace(nullptr, 0, depth, frames.data(), &count) == JVMTI_ERROR_NONE &&
           count == depth && frames[3].method == runtime.game.view_override_orient() &&
           (replay ? frames[4].method == replay : frames.back().method == runtime.game.view_override_world_pass());
}

void legacy_setup_tracer_camera(JNIEnv* env, jobject renderer, jmethodID setup_camera, jfloat partial) {
    opendrip::set_world_texture_enabled(false);
    if (!runtime.view_override_ti || !runtime.game.view_override_active()) {
        env->CallVoidMethod(renderer, setup_camera, partial, jint{0});
        return;
    }
    // The depth-clear callback owns runtime_mutex until the nested Java setup returns.
    const auto previous = std::exchange(replay_camera_method, setup_camera);
    runtime.game.replay_view_override_camera(env, renderer, setup_camera, partial);
    replay_camera_method = previous;
}

bool legacy_replay_stack(JNIEnv* env) {
    return env && !env->ExceptionCheck() && last_swap_context && wglGetCurrentContext() == last_swap_context &&
           legacy_camera_stack(replay_camera_method);
}

void apply_view_translation(LegacyTranslate forward, JNIEnv* env, jclass type,
                            jfloat x, jfloat y, jfloat z, jlong function) {
    const auto match = runtime.game.match_view_translation(x, y, z);
    if (match.sync_renderer) {
        const RuntimeCallback callback;
        runtime.game.sync_view_renderer(env);
    }
    if (runtime.view_distance && match.correction && std::isfinite(match.correction->display_z)) {
        forward(env, type, 0, 0, match.correction->undo_z, function);
        forward(env, type, 0, 0, match.correction->display_z, function);
    }
}

void apply_view_rotation(LegacyRotate forward, JNIEnv* env, jclass type, jfloat angle, jfloat x, jfloat y, jlong function) {
    const RuntimeCallback callback;
    const auto match = runtime.game.match_view_rotation(env, angle, x, y);
    if (match) {
        const bool pitch = match->axis == opendrip::ViewRotationAxis::pitch;
        forward(env, type, match->undo_angle, pitch, !pitch, 0, function);
        const auto display = runtime.game.update_view_display(env, match->axis, runtime.view_override.clamp_pitch != 0);
        runtime.game.sync_view_renderer(env, match->axis);
        forward(env, type, match->display_angle(display), pitch, !pitch, 0, function);
    }
}

void JNICALL legacy_view_translate(JNIEnv* env, jclass type, jfloat x, jfloat y, jfloat z, jlong function) {
    const auto forward = legacy_translate_forward.load();
    forward(env, type, x, y, z, function);
    if (replay_camera_method) {
        if (runtime.game.needs_view_translation(x, y, z) && legacy_replay_stack(env)) {
            apply_view_translation(forward, env, type, x, y, z, function);
        }
        return;
    }
    dispatch_module14_gl(env, [&](const auto&) { runtime.module14.translate(x, y, z); });
    const bool marker = x == 8 && y == 8 && z == 8;
    if ((!view_pass_active && (!marker || !view_override_live.load(std::memory_order_relaxed))) ||
        !legacy_gl_context(env)) {
        return;
    }
    const std::lock_guard lock(runtime_mutex);
    if (runtime.game.view_override_active() && runtime.mode != Mode::stopping &&
        (marker || (runtime.game.needs_view_translation(x, y, z) && legacy_camera_stack()))) {
        apply_view_translation(forward, env, type, x, y, z, function);
    }
}

void JNICALL legacy_view_rotate(JNIEnv* env, jclass type, jfloat angle, jfloat x, jfloat y, jfloat z, jlong function) {
    const auto forward = legacy_rotate_forward.load();
    forward(env, type, angle, x, y, z, function);
    if (x != 1 && y != 1) {
        return;
    }
    if (replay_camera_method) {
        if (runtime.game.needs_view_rotation(x, y) && legacy_replay_stack(env)) {
            apply_view_rotation(forward, env, type, angle, x, y, function);
        }
        return;
    }
    if (!view_pass_active || !legacy_gl_context(env)) {
        return;
    }
    const std::lock_guard lock(runtime_mutex);
    if (runtime.game.needs_view_rotation(x, y) && legacy_camera_stack()) {
        apply_view_rotation(forward, env, type, angle, x, y, function);
    }
}

void JNICALL legacy_model_scale(JNIEnv* env, jclass type, jfloat x, jfloat y, jfloat z, jlong function) {
    legacy_scale_forward.load()(env, type, x, y, z, function);
    dispatch_module14_gl(env, [&](const auto& settings) {
        runtime.module14.scale(x, y, z, module14_render_options(settings), module14_host);
    });
}

void reapply_module14_after_color(JNIEnv* env) {
    dispatch_module14_gl(env, [](const auto& settings) {
        runtime.module14.reapply_tint(module14_render_options(settings), module14_host);
    });
}

void JNICALL legacy_model_color3(JNIEnv* env, jclass type, jfloat r, jfloat g, jfloat b, jlong function) {
    legacy_color3_forward.load()(env, type, r, g, b, function);
    reapply_module14_after_color(env);
}

void JNICALL legacy_model_color4(JNIEnv* env, jclass type, jfloat r, jfloat g, jfloat b, jfloat a, jlong function) {
    legacy_color4_forward.load()(env, type, r, g, b, a, function);
    reapply_module14_after_color(env);
}

void JNICALL legacy_model_enable(JNIEnv* env, jclass type, jint capability, jlong function) {
    if (capability == GL_FOG || capability == GL_CULL_FACE) {
        dispatch_module14_gl(env, [&](const auto& settings) {
            if (runtime.module14.enable(static_cast<uint32_t>(capability), module14_host)) {
                collect_module14_records(env, settings);
            }
        });
    }
    legacy_enable_forward.load()(env, type, capability, function);
}

void JNICALL legacy_model_disable(JNIEnv* env, jclass type, jint capability, jlong function) {
    if (capability == GL_BLEND) {
        dispatch_module14_gl(env, [&](const auto& settings) {
            runtime.module14.disable(static_cast<uint32_t>(capability), opendrip::host_selection(), module14_render_options(settings), module14_host);
        });
    }
    legacy_disable_forward.load()(env, type, capability, function);
}

void JNICALL legacy_world_clear(JNIEnv* env, jclass type, jint mask, jlong function) {
    legacy_clear_forward.load()(env, type, mask, function);
    legacy_view_clear(env, mask);
    if (mask == GL_DEPTH_BUFFER_BIT) {
        world_depth_cleared(env, GameVersion::legacy);
    }
}

void JNICALL modern_world_clear(JNIEnv* env, jclass type, jint mask) {
    modern_clear_forward.load()(env, type, mask);
    if (mask == GL_DEPTH_BUFFER_BIT) {
        world_depth_cleared(env, GameVersion::modern);
    }
}

void world_texture_bound(JNIEnv* env, GameVersion version, jint target) {
    if (target != GL_TEXTURE_2D || saw_phase1_texture ||
        !env || env->ExceptionCheck() || in_runtime_callback ||
        !last_swap_context || wglGetCurrentContext() != last_swap_context) {
        return;
    }
    std::unique_lock lock(runtime_mutex, std::try_to_lock);
    if (!lock || runtime.mode == Mode::idle || runtime.mode == Mode::stopping || runtime.version != version) {
        return;
    }
    const RuntimeCallback callback;
    const HostSampleScope host_samples(env);
    saw_phase1_texture = true;
    bool frame_available = false;
    const auto* reach = runtime.reach_range_settings ? &*runtime.reach_range_settings : nullptr;
    const bool watch_interaction_delays = runtime.fast_break || runtime.fast_place;
    const auto tick = runtime.game.world_texture_tick(env, reach ? &frame_available : nullptr);
    const auto previous_tick = std::exchange(runtime.phase1_gui_tick, tick.value_or(0));
    phase1_advanced = tick && *tick != previous_tick;
    if (phase1_advanced && version == GameVersion::modern) {
        runtime.game.advance_world_eye(env);
    }
    const bool module38_tick_changed = runtime.module38_options && phase1_advanced;
    const auto phase_one_millis = module38_tick_changed ? input_wall_millis() : 0;
    const bool blocking_axe_enabled = runtime.blocking_axe_enabled();
    const bool allowed = (runtime.secondary_policy || blocking_axe_enabled || runtime.mushroom_stew) &&
                         !runtime.hud_panel.unread.panel_open && world_window_is_foreground();
    std::optional<bool> frame_sprinting;
    if (runtime.module1_options && phase1_advanced) {
        runtime.module1_tick = *tick;
        const bool interactable = !runtime.hud_panel.unread.panel_open && world_window_is_foreground();
        try {
            runtime.game.sample_module1(env, version, *runtime.module1_options, runtime.module1, runtime.module35,
                associated_entity_id(true, false), interactable, runtime.window_route, frame_sprinting);
        } catch (const std::bad_alloc&) {
        } catch (const std::length_error&) {
        }
    }
    if (runtime.secondary_policy && (phase1_advanced || !tick)) {
        auto policy = *runtime.secondary_policy;
        policy.blocking_axe_active = runtime.blocking_axe && runtime.game.blocking_axe_active();
        if (reach && policy.selection.use_reach) {
            policy.selection.reach = runtime.reach_range.published_range();
        }
        const auto* exclusions = policy.selection.exclude_classified_players && runtime.player_exclusion_settings.enabled
            ? &runtime.player_exclusions : nullptr;
        const bool manual_attack = policy.require_manual_attack_idle && GetAsyncKeyState(VK_LBUTTON) < 0;
        auto* window_events = runtime.secondary_window_actions && !runtime.secondary_release_pending &&
            runtime.window_route.window() == world_window() ? &runtime.window_events : nullptr;
        bool secondary_pressed = false;
        try {
            runtime.game.sample_secondary_association(env, version, policy, tick, runtime.hud_radar_policy,
                runtime.hud_radar_roster, exclusions, allowed, manual_attack, runtime.tracked_association.published_id(),
                runtime.trajectory_hit_id, runtime.secondary_association, runtime.module35, frame_sprinting, window_events,
                runtime.window_route, &secondary_pressed);
            if (secondary_pressed) runtime.secondary_activity.publish(input_wall_millis());
        } catch (const std::bad_alloc&) {
            runtime.secondary_association.clear_frame();
        } catch (const std::length_error&) {
            runtime.secondary_association.clear_frame();
        }
    }
    if (runtime.module7_settings && phase1_advanced) {
        runtime.module7_tick = *tick;
        try {
            runtime.game.sample_module7_phase_one(env, version, runtime.module7,
                !runtime.hud_panel.unread.panel_open && world_window_is_foreground());
        } catch (const std::bad_alloc&) {
            runtime.module7.phase_one({});
        } catch (const std::length_error&) {
            runtime.module7.phase_one({});
        }
    }
    if (blocking_axe_enabled && (phase1_advanced || !tick)) {
        const auto* options = runtime.blocking_axe ? &*runtime.blocking_axe : nullptr;
        const auto* buckets = runtime.blocking_axe_buckets && runtime.window_route.available()
            ? &*runtime.blocking_axe_buckets : nullptr;
        const auto* selection = runtime.blocking_axe_selection ? &*runtime.blocking_axe_selection : nullptr;
        const auto* exclusions = options && options->exclude_classified && runtime.player_exclusion_settings.enabled
            ? &runtime.player_exclusions : nullptr;
        try {
            runtime.game.sample_blocking_axe(env, version, tick, options, buckets, selection,
                                             runtime.blocking_axe_hold_duration_ms, runtime.window_events,
                                             runtime.hud_radar_policy, runtime.hud_radar_roster, exclusions, allowed,
                                             runtime.module39.blocks_axe_switch());
        } catch (const std::bad_alloc&) {
            runtime.game.reset_blocking_axe();
        } catch (const std::length_error&) {
            runtime.game.reset_blocking_axe();
        }
    }
    if (runtime.mushroom_stew && (phase1_advanced || !tick)) {
        const auto& settings = *runtime.mushroom_stew;
        try {
            runtime.game.sample_mushroom_stew(env, version, settings.options, settings.include_axe,
                                             allowed && runtime.window_route.available(), runtime.window_events,
                                             runtime.module39.scheduled_bindings());
        } catch (const std::bad_alloc&) {
            runtime.game.reset_mushroom_stew();
        } catch (const std::length_error&) {
            runtime.game.reset_mushroom_stew();
        }
    }
    if (runtime.module13_options && phase1_advanced) {
        runtime.module13_tick = *tick;
        sample_module13(env, version, &*runtime.module13_options);
    }
    if (watch_interaction_delays && phase1_advanced) {
        const auto* fast_break = runtime.fast_break ? &*runtime.fast_break : nullptr;
        const auto* fast_place = runtime.fast_place ? &*runtime.fast_place : nullptr;
        try {
            runtime.game.sample_interaction_delays(env, version, fast_break, fast_place,
                runtime.module39.blocks_axe_switch(), runtime.interaction_delays);
        } catch (const std::bad_alloc&) {
        } catch (const std::length_error&) {
        }
    }
    if (runtime.module26_settings && phase1_advanced) {
        runtime.module26_tick = *tick;
        const auto& settings = *runtime.module26_settings;
        try {
            runtime.game.sample_module26(env, version, settings.options, runtime.module26,
                settings.splash_effect_substring, !runtime.hud_panel.unread.panel_open && world_window_is_foreground(),
                runtime.window_events, runtime.window_route);
        } catch (const std::bad_alloc&) {
            reset_module26();
        } catch (const std::length_error&) {
            reset_module26();
        }
    } else if (runtime.module26_settings && !tick && runtime.module26_tick != 0) {
        runtime.module26_tick = 0;
        reset_module26();
    }
    if (const auto& options = runtime.module28_options; options && phase1_advanced) {
        const auto window = world_window();
        if (runtime.module28_window != window) {
            reset_module28();
            runtime.module28_window = window;
        }
        runtime.game.sample_module28(env, version, *options, runtime.module28, module28_buttons(window));
    }
    // Stage 1 dispatch calls the association before the range producer.
    if (reach && phase1_advanced) {
        runtime.reach_range_tick = *tick;
        const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        runtime.reach_range.on_phase1(static_cast<uint64_t>(now), frame_available, true,
                                      reach->minimum, reach->maximum);
        if (const auto& history = runtime.reach_history_settings) {
            const auto* roster = history->exclude_listed ? &runtime.hud_radar_roster.members : nullptr;
            const auto* exclusions = history->exclude_classified_players && runtime.player_exclusion_settings.enabled
                ? &runtime.player_exclusions : nullptr;
            try {
                runtime.game.refresh_reach_history(env, version, *history, runtime.hud_radar_policy,
                    roster, exclusions, runtime.reach_range.sampled_range(), runtime.reach_require_chase,
                    runtime.reach_history);
            } catch (const std::bad_alloc&) {
                runtime.reach_history.clear();
            } catch (const std::length_error&) {
                runtime.reach_history.clear();
            }
        }
        if (frame_available && runtime.reach_hit_policy) {
            const auto* history = runtime.reach_history_settings ? &runtime.reach_history : nullptr;
            try {
                runtime.game.refresh_reach_hit(env, version, *runtime.reach_hit_policy,
                    runtime.reach_range.sampled_range(), history, runtime.reach_hit_state);
            } catch (const std::bad_alloc&) {
            } catch (const std::length_error&) {
            }
        }
    }
    if (runtime.module35_enabled && phase1_advanced) {
        runtime.module35_tick = *tick;
        sample_module35(env, version, !runtime.hud_panel.unread.panel_open && world_window_is_foreground(), false,
                        &frame_sprinting);
    }
    if (runtime.module36_options && phase1_advanced) {
        runtime.module36_tick = *tick;
        sample_module36(env, version, false);
    }
    if (module38_tick_changed) {
        runtime.module38_tick = *tick;
        const auto last_attack = runtime.secondary_policy && runtime.secondary_activity.published() != 0
            ? std::optional(runtime.secondary_activity.published()) : std::nullopt;
        try {
            runtime.game.sample_module38(env, version, *runtime.module38_options, runtime.module38,
                phase_one_millis, last_attack,
                !runtime.hud_panel.unread.panel_open && world_window_is_foreground(), runtime.window_route);
        } catch (const std::bad_alloc&) {
            runtime.window_route.clear_jump();
        } catch (const std::length_error&) {
            runtime.window_route.clear_jump();
        }
    } else if (runtime.module38_options && !tick && runtime.module38_tick != 0) {
        runtime.module38_tick = 0;
        runtime.window_route.clear_jump();
    }
    if (runtime.module39.enabled() && (phase1_advanced || !tick)) {
        sample_input_phase(env, version, opendrip::Module39Stage::one, 0.0, true, tick);
    }
    if (runtime.module44_options && phase1_advanced) {
        runtime.module44_tick = *tick;
        const auto& options = *runtime.module44_options;
        try {
            runtime.game.sample_module44(env, version, options, runtime.module44,
                !runtime.hud_panel.unread.panel_open && world_window_is_foreground());
        } catch (const std::bad_alloc&) {
            runtime.module44.phase_one(options, {}, {});
        } catch (const std::length_error&) {
            runtime.module44.phase_one(options, {}, {});
        }
    } else if (runtime.module44_options && !tick && runtime.module44_tick != 0) {
        runtime.module44_tick = 0;
        const auto& options = *runtime.module44_options;
        runtime.module44.phase_one(options, {}, {});
    }
}

void JNICALL legacy_world_texture(JNIEnv* env, jclass type, jint target, jint texture, jlong function) {
    world_texture_bound(env, GameVersion::legacy, target);
    legacy_texture_forward.load()(env, type, target, texture, function);
}

void JNICALL modern_world_texture(JNIEnv* env, jclass type, jint target, jint texture) {
    world_texture_bound(env, GameVersion::modern, target);
    modern_texture_forward.load()(env, type, target, texture);
}

bool watermark_enabled_by_environment() {
    wchar_t value[2]{};
    return GetEnvironmentVariableW(L"OPENDRIP_WATERMARK", value, 2) != 1 || value[0] != L'0';
}

std::shared_ptr<opendrip::NioSocketWork> make_nio_socket_work();

int start(JavaVM* vm, GameVersion version, bool enabled) {
    JNIEnv* env = nullptr;
    jvmtiEnv* ti = nullptr;
    const auto jni = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (jni == JNI_EDETACHED) {
        return OPENDRIP_WRONG_THREAD;
    }
    if (jni != JNI_OK || env->ExceptionCheck() ||
        vm->GetEnv(reinterpret_cast<void**>(&ti), JVMTI_VERSION_1_2) != JNI_OK) {
        return OPENDRIP_HOST_FAILURE;
    }
    const auto& binding = version == GameVersion::legacy ? legacy : modern;
    const auto wrapper = version == GameVersion::legacy ? reinterpret_cast<void*>(&legacy_swap)
                                                        : reinterpret_cast<void*>(&modern_invoke);
    bool installed = false;
    {
        const opendrip::LoadedClasses classes(env, ti);
        const auto type = classes.find(binding.class_name);
        if (has_native_method(env, ti, type, binding) && runtime.game.bind(env, ti, classes, version)) {
            runtime.native_class = static_cast<jclass>(env->NewGlobalRef(type));
            if (!opendrip::clear_jni_error(env) && runtime.native_class && prepare_forward(version) &&
                retain_callback_module()) {
                installed = register_method(env, type, binding, wrapper);
            }
        }
        if (installed) {
            install_world_clear(env, ti, classes, version);
            install_world_texture(env, ti, classes, version);
            if (version == GameVersion::legacy && runtime.clear_native_class) {
                runtime.view_translate_installed = install_legacy_gl_method(env, ti, legacy_translate,
                    "Java_org_lwjgl_opengl_GL11_nglTranslatef", legacy_translate_forward, &legacy_view_translate);
                install_module14_methods(env, ti);
                if (runtime.game.view_override_world_pass() && runtime.game.view_override_orient()) {
                    runtime.view_rotate_installed = install_legacy_gl_method(env, ti, legacy_rotate,
                        "Java_org_lwjgl_opengl_GL11_nglRotatef", legacy_rotate_forward, &legacy_view_rotate);
                    if (runtime.view_translate_installed && runtime.view_rotate_installed) {
                        runtime.view_override_ti = ti;
                    }
                }
            }
        }
    }
    if (!runtime.view_override_ti) {
        ti->DisposeEnvironment();
    }
    if (!installed) {
        env->DeleteGlobalRef(runtime.native_class);
        runtime.game.release(env);
        runtime = {};
        return OPENDRIP_HOST_FAILURE;
    }
    runtime.version = version;
    runtime.hud_watermark = watermark_enabled_by_environment();
    if (runtime.hud_watermark) {
        runtime.hud_settings.rounded = 1;
        runtime.hud_settings.show_notices = 1;
        runtime.hud_header_options = {sizeof(runtime.hud_header_options), 1, 1, 1, 0};
        runtime.hud_enabled = true;
        runtime.hud_panel.enabled_override = false;
        // The default-on HUD is the initial state, not a user-triggered module change.
        runtime.observed_modules[24].enabled = true;
        runtime.notified_modules[24] = true;
    }
    runtime.self_status_enabled = [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"OPENDRIP_SELF_STATUS", value, 2) != 1 || value[0] != L'0';
    }();
    runtime.status_host_owned = false;
    runtime.mode = enabled ? Mode::on : Mode::off;
    // Optional: bind the running SocketDispatcher natives. Missing nio.dll or
    // an uninitialized dispatcher leaves the client otherwise usable.
    try {
        runtime.nio_source = std::make_unique<opendrip::JvmtiNioSocketSource>(*vm);
        runtime.nio_source->start_on_attach();
        runtime.nio_source->set_work(make_nio_socket_work());
    } catch (...) {
        if (runtime.nio_source) {
            if (env) {
                runtime.nio_source->release_work(*env);
            }
            runtime.nio_source->shutdown();
            runtime.nio_source.reset();
        }
    }
    runtime.control_session = ++control_next_session;
    const auto start_ns = frame_clock_ns();
    runtime.game.seed_blocking_axe_buckets(static_cast<uint32_t>(start_ns));
    runtime.game.seed_mushroom_stew(static_cast<uint32_t>(start_ns));
    runtime.module15_random.seed(static_cast<uint32_t>(start_ns));
    runtime.module33_random.seed(static_cast<uint32_t>(start_ns ^ (start_ns >> 32)));
    runtime.secondary_association.seed(static_cast<uint32_t>(start_ns));
    auto turn_entropy = static_cast<uint32_t>(start_ns);
    auto totem_entropy = turn_entropy;
    auto lag_range_entropy = static_cast<uint32_t>(start_ns >> 32);
    try {
        std::random_device entropy;
        turn_entropy = static_cast<uint32_t>(entropy());
        totem_entropy = static_cast<uint32_t>(entropy());
        lag_range_entropy = static_cast<uint32_t>(entropy());
    } catch (const std::exception&) {
    }
    runtime.game.seed_offhand_totem(totem_entropy);
    runtime.lag_range_random.seed(lag_range_entropy);
    const auto horizontal_turn_seed = static_cast<uint32_t>(input_wall_millis() % 0xffffffffULL);
    const auto vertical_turn_seed = static_cast<uint32_t>(input_wall_millis() % 0xffffffffULL);
    runtime.tracked_association.seed_turn(turn_entropy, horizontal_turn_seed, vertical_turn_seed);
    runtime.reach_range.seed(static_cast<uint32_t>(start_ns ^ (start_ns >> 32)));
    publish_self_status(1, "Injected successfully");
    return OPENDRIP_OK;
}

int active_status() {
    if (runtime.mode == Mode::idle) {
        return OPENDRIP_NOT_STARTED;
    }
    return runtime.mode == Mode::stopping ? OPENDRIP_BUSY : OPENDRIP_OK;
}

opendrip::NativeIoQuery native_io_query(bool hold_trail_reads = false) {
    opendrip::NativeIoQuery query;
    query.input_allowed = runtime.native_input_allowed;
    query.hold_trail_reads = hold_trail_reads || runtime.fake_lag_bidirectional;
    if (runtime.backtrack) {
        query.read_gate = &runtime.native_read_gate;
    }
    if (runtime.position_trail) {
        query.trail = &runtime.position_trail_capture;
        query.trail_settings = runtime.position_trail->capture;
        query.trail_settings.alternate_sampling = runtime.position_trail_policy.alternate != 0;
        query.trail_delay_millis = runtime.position_trail_policy.delay_millis;
    }
    if (runtime.lag_range) {
        query.range = &runtime.write_delay;
        query.range_delay_millis = runtime.lag_range->delay_millis;
    }
    return query;
}

namespace {
thread_local opendrip::NioSocketForwarder* nio_forward = nullptr;

struct NioForwardScope {
    opendrip::NioSocketForwarder* previous;
    explicit NioForwardScope(opendrip::NioSocketForwarder* value) noexcept : previous(nio_forward) {
        nio_forward = value;
    }
    ~NioForwardScope() { nio_forward = previous; }
};

jint JNICALL forward_nio_write(JNIEnv* env, jclass type, jobject descriptor, jlong address, jint length) {
    if (!nio_forward) {
        return -1;
    }
    return static_cast<jint>(nio_forward->transfer(
        {*env, type, descriptor, address, length, opendrip::NioSocketOperation::write}));
}

// Routes the initialized SocketDispatcher scalar entry points through the
// recovered write queue and read gate. Gathering I/O forwards unchanged until
// the target's vector use is evidenced; Minecraft's NIO channel is scalar.
class RuntimeNioWork final : public opendrip::NioSocketWork {
public:
    std::int64_t transfer(const opendrip::NioSocketCall& call,
                          opendrip::NioSocketForwarder& forward) noexcept override {
        try {
            if (call.count < 0 || !call.descriptor) {
                return forward.transfer(call);
            }
            cache_type(call.env, call.type);
            if (call.operation == opendrip::NioSocketOperation::read) {
                return read(call, forward);
            }
            if (call.operation == opendrip::NioSocketOperation::write) {
                return write(call, forward);
            }
        } catch (...) {
        }
        return forward.transfer(call);
    }

    void vm_death(JNIEnv& env) noexcept override { release(env); }

    void pump(JNIEnv& env, opendrip::NioSocketForwarder& forward) noexcept override {
        if (closed_.load(std::memory_order_acquire)) {
            return;
        }
        jclass type = nullptr;
        {
            const std::lock_guard lock(selected_mutex_);
            type = type_;
        }
        if (!type) {
            return;
        }
        const opendrip::NativeWriteHost host{&env, type, &forward_nio_write};
        const NioForwardScope scope(&forward);
        queue_.pump(host, &input_wall_microseconds);
        // A deferred socket write has no Java caller to receive its exception;
        // the channel notices the closed socket on the next normal operation.
        if (env.ExceptionCheck()) {
            env.ExceptionClear();
        }
    }

    void release(JNIEnv& env) noexcept override {
        // Stop accepting delayed writes before releasing their references.
        // A writer already past the routing query cannot enqueue after this.
        closed_.store(true, std::memory_order_release);
        queue_.close(&env);
        const std::lock_guard lock(selected_mutex_);
        if (selected_) {
            env.DeleteGlobalRef(selected_);
            selected_ = nullptr;
        }
        if (type_) {
            env.DeleteGlobalRef(type_);
            type_ = nullptr;
        }
    }

private:
    std::int64_t read(const opendrip::NioSocketCall& call, opendrip::NioSocketForwarder& forward) {
        if (closed_.load(std::memory_order_acquire) || !opendrip::production_nio_thread_eligible()) {
            return forward.transfer(call);
        }
        opendrip::NativeReadRoute route;
        route.guarded = true;
        route.frame_context_valid = true;
        // An empty description is the known original forwarding branch. An
        // explicit eligible thread uses a non-empty marker so the recovered
        // dispatch performs the module query.
        route.thread_description = std::wstring_view(L"eligible");
        opendrip::NativeReadCallbacks callbacks;
        callbacks.forward = [&] { return static_cast<std::int32_t>(forward.transfer(call)); };
        callbacks.query_read_gate = [&] {
            const std::unique_lock lock(runtime_mutex, std::try_to_lock);
            return lock ? native_io_query().read_held() : false;
        };
        // The original wrapper holds every eligible read; no first-descriptor
        // restriction. Forwarding runs without selected_mutex_.
        return reader_.dispatch(route, callbacks);
    }

    std::int64_t write(const opendrip::NioSocketCall& call, opendrip::NioSocketForwarder& forward) {
        if (closed_.load(std::memory_order_acquire) || !opendrip::production_nio_thread_eligible()) {
            return forward.transfer(call);
        }
        opendrip::NativeWriteDelay delay;
        int32_t test_mode = -1;
        int32_t test_millis = 0;
        {
            const std::unique_lock lock(runtime_mutex, std::try_to_lock);
            if (!lock) {
                return forward.transfer(call);
            }
            delay = native_io_query().write_delay(input_wall_microseconds);
            test_mode = runtime.test_write_mode;
            test_millis = runtime.test_write_millis;
        }
        // Fixture-only override so the live SocketDispatcher path can be
        // checked without a foreground game or a nearby lag-range candidate.
        if (test_mode == 0) {
            delay.mode = opendrip::NativeWriteMode::timed;
            delay.millis = test_millis;
        } else if (test_mode == 1) {
            delay.mode = opendrip::NativeWriteMode::hold;
            delay.millis = 0;
        } else if (test_mode == 2) {
            delay.mode = opendrip::NativeWriteMode::pass;
            delay.millis = 0;
        }
        const bool deferred = delay.mode == opendrip::NativeWriteMode::hold ||
                              (delay.mode == opendrip::NativeWriteMode::timed && delay.millis != 0);
        if (deferred) {
            select(call.env, call.descriptor);
        }
        const opendrip::NativeWriteHost host{&call.env, call.type, &forward_nio_write};
        const NioForwardScope scope(&forward);
        return queue_.dispatch(host, call.descriptor, call.address, call.count, true,
                               &input_wall_microseconds, [delay](jint) { return delay; });
    }

    void cache_type(JNIEnv& env, jclass type) {
        if (closed_.load(std::memory_order_acquire)) {
            return;
        }
        const std::lock_guard lock(selected_mutex_);
        if (!type_ && !closed_.load(std::memory_order_relaxed)) {
            type_ = static_cast<jclass>(env.NewGlobalRef(type));
        }
    }

    void select(JNIEnv& env, jobject descriptor) {
        const std::lock_guard lock(selected_mutex_);
        if (closed_.load(std::memory_order_acquire)) {
            return;
        }
        if (selected_ && env.IsSameObject(selected_, descriptor)) {
            return;
        }
        if (selected_) {
            env.DeleteGlobalRef(selected_);
        }
        selected_ = env.NewGlobalRef(descriptor);
    }

    opendrip::NativeWriteQueue queue_;
    opendrip::NativeReadDispatch reader_;
    std::mutex selected_mutex_;
    std::atomic<bool> closed_{false};
    jobject selected_ = nullptr;
    jclass type_ = nullptr;
};
}  // namespace

std::shared_ptr<opendrip::NioSocketWork> make_nio_socket_work() {
    return std::make_shared<RuntimeNioWork>();
}

int copy_panel_text(std::string_view text, char* destination, size_t capacity, size_t* required) {
    *required = text.empty() ? 0 : text.size() + 1;
    if (!destination || text.empty()) {
        return OPENDRIP_OK;
    }
    if (capacity < *required) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    std::memcpy(destination, text.data(), text.size());
    destination[text.size()] = '\0';
    return OPENDRIP_OK;
}

bool normalized(float channel) {
    return channel >= 0.0f && channel <= 1.0f;
}

bool normalized_rgb(const float (&rgb)[3]) {
    return std::all_of(std::begin(rgb), std::end(rgb), normalized);
}

bool valid_hud_settings(const OpenDripJvmHudSettingsV1* settings) {
    return settings && settings->size == sizeof(*settings) && settings->scale > 0.0f &&
        std::isfinite(settings->scale + settings->scale) && normalized(settings->accent_red) &&
        normalized(settings->accent_green) && normalized(settings->accent_blue);
}

bool valid_panel_scale(float scale) noexcept {
    return scale > 0.0f &&
        opendrip::HudUnreadBadge::text_size(scale) < static_cast<float>(std::numeric_limits<int>::max());
}

bool valid_panel_text_scale(float scale) noexcept {
    return scale > 0.0f && std::isfinite(scale * 8.0f);
}

void set_panel_enable_override_locked(std::optional<bool> enabled) noexcept {
    auto& panel = runtime.hud_panel;
    panel.enabled_override = enabled;
    if (!panel.enabled(runtime.hud_enabled)) {
        panel.unread.panel_open = 0;
    }
}

int set_hud_settings_locked(const OpenDripJvmHudSettingsV1& settings) {
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.hud_settings = settings;
        ++runtime.control_revision;
    }
    return status;
}

int control_state_locked(OpenDripControlStateV1& state) {
    state = {};
    state.size = sizeof(state);
    state.version = -1;
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        state.version = runtime.version == GameVersion::legacy ? OPENDRIP_JVM_1_8_9 : OPENDRIP_JVM_1_21_4;
        state.session = runtime.control_session;
        state.revision = runtime.control_revision;
        state.hud = runtime.hud_settings;
        state.hud_enabled = runtime.hud_enabled;
    }
    return status;
}

}

int opendrip_jvm_start(JavaVM* vm, int version, int brightness) {
    if (!vm || (version != OPENDRIP_JVM_1_8_9 && version != OPENDRIP_JVM_1_21_4)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    int result;
    {
        const std::lock_guard lock(runtime_mutex);
        if (runtime.mode != Mode::idle) {
            return runtime.mode == Mode::stopping ? OPENDRIP_BUSY : OPENDRIP_ALREADY_STARTED;
        }
        const auto game_version = version == OPENDRIP_JVM_1_8_9 ? GameVersion::legacy : GameVersion::modern;
        result = start(vm, game_version, brightness != 0);
    }
    if (result == OPENDRIP_OK) {
        opendrip_control_start();
    }
    return result;
}

int opendrip_jvm_set_brightness(int enabled) {
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.mode = enabled ? Mode::on : Mode::off;
        ++runtime.control_revision;
    }
    return status;
}

int opendrip_jvm_set_hud(int enabled) {
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.set_hud_enabled(enabled != 0);
        ++runtime.control_revision;
    }
    return status;
}

int opendrip_jvm_set_hud_settings(const OpenDripJvmHudSettingsV1* settings) {
    if (!valid_hud_settings(settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    return set_hud_settings_locked(*settings);
}

int opendrip_jvm_get_control_state(OpenDripControlStateV1* state) {
    if (!state || state->size != sizeof(*state)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    return control_state_locked(*state);
}

int opendrip_jvm_patch_show_fps(int32_t version, uint64_t session, uint8_t enabled,
                              OpenDripControlStateV1* applied) {
    if (!applied || applied->size != sizeof(*applied) || enabled > 1 || !session ||
        (version != OPENDRIP_JVM_1_8_9 && version != OPENDRIP_JVM_1_21_4)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = control_state_locked(*applied);
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (version != applied->version || session != applied->session) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    auto settings = runtime.hud_settings;
    settings.show_fps = enabled;
    const int result = set_hud_settings_locked(settings);
    control_state_locked(*applied);
    return result;
}

int opendrip_jvm_set_hud_header(const OpenDripJvmHudHeaderV1* header) {
    if (!header || header->size != sizeof(*header)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.hud_header_options = *header;
        ++runtime.control_revision;
    }
    return status;
}

int opendrip_jvm_set_hud_unread(const OpenDripJvmHudUnreadV1* unread) {
    if (!unread || unread->size != sizeof(*unread) || !valid_panel_scale(unread->panel_scale) ||
        !std::isfinite(unread->left_offset) || !normalized(unread->icon_red) ||
        !normalized(unread->icon_green) || !normalized(unread->icon_blue)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        auto& panel = runtime.hud_panel;
        auto snapshot = *unread;
        if (!panel.enabled(runtime.hud_enabled)) {
            snapshot.panel_open = 0;
        }
        if (snapshot.panel_open && !panel.unread.panel_open) {
            open_panel(panel);
        } else if (!snapshot.panel_open && panel.unread.panel_open) {
            runtime.panel_input.cursor_applied = false;
        }
        panel.unread = snapshot;
    }
    return status;
}

int opendrip_jvm_set_hud_panel_settings(const OpenDripJvmHudPanelSettingsV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        auto& panel = runtime.hud_panel;
        set_panel_enable_override_locked(settings ? std::optional(settings->enabled != 0) : std::nullopt);
        panel.show_unread = !settings || settings->show_unread != 0;
    }
    return status;
}

int opendrip_jvm_set_hud_panel_hotkey(uint32_t key) {
    if (key > 0xff) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.panel_hotkey = key;
    }
    return status;
}

int opendrip_jvm_set_hud_inventory_hint(const OpenDripJvmHudInventoryHintV1* hint) {
    if (hint && (hint->size != sizeof(*hint) ||
                 (hint->enabled && (!hint->first_label || !*hint->first_label ||
                                    !hint->second_label || !*hint->second_label)))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (!hint || !hint->enabled) {
        runtime.hud_inventory_hint.reset();
        return OPENDRIP_OK;
    }
    try {
        runtime.hud_inventory_hint = opendrip::HudInventoryHint{
            opendrip::HudInventoryHintCounts{hint->hotbar_first, hint->hotbar_second,
                                            hint->inventory_first, hint->inventory_second},
            hint->first_label, hint->second_label, std::nullopt,
        };
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

int opendrip_jvm_watch_hud_inventory(const OpenDripJvmHudInventoryWatchV1* watch) {
    if (watch && (watch->size != sizeof(*watch) || !watch->second_label || !*watch->second_label)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const char* effect = watch ? watch->first_effect_substring : nullptr;
    if (effect && *effect && (!watch->first_label || !*watch->first_label)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int active = active_status();
    if (active != OPENDRIP_OK) {
        return active;
    }
    if (!watch) {
        runtime.hud_inventory_hint.reset();
        return OPENDRIP_OK;
    }
    try {
        std::string filter(effect ? effect : "");
        runtime.hud_inventory_hint = opendrip::HudInventoryHint{
            std::nullopt, filter.empty() ? "" : watch->first_label, watch->second_label,
            std::move(filter), true,
        };
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

namespace {

void configure_hud_radar_locked(const OpenDripJvmHudRadarV1& settings) {
    if (!runtime.hud_radar) {
        runtime.hud_radar.emplace();
    }
    runtime.hud_radar->settings = settings;
}

} // namespace

int opendrip_jvm_set_hud_radar(const OpenDripJvmHudRadarV1* radar) {
    if (radar && radar->size != sizeof(*radar)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (radar && radar->enabled &&
        (!opendrip::control::valid_radar_scale(radar->scale) ||
         radar->radius < 1 || radar->radius > 46340 || radar->entity_mode < 0 || radar->entity_mode > 2 ||
         !normalized(radar->player_red) || !normalized(radar->player_green) || !normalized(radar->player_blue) ||
         !normalized(radar->other_red) || !normalized(radar->other_green) || !normalized(radar->other_blue) ||
         !normalized(radar->fireball_red) || !normalized(radar->fireball_green) || !normalized(radar->fireball_blue))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (radar && radar->enabled) {
        configure_hud_radar_locked(*radar);
    } else if (runtime.hud_radar) {
        runtime.hud_radar->settings.enabled = 0;
    }
    ++runtime.control_revision;
    return OPENDRIP_OK;
}

int opendrip_jvm_set_hud_radar_policy(const OpenDripJvmHudRadarPolicyV1* policy) {
    if (policy && (policy->size != sizeof(*policy) ||
                   !normalized(policy->teammate_red) || !normalized(policy->teammate_green) ||
                   !normalized(policy->teammate_blue) || !normalized(policy->entity_red) ||
                   !normalized(policy->entity_green) || !normalized(policy->entity_blue))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    runtime.hud_radar_policy = policy ? *policy : OpenDripJvmHudRadarPolicyV1{};
    ++runtime.control_revision;
    return OPENDRIP_OK;
}

int opendrip_jvm_set_hud_radar_roster(const OpenDripJvmHudRadarRosterV1* roster) {
    if (roster && (roster->size != sizeof(*roster) ||
                   !normalized(roster->red) || !normalized(roster->green) || !normalized(roster->blue))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    runtime.hud_radar_roster.settings = roster ? *roster : OpenDripJvmHudRadarRosterV1{};
    ++runtime.control_revision;
    return OPENDRIP_OK;
}

int opendrip_jvm_set_hud_radar_roster_name(const char* name, uint8_t member) {
    if (!name) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    try {
        const std::string_view original(name);
        runtime.hud_radar_roster.members.set(original, member != 0);
        runtime.hud_panel.outbox.publish_roster(original, member != 0);
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

int opendrip_jvm_set_hud_player_exclusions(const OpenDripJvmHudPlayerExclusionsV1* exclusions) {
    if (exclusions && exclusions->size != sizeof(*exclusions)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    runtime.player_exclusion_settings = exclusions ? *exclusions : OpenDripJvmHudPlayerExclusionsV1{};
    ++runtime.control_revision;
    return OPENDRIP_OK;
}

namespace {

int set_fireball_warning_locked(const OpenDripJvmHudFireballWarningV1* warning, bool preserve_caption) {
    if (!warning || !warning->enabled) {
        if (!preserve_caption) {
            runtime.fireball_warning.reset();
        } else if (auto* state = runtime.active_fireball_warning()) {
            state->settings.enabled = 0;
            state->entities.clear();
            state->camera.reset();
            state->has_view = false;
        }
        return OPENDRIP_OK;
    }
    if (runtime.version == GameVersion::modern && !runtime.clear_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    try {
        std::optional<std::string> label;
        if (!preserve_caption || !runtime.fireball_warning) {
            label.emplace(warning->text ? warning->text : "FIREBALL INCOMING");
        }
        if (!runtime.fireball_warning) {
            runtime.fireball_warning.emplace();
        }
        auto& state = *runtime.fireball_warning;
        state.settings = *warning;
        state.settings.text = nullptr;
        if (label) state.label = std::move(*label);
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

} // namespace

int opendrip_jvm_set_hud_fireball_warning(const OpenDripJvmHudFireballWarningV1* warning) {
    if (warning && (warning->size != sizeof(*warning) || (warning->enabled &&
        (!normalized(warning->red) || !normalized(warning->green) || !normalized(warning->blue) ||
         !opendrip::control::valid_fireball_scale(warning->scale_adjustment) ||
         !opendrip::control::valid_fireball_distance(warning->distance_adjustment))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) return status;
    const int result = set_fireball_warning_locked(warning, false);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_bed_labels_locked(bool enabled, bool show_distance, const char* caption = nullptr) {
    if (enabled && !runtime.clear_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    if (!runtime.bed_labels && !enabled && !show_distance) {
        return OPENDRIP_OK;
    }
    try {
        std::optional<std::string> text;
        if (caption) text.emplace(caption);
        if (!runtime.bed_labels) {
            runtime.bed_labels.emplace();
        }
        auto& labels = *runtime.bed_labels;
        labels.show_distance = show_distance;
        labels.enabled = enabled;
        if (text) labels.unprotected_text = std::move(*text);
        if (!enabled) labels.view.reset();
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

} // namespace

int opendrip_jvm_set_hud_bed_labels(const OpenDripJvmHudBedLabelsV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) return status;
    const bool enabled = settings && settings->enabled;
    const bool show_distance = enabled ? settings->show_distance != 0
                                      : runtime.bed_labels && runtime.bed_labels->show_distance;
    const char* caption = nullptr;
    if (enabled) {
        caption = settings->unprotected_text ? settings->unprotected_text : opendrip::default_bed_label_text;
    }
    const int result = set_bed_labels_locked(enabled, show_distance, caption);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_trajectory_locked(const OpenDripJvmTrajectoryV1* settings) {
    if (settings && settings->enabled && draws_trajectory(*settings) && !runtime.clear_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    if (settings) {
        runtime.trajectory = *settings;
    } else if (runtime.trajectory) {
        runtime.trajectory->enabled = 0;
    }
    if (!runtime.active_trajectory()) {
        runtime.trajectory_hit_id = -1;
    }
    return OPENDRIP_OK;
}

} // namespace

int opendrip_jvm_set_trajectory(const OpenDripJvmTrajectoryV1* trajectory) {
    if (trajectory && (trajectory->size != sizeof(*trajectory) || (trajectory->enabled &&
        (!normalized(trajectory->line_red) || !normalized(trajectory->line_green) ||
         !normalized(trajectory->line_blue) || !normalized(trajectory->marker_red) ||
         !normalized(trajectory->marker_green) || !normalized(trajectory->marker_blue) ||
         !normalized_rgb(trajectory->arrow_rgb) || !normalized_rgb(trajectory->fireball_rgb) ||
         !normalized_rgb(trajectory->throwable_rgb))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    const int result = set_trajectory_locked(trajectory && trajectory->enabled ? trajectory : nullptr);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

int opendrip_jvm_set_trajectory_palette(const OpenDripJvmTrajectoryPaletteV1* palette) {
    if (palette && (palette->size != sizeof(*palette) || !normalized_rgb(palette->distant_rgb) ||
                    !normalized_rgb(palette->charging_rgb) || !normalized_rgb(palette->entity_rgb))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        if (palette) {
            for (size_t channel = 0; channel < 3; ++channel) {
                runtime.trajectory_palette[channel] = palette->distant_rgb[channel];
                runtime.trajectory_palette[channel + 3] = palette->charging_rgb[channel];
                runtime.trajectory_palette[channel + 6] = palette->entity_rgb[channel];
            }
        } else {
            runtime.trajectory_palette = {};
        }
        ++runtime.control_revision;
    }
    return status;
}

namespace {

int set_associated_marker_locked(const OpenDripJvmAssociatedMarkerV1* marker) {
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (marker && marker->enabled) {
        if (!runtime.clear_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.associated_marker = *marker;
    } else {
        runtime.associated_marker.reset();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_associated_marker(const OpenDripJvmAssociatedMarkerV1* marker) {
    if (marker && marker->size != sizeof(*marker)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_associated_marker_locked(marker);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_block_highlights_locked(const std::optional<BlockHighlightOptions>& options) {
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (options && !runtime.clear_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    runtime.block_highlights = options;
    if (options) {
        runtime.hud_module_inputs.block_esp_caves = runtime.version == GameVersion::legacy && options->palette.mode == 1;
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_block_highlights(const OpenDripJvmBlockHighlightsV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    std::optional<BlockHighlightOptions> options;
    if (settings && settings->enabled) {
        if (!std::isfinite(settings->outline_width) || !std::isfinite(settings->effect_strength)) {
            return OPENDRIP_INVALID_ARGUMENT;
        }
        auto& values = options.emplace();
        values.palette.mode = settings->mode;
        values.palette.span = settings->chunk_span;
        values.palette.outline_width = settings->outline_width;
        values.palette.validation = settings->validate;
        static_assert(static_cast<size_t>(opendrip::BlockHighlightCategory::count) ==
                      OPENDRIP_BLOCK_HIGHLIGHT_CATEGORY_COUNT);
        for (size_t i = 0; i < values.palette.colors.size(); ++i) {
            const auto& source = settings->colors[i];
            if (!std::isfinite(source.red) || !std::isfinite(source.green) || !std::isfinite(source.blue)) {
                return OPENDRIP_INVALID_ARGUMENT;
            }
            values.palette.colors[i] = {source.enabled != 0, {source.red, source.green, source.blue}};
        }
        values.box_mode = settings->box_mode;
        values.effect_mode = settings->effect_mode;
        values.effect_strength = settings->effect_strength;
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_block_highlights_locked(options);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

void configure_player_skeleton_locked(const OpenDripJvmPlayerSkeletonV1* settings, opendrip::PlayerSkeletonGpuColor color) {
    if (settings && settings->enabled) {
        runtime.player_skeleton = *settings;
        runtime.player_skeleton_gpu_color = color;
    } else {
        runtime.player_skeleton.enabled = 0;
    }
}

void configure_player_boxes_locked(const OpenDripJvmPlayerBoxesV1* settings) {
    if (settings && settings->enabled) {
        runtime.player_boxes = *settings;
    } else {
        runtime.player_boxes.enabled = 0;
    }
    update_player_esp_box_suffix();
}

bool draws_player_screen_overlay(const OpenDripJvmPlayerScreenOverlayV2* settings) {
    return settings && settings->enabled &&
        (settings->show_armor || settings->show_held || settings->show_health_bar || settings->show_box);
}

bool valid_player_screen_overlay(const OpenDripJvmPlayerScreenOverlayV2* settings) {
    if (!settings || !settings->enabled) {
        return true;
    }
    if ((settings->show_health_bar || settings->show_box) && !std::isfinite(settings->rounding)) {
        return false;
    }
    return !settings->show_box || (static_cast<uint32_t>(settings->box_mode) <= 1 &&
        std::isfinite(settings->outline_width) && (!settings->fixed_box_rgb ||
        (std::isfinite(settings->red) && std::isfinite(settings->green) && std::isfinite(settings->blue))));
}

void configure_player_screen_overlay_locked(const OpenDripJvmPlayerScreenOverlayV2* settings) {
    if (draws_player_screen_overlay(settings)) {
        runtime.player_screen_overlay = *settings;
    } else {
        runtime.player_screen_overlay.reset();
    }
    update_player_esp_box_suffix();
}

}

static int set_player_skeleton(const OpenDripJvmPlayerSkeletonV1* settings, opendrip::PlayerSkeletonGpuColor color) {
    if (settings && settings->enabled && (!std::isfinite(settings->red) || !std::isfinite(settings->green) ||
        !std::isfinite(settings->blue) || !std::isfinite(settings->cpu_red) || !std::isfinite(settings->cpu_green) ||
        !std::isfinite(settings->cpu_blue))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled && !runtime.clear_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    configure_player_skeleton_locked(settings, color);
    ++runtime.control_revision;
    return OPENDRIP_OK;
}

int opendrip_jvm_set_player_skeleton(const OpenDripJvmPlayerSkeletonV1* settings) {
    using Color = opendrip::PlayerSkeletonGpuColor;
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    return set_player_skeleton(settings, settings && settings->gpu_overrides_only ? Color::overrides_only : Color::fixed);
}

int opendrip_jvm_set_player_skeleton_v2(const OpenDripJvmPlayerSkeletonV2* settings) {
    using Color = opendrip::PlayerSkeletonGpuColor;
    if (!settings) {
        return set_player_skeleton(nullptr, Color::dynamic);
    }
    if (settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const OpenDripJvmPlayerSkeletonV1 options{
        sizeof(options), settings->distance_limit, settings->effect_mode, settings->enabled, settings->show_invisible,
        settings->hide_excluded, 0, settings->red, settings->green, settings->blue,
        settings->cpu_red, settings->cpu_green, settings->cpu_blue,
    };
    return set_player_skeleton(&options, settings->fixed_gpu_rgb ? Color::fixed : Color::dynamic);
}

int opendrip_jvm_set_player_boxes(const OpenDripJvmPlayerBoxesV1* settings) {
    if (settings && (settings->size != sizeof(*settings) ||
        (settings->enabled && ((settings->mode != 2 && settings->mode != 3) ||
                               !std::isfinite(settings->red) || !std::isfinite(settings->green) ||
                               !std::isfinite(settings->blue) || !std::isfinite(settings->outline_width) ||
                               !std::isfinite(settings->effect_strength))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled && !runtime.clear_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    configure_player_boxes_locked(settings);
    ++runtime.control_revision;
    return OPENDRIP_OK;
}

namespace {

int set_module3_locked(const OpenDripJvmModule3V1* settings) {
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.clear_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.module3 = *settings;
    } else {
        runtime.module3.reset();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_module3(const OpenDripJvmModule3V1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (settings->mode < 0 || settings->mode > 2 || !std::isfinite(settings->red) || !std::isfinite(settings->green) ||
         !std::isfinite(settings->blue) || !std::isfinite(settings->scale_adjustment) ||
         !std::isfinite(settings->distance_adjustment))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module3_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_module14_locked(const OpenDripJvmModule14V1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled && settings->tint &&
        (!normalized(settings->visible_red) || !normalized(settings->visible_green) ||
         !normalized(settings->visible_blue) || !normalized(settings->occluded_red) ||
         !normalized(settings->occluded_green) || !normalized(settings->occluded_blue))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    const bool enabled = settings && settings->enabled;
    if (runtime.version == GameVersion::legacy && enabled) {
        if (!runtime.view_translate_installed || !runtime.module14_scale_installed ||
            !runtime.module14_color3_installed || !runtime.module14_color4_installed ||
            !runtime.module14_enable_installed || !runtime.module14_disable_installed) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.module14_settings = *settings;
    } else {
        runtime.module14_settings.reset();
    }
    runtime.module14_enabled = enabled;
    module14_requested.store(runtime.module14_settings.has_value(), std::memory_order_relaxed);
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_module14(const OpenDripJvmModule14V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module14_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_player_model_locked(const OpenDripJvmPlayerModelV1* settings) {
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.clear_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.player_model = *settings;
    } else {
        runtime.player_model.enabled = 0;
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_player_model(const OpenDripJvmPlayerModelV1* settings) {
    if (settings && (settings->size != sizeof(*settings) ||
        (settings->enabled && (!std::isfinite(settings->red) || !std::isfinite(settings->green) ||
                               !std::isfinite(settings->blue) || !std::isfinite(settings->outline_width) ||
                               !std::isfinite(settings->effect_strength))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_player_model_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_player_tags_locked(const OpenDripJvmPlayerTagsV1* settings) {
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.clear_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.player_tags = *settings;
    } else if (runtime.player_tags) {
        runtime.player_tags.reset();
        runtime.player_tag_frame = {};
        runtime.world_glyph_batch = {};
        runtime.world_glyph_build = {};
        ++runtime.world_glyph_publication;
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_player_tags(const OpenDripJvmPlayerTagsV1* settings) {
    if (settings && (settings->size != sizeof(*settings) ||
        (settings->enabled && (!std::isfinite(settings->red) || !std::isfinite(settings->green) ||
                               !std::isfinite(settings->blue))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_player_tags_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

int opendrip_jvm_set_player_tag_equipment(const OpenDripJvmPlayerTagEquipmentV1* settings) {
    if (!settings) {
        return opendrip_jvm_set_player_tag_equipment_v2(nullptr);
    }
    if (settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const OpenDripJvmPlayerTagEquipmentV2 equipment{
        sizeof(equipment), settings->show_armor, 0, settings->show_annotations,
    };
    return opendrip_jvm_set_player_tag_equipment_v2(&equipment);
}

int opendrip_jvm_set_player_tag_equipment_v2(const OpenDripJvmPlayerTagEquipmentV2* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    runtime.player_tag_equipment = settings ? *settings : OpenDripJvmPlayerTagEquipmentV2{};
    ++runtime.control_revision;
    return OPENDRIP_OK;
}

int opendrip_jvm_set_player_screen_equipment(const OpenDripJvmPlayerScreenEquipmentV1* settings) {
    if (!settings) {
        return opendrip_jvm_set_player_screen_overlay_v2(nullptr);
    }
    if (settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const OpenDripJvmPlayerScreenOverlayV1 overlay{sizeof(overlay), settings->distance_limit, 0.0f,
        settings->enabled, settings->show_invisible, settings->hide_excluded, settings->show_armor,
        settings->show_held, settings->show_annotations, 0};
    return opendrip_jvm_set_player_screen_overlay(&overlay);
}

int opendrip_jvm_set_player_screen_overlay(const OpenDripJvmPlayerScreenOverlayV1* settings) {
    if (!settings) {
        return opendrip_jvm_set_player_screen_overlay_v2(nullptr);
    }
    if (settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const OpenDripJvmPlayerScreenOverlayV2 overlay{sizeof(overlay), settings->distance_limit, 0,
        settings->health_rounding, 1.0f, 0.0f, 0.0f, 0.0f, settings->enabled, settings->show_invisible,
        settings->hide_excluded, settings->show_armor, settings->show_held, settings->show_annotations,
        settings->show_health_bar, 0, 0};
    return opendrip_jvm_set_player_screen_overlay_v2(&overlay);
}

int opendrip_jvm_set_player_screen_overlay_v2(const OpenDripJvmPlayerScreenOverlayV2* settings) {
    if ((settings && settings->size != sizeof(*settings)) || !valid_player_screen_overlay(settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    if (draws_player_screen_overlay(settings) && !runtime.clear_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    configure_player_screen_overlay_locked(settings);
    ++runtime.control_revision;
    return OPENDRIP_OK;
}

namespace {

int set_position_trail_locked(const OpenDripJvmPositionTrailV1* settings) {
    if (settings && (settings->size != sizeof(*settings) ||
        (settings->enabled && (settings->virtual_key > 255 || settings->mode < 0 || settings->mode > 4 ||
                               !std::isfinite(settings->red) || !std::isfinite(settings->green) ||
                               !std::isfinite(settings->blue))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.clear_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        opendrip::PositionTrailCaptureSettings capture;
        capture.activation_key = static_cast<int32_t>(settings->virtual_key);
        capture.mode = settings->mode;
        capture.event_limit = settings->event_limit;
        capture.show_trail = settings->show_trail != 0;
        if (runtime.position_trail &&
            (runtime.position_trail->capture.mode != capture.mode ||
             runtime.position_trail->capture.activation_key != capture.activation_key)) {
            runtime.position_trail_capture.reset();
        }
        runtime.position_trail = PositionTrailOptions{
            capture, settings->effect_mode, {settings->red, settings->green, settings->blue},
            settings->exclude_listed != 0, settings->exclude_classified_players != 0
        };
        runtime.hud_module_inputs.fake_lag_mode = static_cast<uint8_t>(capture.mode);
    } else {
        runtime.position_trail.reset();
        runtime.position_trail_capture.reset();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_position_trail(const OpenDripJvmPositionTrailV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_position_trail_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_position_trail_policy_locked(const OpenDripJvmPositionTrailPolicyV1* policy) {
    if (policy && policy->size != sizeof(*policy)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    try {
        if (policy && policy->alternate && !runtime.position_trail_random) {
            runtime.position_trail_random.emplace(std::random_device{}());
        }
    } catch (const std::exception&) {
        return OPENDRIP_HOST_FAILURE;
    }
    runtime.position_trail_policy = policy ? *policy : OpenDripJvmPositionTrailPolicyV1{};
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_position_trail_policy(const OpenDripJvmPositionTrailPolicyV1* policy) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_position_trail_policy_locked(policy);
    if (result == OPENDRIP_OK) {
        using namespace opendrip::control;
        std::fill(runtime.control_drafts.begin() + index(Field::fake_lag_delay_millis),
                  runtime.control_drafts.begin() + index(Field::fake_lag_allow_axe) + 1, std::nullopt);
        ++runtime.control_revision;
    }
    return result;
}

int opendrip_jvm_set_test_block_in_reason_one() {
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.test_block_in_reason_one = true;
    }
    return status;
}

int opendrip_jvm_debug_command(const char* command) {
    if (!command) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    try {
        runtime.pending_debug.assign(command);
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

int opendrip_jvm_set_test_position_trail_active(int active) {
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (!runtime.position_trail) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (active) {
        runtime.position_trail_capture.activate_for_test({0.f, 0.f, 0.f});
    } else {
        runtime.position_trail_capture.reset();
    }
    return OPENDRIP_OK;
}

namespace {

int set_backtrack_locked(const OpenDripJvmBacktrackV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (!std::isfinite(settings->minimum_distance) || !std::isfinite(settings->maximum_distance))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.clear_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.backtrack = BacktrackSettings{
            {settings->hold_millis, settings->minimum_distance, settings->maximum_distance,
             settings->require_weapon != 0, settings->require_recent_attack != 0, false,
             settings->exclude_listed != 0, settings->exclude_teammates != 0, settings->exclude_classified_players != 0},
            settings->allow_axe != 0};
        runtime.hud_module_inputs.backtrack_hold_millis = settings->hold_millis;
    } else {
        runtime.backtrack.reset();
        runtime.native_read_gate.reset();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_backtrack(const OpenDripJvmBacktrackV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_backtrack_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {
int set_lag_range_locked(const OpenDripJvmLagRangeV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.clear_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.lag_range = *settings;
        runtime.hud_module_inputs.lag_range_delay_millis = settings->delay_millis;
    } else {
        runtime.lag_range.reset();
        runtime.write_delay.reset();
    }
    return OPENDRIP_OK;
}
}

int opendrip_jvm_set_lag_range(const OpenDripJvmLagRangeV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_lag_range_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_misplace_locked(const OpenDripJvmMisplaceV1* settings) {
    if (settings && (settings->size != sizeof(*settings) ||
        (settings->enabled && (!std::isfinite(settings->minimum) || !std::isfinite(settings->maximum))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    runtime.misplace_enabled = settings && settings->enabled;
    if (runtime.misplace_enabled) {
        runtime.hud_module_inputs.misplace_range = {settings->minimum, settings->maximum};
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_misplace(const OpenDripJvmMisplaceV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_misplace_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

int opendrip_jvm_query_native_read(uint8_t hold_trail_reads, uint8_t* held) {
    if (!held) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::unique_lock lock(runtime_mutex, std::try_to_lock);
    if (!lock) {
        return OPENDRIP_BUSY;
    }
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    *held = native_io_query(hold_trail_reads != 0).read_held();
    return OPENDRIP_OK;
}

int opendrip_jvm_query_native_write(int32_t* mode, int32_t* delay_millis) {
    if (!mode || !delay_millis || mode == delay_millis) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::unique_lock lock(runtime_mutex, std::try_to_lock);
    if (!lock) {
        return OPENDRIP_BUSY;
    }
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    const auto delay = native_io_query().write_delay(input_wall_microseconds);
    *delay_millis = delay.millis;
    *mode = static_cast<int32_t>(delay.mode);
    return OPENDRIP_OK;
}

int opendrip_jvm_set_test_write_delay(int32_t mode, int32_t millis) {
    if (mode < -1 || mode > 2 || millis < 0) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.test_write_mode = mode;
        runtime.test_write_millis = millis;
    }
    return status;
}

int opendrip_jvm_get_nio_binding(OpenDripJvmNioBindingV1* status) {
    if (!status || status->size != sizeof(*status)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    if (const int result = active_status(); result != OPENDRIP_OK) {
        return result;
    }
    *status = {};
    status->size = sizeof(*status);
    if (!runtime.nio_source) {
        return OPENDRIP_OK;
    }
    const auto observation = runtime.nio_source->observation();
    for (unsigned i = 0; i < 4; ++i) {
        status->slot_bindings[i] = static_cast<uint32_t>(observation.bindings[i]);
        status->slot_callbacks[i] = static_cast<uint32_t>(observation.callbacks[i]);
        status->slot_wrapper_calls[i] = static_cast<uint32_t>(observation.wrapper_calls[i]);
        status->bindings += status->slot_bindings[i];
        status->callbacks += status->slot_callbacks[i];
    }
    const auto error = runtime.nio_source->last_error();
    std::snprintf(status->error, sizeof(status->error), "%s", error.c_str());
    status->ambiguous = observation.ambiguous ? 1u : 0u;
    status->dead = observation.dead ? 1u : 0u;
    return OPENDRIP_OK;
}

namespace {

int set_dropped_items_locked(const std::optional<DroppedItemOptions>& options) {
    const int status = active_status();
    if (status != OPENDRIP_OK) return status;
    if (options && (!runtime.clear_native_class || !runtime.texture_native_class)) return OPENDRIP_HOST_FAILURE;
    runtime.dropped_items = options;
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_dropped_items(const OpenDripJvmDroppedItemsV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    std::optional<DroppedItemOptions> options;
    if (settings && settings->enabled) {
        if (!std::isfinite(settings->effect_strength)) {
            return OPENDRIP_INVALID_ARGUMENT;
        }
        auto& values = options.emplace();
        values.collection.range = settings->range;
        static_assert(static_cast<size_t>(opendrip::DroppedItemCategory::count) == OPENDRIP_DROPPED_ITEM_CATEGORY_COUNT);
        for (size_t index = 0; index < values.collection.categories.size(); ++index) {
            const auto& source = settings->categories[index];
            if (!std::isfinite(source.red) || !std::isfinite(source.green) || !std::isfinite(source.blue)) {
                return OPENDRIP_INVALID_ARGUMENT;
            }
            values.collection.categories[index] = {source.enabled != 0, {source.red, source.green, source.blue}};
        }
        values.box_mode = settings->box_mode;
        values.effect_mode = settings->effect_mode;
        values.effect_strength = settings->effect_strength;
        values.allow_axe = settings->allow_axe != 0;
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_dropped_items_locked(options);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {
int set_view_override_locked(const OpenDripJvmViewOverrideV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || settings->virtual_key > 255)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->virtual_key && !runtime.view_override_ti) {
        return OPENDRIP_HOST_FAILURE;
    }
    runtime.view_override = settings ? *settings : OpenDripJvmViewOverrideV1{};
    // The native setter is also the host path that predates the WebUI master
    // switch. Supplying an override implies the feature is wanted; passing null
    // clears it.
    runtime.freelook_enabled = settings != nullptr;
    return OPENDRIP_OK;
}
}

int opendrip_jvm_set_view_override(const OpenDripJvmViewOverrideV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_view_override_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_view_distance_locked(const OpenDripJvmViewDistanceV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || !std::isfinite(settings->multiplier) ||
                     settings->multiplier <= 0)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings) {
        if (!runtime.view_override_ti) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.view_distance = *settings;
    } else {
        runtime.view_distance.reset();
        runtime.game.reset_view_distance();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_view_distance(const OpenDripJvmViewDistanceV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_view_distance_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_tracked_association_locked(const OpenDripJvmTrackedAssociationV1* settings) {
    const auto nonnegative = [](float value) { return std::isfinite(value) && value >= 0.f; };
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (settings->target_mode < 0 || settings->target_mode > 2 || !nonnegative(settings->range) ||
         !nonnegative(settings->angular_limit) || !nonnegative(settings->retention_millis) ||
         (settings->extended_reach && !nonnegative(settings->reach)))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        opendrip::TrackedAssociationOptions options;
        options.target_mode = settings->target_mode;
        options.range = settings->range;
        options.angular_limit = settings->angular_limit;
        options.retention_millis = settings->retention_millis;
        options.require_attack = settings->require_attack != 0;
        options.require_held_item = settings->require_held_item != 0;
        options.allow_axe = settings->allow_axe != 0;
        options.pause_on_block_hit = settings->pause_on_block_hit != 0;
        options.retain_until_attack_release = settings->retain_until_attack_release != 0;
        options.allow_invisible = settings->allow_invisible != 0;
        options.minimum_range = settings->minimum_range != 0;
        options.extended_reach = settings->extended_reach != 0;
        options.reach = settings->reach;
        options.require_line_of_sight = settings->require_line_of_sight != 0;
        options.exclude_teammates = settings->exclude_teammates != 0;
        options.exclude_listed = settings->exclude_listed != 0;
        options.exclude_classified_players = settings->exclude_classified_players != 0;
        options.turn = runtime.tracked_association_turn;
        runtime.tracked_association_options = options;
    } else {
        runtime.tracked_association_options.reset();
        runtime.tracked_association.deactivate();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_tracked_association(const OpenDripJvmTrackedAssociationV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_tracked_association_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_tracked_association_turn_locked(const OpenDripJvmTrackedAssociationTurnV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (!std::isfinite(settings->horizontal_speed) || !std::isfinite(settings->vertical_speed) ||
         !std::isfinite(settings->deadzone_degrees))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        runtime.tracked_association_turn = opendrip::TrackedAssociationTurnOptions{
            settings->point_mode, settings->adjust_pitch != 0, settings->horizontal_speed,
            settings->vertical_speed, settings->deadzone_degrees};
        runtime.hud_module_inputs.aim_assist_adaptive = settings->point_mode == 1;
    } else {
        runtime.tracked_association_turn.reset();
        runtime.tracked_association.clear_turn();
    }
    if (runtime.tracked_association_options) {
        runtime.tracked_association_options->turn = runtime.tracked_association_turn;
    }
    runtime.tracked_association_turn_configured = true;
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_tracked_association_turn(const OpenDripJvmTrackedAssociationTurnV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_tracked_association_turn_locked(settings);
    if (result == OPENDRIP_OK) {
        using namespace opendrip::control;
        std::fill(runtime.control_drafts.begin() + index(Field::aim_assist_turn),
                  runtime.control_drafts.begin() + index(Field::aim_assist_adjust_pitch) + 1, std::nullopt);
        ++runtime.control_revision;
    }
    return result;
}

namespace {

int set_secondary_association_locked(const OpenDripJvmSecondaryAssociationV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (!(settings->minimum_cooldown_percent >= 0.0f && settings->minimum_cooldown_percent <= 100.0f) ||
         !(settings->range_extension_percent >= 0 && settings->range_extension_percent <= 100) ||
         (settings->use_reach && (!std::isfinite(settings->reach) || settings->reach < 0.0f ||
                                 (settings->expand_bounds && !std::isfinite(settings->bounds_margin)))))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (!settings || !settings->enabled) {
        runtime.secondary_policy.reset();
        runtime.secondary_association.disable();
        cancel_secondary_window_actions();
        return OPENDRIP_OK;
    }
    if (!runtime.texture_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    opendrip::SecondaryAssociationPolicy policy;
    policy.selection.modern = runtime.version == GameVersion::modern;
    policy.selection.living_entities = settings->living_entities != 0;
    policy.selection.entities_only = settings->living_entities == 1;
    policy.selection.use_reach = settings->use_reach != 0;
    policy.selection.reach = settings->reach;
    policy.selection.expand_bounds = settings->expand_bounds != 0;
    policy.selection.bounds_margin = settings->bounds_margin;
    policy.selection.range_extension = settings->range_extension_percent;
    policy.selection.exclude_listed = settings->exclude_listed != 0;
    policy.selection.exclude_teammates = settings->exclude_teammates != 0;
    policy.selection.exclude_classified_players = settings->exclude_classified_players != 0;
    policy.minimum_cooldown_percent = settings->minimum_cooldown_percent;
    policy.use_fixed_legacy_cooldown = settings->use_fixed_legacy_cooldown != 0;
    policy.require_held_weapon = settings->require_held_weapon != 0;
    policy.allow_axe = settings->allow_axe != 0;
    policy.require_manual_attack_idle = settings->require_manual_attack_idle != 0;
    policy.require_falling = settings->require_falling != 0;
    policy.wait_for_descent = settings->wait_for_descent != 0;
    runtime.secondary_policy = policy;
    runtime.hud_module_inputs.triggerbot_blatant = policy.use_fixed_legacy_cooldown;
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_secondary_association(const OpenDripJvmSecondaryAssociationV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_secondary_association_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_secondary_window_actions_locked(int enabled) {
    if (enabled != 0 && enabled != 1) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    if (enabled && !runtime.texture_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    runtime.secondary_window_actions = enabled != 0;
    runtime.secondary_window_actions_configured = true;
    if (!enabled) {
        cancel_secondary_window_actions();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_secondary_window_actions(int enabled) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_secondary_window_actions_locked(enabled);
    if (result == OPENDRIP_OK) {
        using namespace opendrip::control;
        runtime.control_drafts[index(Field::triggerbot_window_actions)].reset();
        ++runtime.control_revision;
    }
    return result;
}

namespace {
int set_module13_locked(const OpenDripJvmModule13V1* settings) {
    if (settings && (settings->size != sizeof(*settings) ||
        (settings->enabled && !std::isfinite(settings->edge_distance)))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        if (!runtime.module13_seeded) {
            runtime.module13 = opendrip::Module13(static_cast<uint32_t>(frame_clock_ns()));
            runtime.module13_seeded = true;
        }
        runtime.module13_deactivating = false;
        runtime.module13_options.emplace(opendrip::Module13Options{settings->mode,
            settings->require_physical_sneak != 0, settings->require_on_ground != 0,
            settings->release_delay, settings->edge_distance});
    } else if (runtime.module13_options) {
        runtime.module13_options.reset();
        runtime.module13_deactivating = true;
    }
    return OPENDRIP_OK;
}
}

int opendrip_jvm_set_module13(const OpenDripJvmModule13V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module13_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {
int set_fast_break_locked(const OpenDripJvmFastBreakV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled && !settings->instant &&
        !std::isfinite(settings->damage_multiplier)))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        auto& options = runtime.fast_break.emplace();
        options.require_tool = settings->require_tool != 0;
        options.instant = settings->instant != 0;
        options.ignore_beds = settings->ignore_beds != 0;
        options.hit_delay = settings->hit_delay;
        options.damage_multiplier = settings->damage_multiplier;
    } else {
        runtime.fast_break.reset();
    }
    return OPENDRIP_OK;
}
}

int opendrip_jvm_set_fast_break(const OpenDripJvmFastBreakV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_fast_break_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {
int set_fast_place_locked(const OpenDripJvmFastPlaceV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.fast_place.emplace().use_delay = settings->use_delay;
    } else {
        runtime.fast_place.reset();
    }
    return OPENDRIP_OK;
}
}

int opendrip_jvm_set_fast_place(const OpenDripJvmFastPlaceV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_fast_place_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_module28_locked(const std::optional<opendrip::Module28Options>& options) {
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    if (options && !runtime.texture_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    runtime.module28_options = options;
    if (!options) {
        reset_module28();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_module28(const OpenDripJvmModule28V1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    std::optional<opendrip::Module28Options> options;
    if (settings && settings->enabled) {
        options = opendrip::Module28Options{settings->clear_jump_delay != 0,
            settings->resume_food_use != 0, settings->clear_miss_time != 0};
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module28_locked(options);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_module1_locked(const OpenDripJvmModule1V1* settings) {
    if (settings && (settings->size != sizeof(*settings) ||
        (settings->enabled && (settings->mode < 0 || settings->mode > 3)))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        if (!runtime.module1_seeded) {
            runtime.module1 = opendrip::Module1(static_cast<uint32_t>(frame_clock_ns()));
            runtime.module1_seeded = true;
        }
        runtime.module1_options.emplace(opendrip::Module1Options{settings->mode, settings->delay_millis,
            settings->duration_millis, settings->require_held_weapon != 0});
        runtime.hud_module_inputs.sprint_reset_mode = static_cast<uint8_t>(settings->mode);
    } else {
        runtime.module1_options.reset();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_module1(const OpenDripJvmModule1V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module1_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_module7_locked(const OpenDripJvmModule7V1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (settings->mode < 0 || settings->mode > 2 || settings->right_mode < 0 || settings->right_mode > 2 ||
         !std::isfinite(settings->left_rate) || settings->left_rate <= 0.0f || !std::isfinite(settings->right_rate) ||
         (settings->right_mode != 0 && settings->right_rate <= 0.0f))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        try {
            if (!runtime.module7_sampling) {
                auto sampling = std::make_unique<opendrip::Module7Sampling>();
                sampling->seed();
                runtime.module7_sampling = std::move(sampling);
            }
        } catch (const std::exception&) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.module7_settings = *settings;
        runtime.hud_module_inputs.auto_clicker_rate = settings->left_rate;
        runtime.module7_deactivating = false;
    } else if (runtime.module7_settings) {
        runtime.module7_settings.reset();
        runtime.module7_deactivating = true;
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_module7(const OpenDripJvmModule7V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module7_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_module15_transfer_locked(const OpenDripJvmModule15TransferV1* settings, bool retain_titles = false) {
    const auto status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (!settings || !settings->enabled) {
        if (runtime.module15_transfer_settings) {
            runtime.module15_transfer_settings.reset();
            runtime.module15_deactivating = true;
        }
        return OPENDRIP_OK;
    }
    if (!runtime.clear_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    try {
        Module15TransferSettings config{};
        config.options.speed = settings->speed;
        config.options.shift_click = settings->shift_click != 0;
        config.options.title_filter = settings->title_filter != 0;
        config.options.plan.group11_limit = settings->block_limit;
        config.options.plan.other_group_limit = settings->other_limit;
        config.allow_axe = settings->allow_axe != 0;
        if (config.options.title_filter || retain_titles) {
            if (settings->title_contains_a) {
                config.titles[0] = settings->title_contains_a;
            }
            if (settings->title_contains_b) {
                config.titles[1] = settings->title_contains_b;
            }
            if (config.options.title_filter && config.titles[0].empty() && config.titles[1].empty()) {
                return OPENDRIP_INVALID_ARGUMENT;
            }
        }
        runtime.module15_transfer_settings = std::move(config);
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

int set_module33_refill_locked(const OpenDripJvmModule33RefillV1* settings) {
    const auto status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (!settings || !settings->enabled) {
        if (runtime.module33_refill_settings) {
            runtime.module33_refill_settings.reset();
            runtime.module33_deactivating = true;
        }
        return OPENDRIP_OK;
    }
    if (!runtime.clear_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    try {
        Module33RefillSettings config{};
        config.options.trigger_key = settings->trigger_key;
        config.options.item_mode = settings->item_mode;
        config.options.speed = settings->speed;
        config.options.shift_click = settings->shift_click != 0;
        config.options.merge_stacks = settings->merge_stacks != 0;
        config.options.automatic = settings->automatic != 0;
        config.allow_axe = settings->allow_axe != 0;
        if (settings->first_effect_substring) {
            config.effect_substring = settings->first_effect_substring;
        }
        // Original module 33 draws these two built-in hint labels in stage 16
        // and samples both item classes independently of the refill mode.
        // Existing counts survive config updates and a disable/enable within
        // the same main-frame interval because the original enable byte is
        // unchanged across that interval.
        opendrip::HudInventoryHint hint = runtime.module33_inventory_hint.value_or(opendrip::HudInventoryHint{});
        hint.first_label = "REFILL POTIONS";
        hint.second_label = "REFILL SOUP";
        hint.watched_effect_substring = config.effect_substring;
        hint.watched = true;
        runtime.module33_refill_settings = std::move(config);
        runtime.module33_inventory_hint = std::move(hint);
        runtime.module33_deactivating = false;
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

}

int opendrip_jvm_set_module15_transfer(const OpenDripJvmModule15TransferV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module15_transfer_locked(settings);
    if (result == OPENDRIP_OK) {
        runtime.module15_control_titles = {};
        ++runtime.control_revision;
    }
    return result;
}

int opendrip_jvm_set_module33_refill(const OpenDripJvmModule33RefillV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (settings->trigger_key < 0 || settings->trigger_key > 255 || settings->item_mode < 0 || settings->item_mode > 2)))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module33_refill_locked(settings);
    if (result == OPENDRIP_OK) {
        runtime.module33_control_effect.reset();
        ++runtime.control_revision;
    }
    return result;
}

namespace {

int set_module34_locked(const OpenDripJvmModule34V1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (!std::isfinite(settings->rate) || settings->rate <= 0.0f)))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (!settings || !settings->enabled) {
        if (runtime.module34_options) {
            runtime.module34_options.reset();
            runtime.module34_deactivating = true;
        }
        return OPENDRIP_OK;
    }
    try {
        if (!runtime.module34_sampling) {
            auto sampling = std::make_unique<opendrip::Module7Sampling>();
            sampling->seed();
            runtime.module34_sampling = std::move(sampling);
        }
    } catch (const std::exception&) {
        return OPENDRIP_HOST_FAILURE;
    }
    runtime.module34_options = opendrip::Module34Options{
        settings->blocks_only != 0, settings->wool_only != 0, settings->throwables_only != 0,
        settings->shift_inventory != 0, settings->pause_while_left != 0, settings->startup_delay_ms, settings->rate,
    };
    runtime.hud_module_inputs.right_clicker_rate = settings->rate;
    runtime.module34_deactivating = false;
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_module34(const OpenDripJvmModule34V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module34_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {
int set_module35_locked(const OpenDripJvmModule35V1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    const bool enabled = settings && settings->enabled;
    if (enabled && !runtime.texture_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    runtime.module35_deactivating = !enabled && (runtime.module35_enabled || runtime.module35_deactivating);
    runtime.module35_enabled = enabled;
    return OPENDRIP_OK;
}
}

int opendrip_jvm_set_module35(const OpenDripJvmModule35V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module35_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_module36_locked(const OpenDripJvmModule36V1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (!std::isfinite(settings->range) || settings->activation_key < 0 || settings->activation_key > 255)))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        if (!runtime.module36_seeded) {
            runtime.module36 = opendrip::Module36(static_cast<uint32_t>(frame_clock_ns()));
            runtime.module36_seeded = true;
        }
        runtime.module36_deactivating = false;
        runtime.module36_options.emplace(opendrip::Module36Options{settings->range,
            settings->interval_ticks, settings->activation_key, settings->require_held_weapon != 0,
            settings->require_attack != 0, settings->require_recent_hit != 0, settings->exclude_listed != 0,
            settings->exclude_teammates != 0, settings->exclude_classified_players != 0});
    } else if (runtime.module36_options) {
        runtime.module36_options.reset();
        runtime.module36_deactivating = true;
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_module36(const OpenDripJvmModule36V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module36_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {
int set_module37_locked(const OpenDripJvmModule37V1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (settings->pause_key < 0 || settings->pause_key > 255 || !std::isfinite(settings->factor) ||
         settings->factor <= 0.0f)))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const auto status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (!settings || !settings->enabled) {
        if (runtime.module37_options) {
            runtime.hud_module_inputs.timer_factor =
                static_cast<float>(runtime.module37.hud_factor(*runtime.module37_options));
            runtime.module37_options.reset();
            runtime.module37_deactivating = true;
        }
        return OPENDRIP_OK;
    }
    runtime.module37_options = opendrip::Module37Options{
        settings->pause_key, settings->require_movement != 0, settings->require_falling != 0,
        settings->require_hurt != 0, settings->require_position_trail != 0, settings->factor, settings->interval_ticks,
    };
    runtime.module37_deactivating = false;
    return OPENDRIP_OK;
}
}

int opendrip_jvm_set_module37(const OpenDripJvmModule37V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module37_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {
int set_module44_locked(const OpenDripJvmModule44V1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.module44_deactivating = false;
        runtime.module44_options.emplace(opendrip::Module44Options{settings->hurt_threshold, settings->animate_swing != 0});
    } else if (runtime.module44_options) {
        runtime.module44_options.reset();
        runtime.module44_deactivating = true;
    }
    return OPENDRIP_OK;
}
}

int opendrip_jvm_set_module44(const OpenDripJvmModule44V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module44_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_module38_locked(const OpenDripJvmModule38V1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled &&
        (settings->mode < 0 || settings->mode > 1 || !std::isfinite(settings->chance) ||
         !std::isfinite(settings->horizontal_min) || !std::isfinite(settings->horizontal_max) ||
         !std::isfinite(settings->away_min) || !std::isfinite(settings->away_max))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        if (!runtime.module38_seeded) {
            runtime.module38 = opendrip::Module38(static_cast<uint32_t>(frame_clock_ns()));
            runtime.module38_seeded = true;
        }
        runtime.module38_options.emplace(opendrip::Module38Options{
            settings->mode, settings->require_nearby != 0, settings->require_attack != 0,
            settings->require_sprinting != 0, settings->check_target_hurt != 0,
            settings->chance, settings->horizontal_min, settings->horizontal_max,
            settings->away_min, settings->away_max, settings->hurt_offset});
        runtime.hud_module_inputs.velocity_legit = settings->mode != 0;
        runtime.hud_module_inputs.velocity_horizontal = {settings->horizontal_min, settings->horizontal_max};
    } else {
        runtime.module38_options.reset();
        runtime.module38.release_jump({}, {});
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_module38(const OpenDripJvmModule38V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module38_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

int opendrip_jvm_set_module38_attack_time(uint64_t timestamp_ms) {
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.secondary_activity.publish(timestamp_ms);
    }
    return status;
}

namespace {
int set_reach_range_locked(const OpenDripJvmReachRangeV1* settings) {
    if (settings && (settings->size != sizeof(*settings) ||
        (settings->enabled && (!std::isfinite(settings->minimum) || !std::isfinite(settings->maximum))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.reach_range_settings = *settings;
        runtime.hud_module_inputs.reach_maximum = settings->maximum;
    } else {
        runtime.reach_range_settings.reset();
        runtime.reach_range.disable();
        runtime.reach_history.clear();
    }
    return OPENDRIP_OK;
}
}

int opendrip_jvm_set_reach_range(const OpenDripJvmReachRangeV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_reach_range_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

int opendrip_jvm_get_reach_range(float* range) {
    if (!range) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        *range = runtime.reach_range.published_range();
    }
    return status;
}

int set_reach_hit_locked(const OpenDripJvmReachHitV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->enabled && settings->expand_bounds &&
        !std::isfinite(settings->bounds_expansion)))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (!settings || !settings->enabled) {
        runtime.reach_hit_policy.reset();
        runtime.hud_module_inputs.reach_bounds_expansion.reset();
        return OPENDRIP_OK;
    }
    if (!runtime.texture_native_class) {
        return OPENDRIP_HOST_FAILURE;
    }
    runtime.reach_hit_policy = opendrip::ReachHitPolicy{
        runtime.version == GameVersion::modern, settings->sprint_only != 0, settings->combo_only != 0,
        settings->expand_bounds != 0, settings->exclude_eye_level != 0, settings->combo_limit, settings->bounds_expansion,
    };
    runtime.hud_module_inputs.reach_bounds_expansion =
        settings->expand_bounds ? std::optional<float>{settings->bounds_expansion} : std::nullopt;
    return OPENDRIP_OK;
}

int set_reach_history_locked(const OpenDripJvmReachHistoryV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || (settings->history_length > 0 &&
        (!normalized(settings->red) || !normalized(settings->green) || !normalized(settings->blue))))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (!settings || settings->history_length <= 0) {
        runtime.reach_history_settings.reset();
        runtime.hud_module_inputs.reach_history_length = 0;
        runtime.reach_history.reset();
        return OPENDRIP_OK;
    }
    if (!runtime.texture_native_class || (settings->show_trail && !runtime.clear_native_class)) {
        return OPENDRIP_HOST_FAILURE;
    }
    runtime.reach_history_settings = *settings;
    runtime.hud_module_inputs.reach_history_length = settings->history_length;
    return OPENDRIP_OK;
}

int opendrip_jvm_set_reach_hit(const OpenDripJvmReachHitV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_reach_hit_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

int opendrip_jvm_set_reach_history(const OpenDripJvmReachHistoryV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_reach_history_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_blocking_axe_locked(const OpenDripJvmBlockingAxeV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.blocking_axe = opendrip::BlockingAxeOptions{
            settings->exclude_listed != 0,
            settings->exclude_teammates != 0,
            settings->exclude_classified_players != 0,
        };
    } else {
        runtime.blocking_axe.reset();
        if (runtime.blocking_axe_enabled()) {
            runtime.game.disable_blocking_axe_switch();
        } else {
            runtime.game.reset_blocking_axe();
        }
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_blocking_axe(const OpenDripJvmBlockingAxeV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_blocking_axe_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_blocking_axe_hold_locked(const OpenDripJvmBlockingAxeHoldV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.blocking_axe_hold_duration_ms = settings->duration_ms;
    } else {
        runtime.blocking_axe_hold_duration_ms.reset();
        if (!runtime.blocking_axe_enabled()) {
            runtime.game.reset_blocking_axe();
        }
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_blocking_axe_hold(const OpenDripJvmBlockingAxeHoldV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_blocking_axe_hold_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_blocking_axe_buckets_locked(const OpenDripJvmBlockingAxeBucketsV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || !std::isfinite(settings->water_setting))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && (settings->water || settings->lava)) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.blocking_axe_buckets = opendrip::BlockingAxeBucketOptions{
            settings->water != 0, settings->lava != 0, settings->water_setting,
        };
    } else {
        runtime.blocking_axe_buckets.reset();
        if (!runtime.blocking_axe_enabled()) {
            runtime.game.reset_blocking_axe();
        }
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_blocking_axe_buckets(const OpenDripJvmBlockingAxeBucketsV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_blocking_axe_buckets_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_blocking_axe_selection_locked(const OpenDripJvmBlockingAxeSelectionV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && (settings->weapon || settings->tool)) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.blocking_axe_selection = opendrip::BlockingAxeSelectionOptions{
            settings->weapon != 0, settings->tool != 0, settings->require_sneak != 0, settings->mining_ticks,
        };
    } else {
        runtime.blocking_axe_selection.reset();
        if (!runtime.blocking_axe_enabled()) {
            runtime.game.reset_blocking_axe();
        }
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_blocking_axe_selection(const OpenDripJvmBlockingAxeSelectionV1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_blocking_axe_selection_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_mushroom_stew_locked(const OpenDripJvmMushroomStewV1* settings) {
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.mushroom_stew = MushroomStewSettings{
            {settings->mode, settings->virtual_key, settings->health_threshold, settings->delay_ticks,
             settings->drop_bowl != 0},
            settings->include_axe != 0,
        };
    } else {
        runtime.mushroom_stew.reset();
        runtime.game.reset_mushroom_stew();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_mushroom_stew(const OpenDripJvmMushroomStewV1* settings) {
    if (settings && (settings->size != sizeof(*settings) || settings->virtual_key < 0 || settings->virtual_key > 255)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_mushroom_stew_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_module26_locked(const OpenDripJvmModule26V1* settings) {
    if (settings && (settings->size != sizeof(*settings) ||
        std::any_of(settings->action_keys, settings->action_keys + 6, [](int32_t key) { return key < 0 || key > 255; }))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        Module26Settings next;
        std::copy_n(settings->action_keys, next.options.action_keys.size(), next.options.action_keys.begin());
        next.options.repeat_delay = settings->repeat_delay_ms;
        next.options.health_threshold = settings->health_threshold;
        try {
            if (settings->splash_effect_substring) {
                next.splash_effect_substring = settings->splash_effect_substring;
            }
        } catch (const std::bad_alloc&) {
            return OPENDRIP_HOST_FAILURE;
        } catch (const std::length_error&) {
            return OPENDRIP_INVALID_ARGUMENT;
        }
        if (!runtime.module26_seeded) {
            runtime.module26 = opendrip::Module26(static_cast<uint32_t>(frame_clock_ns()));
            runtime.module26_seeded = true;
        }
        runtime.module26_settings = std::move(next);
    } else if (runtime.module26_settings) {
        runtime.module26_settings.reset();
        reset_module26();
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_module26(const OpenDripJvmModule26V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module26_locked(settings);
    if (result == OPENDRIP_OK) runtime.module26_control_effect.reset();
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_offhand_totem_locked(const OpenDripJvmOffhandTotemV1* settings) {
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    if (settings && settings->enabled) {
        if (runtime.version == GameVersion::modern && !runtime.clear_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        runtime.offhand_totem = opendrip::OffhandTotemOptions{
            settings->health_threshold, settings->delay_ms, settings->restore_offhand != 0,
        };
        runtime.offhand_totem_deactivating = false;
    } else if (runtime.offhand_totem) {
        runtime.offhand_totem.reset();
        runtime.offhand_totem_deactivating = runtime.version == GameVersion::modern;
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_offhand_totem(const OpenDripJvmOffhandTotemV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int result = set_offhand_totem_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

namespace {

int set_module39_locked(const OpenDripJvmModule39V1* settings) {
    if (settings && (settings->size != sizeof(*settings) || settings->virtual_key > 255 ||
        !std::isfinite(settings->speed) || settings->speed < 0.0f)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    std::optional<opendrip::Module39Options> options;
    if (settings && settings->enabled) {
        if (!runtime.texture_native_class) {
            return OPENDRIP_HOST_FAILURE;
        }
        options = opendrip::Module39Options{
            static_cast<int32_t>(settings->virtual_key), settings->orient_to_bed != 0, settings->restore_view != 0,
            settings->suppress_movement != 0, settings->speed, settings->aim_delay, settings->post_use_delay,
        };
    }
    try {
        runtime.module39.configure(options);
    } catch (const std::exception&) {
        return OPENDRIP_HOST_FAILURE;
    }
    return OPENDRIP_OK;
}

}

int opendrip_jvm_set_module39(const OpenDripJvmModule39V1* settings) {
    const std::lock_guard lock(runtime_mutex);
    const int result = set_module39_locked(settings);
    if (result == OPENDRIP_OK) ++runtime.control_revision;
    return result;
}

int opendrip_jvm_set_hud_panel_count(const OpenDripJvmHudPanelCountV1* status) {
    if (status && status->size != sizeof(*status)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int active = active_status();
    if (active == OPENDRIP_OK) {
        if (status) {
            runtime.hud_panel.status = *status;
        } else {
            runtime.hud_panel.status.available = 0;
        }
    }
    return active;
}

int opendrip_jvm_set_hud_panel_border_state(uint8_t state) {
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.hud_panel.border_state = state;
    }
    return status;
}

int opendrip_jvm_post_hud_panel_record(const OpenDripJvmHudPanelRecordV1* record) {
    if (!record || record->size != sizeof(*record) || !record->title || !record->body) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    try {
        runtime.hud_panel.records.post({record->id, record->title_argb, record->kind, record->use_accent,
                                        record->title, record->body});
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

int opendrip_jvm_clear_hud_panel_records() {
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.hud_panel.records.clear();
    }
    return status;
}

int opendrip_jvm_set_hud_panel_inbox(const OpenDripJvmHudPanelInboxV1* settings) {
    if (settings && settings->size != sizeof(*settings)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    auto& inbox = runtime.hud_panel_inbox;
    auto& panel = runtime.hud_panel;
    const bool was_available = panel.inbox_list_available.value_or(false);
    const bool list_available = settings && settings->list_available;
    if (settings && !inbox) {
        try {
            inbox = std::make_unique<opendrip::HudPanelInbox>();
        } catch (const std::bad_alloc&) {
            return OPENDRIP_HOST_FAILURE;
        }
    }
    if (was_available != list_available) {
        panel.records = {};
        panel.status = {sizeof(OpenDripJvmHudPanelCountV1), -1, panel.status.anchor, list_available};
        panel.border_state.reset();
        if (list_available) {
            panel.records.clear();
            panel.border_state = 0;
        }
    }
    if (settings) {
        inbox->ready = settings->ready != 0;
    } else {
        inbox.reset();
    }
    panel.inbox_list_available = settings ? std::optional(list_available) : std::nullopt;
    return OPENDRIP_OK;
}

int opendrip_jvm_enqueue_hud_panel_slot(const uint8_t* slot, size_t size) {
    static_assert(OPENDRIP_JVM_HUD_PANEL_SLOT_SIZE == opendrip::HudPanelInboxSlot::size);
    if (!slot || size != OPENDRIP_JVM_HUD_PANEL_SLOT_SIZE) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    const auto& inbox = runtime.hud_panel_inbox;
    return inbox ? inbox->enqueue(slot, size) : OPENDRIP_NOT_STARTED;
}

int opendrip_jvm_dismiss_hud_panel() {
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        dismiss_panel(runtime.hud_panel);
    }
    return status;
}

int opendrip_jvm_scroll_hud_panel(int32_t wheel_delta) {
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        scroll_panel(runtime.hud_panel, wheel_delta);
    }
    return status;
}

int opendrip_jvm_set_hud_panel_text_scale(float scale) {
    if (!valid_panel_text_scale(scale)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK) {
        runtime.hud_panel.text_scale = scale;
    }
    return status;
}

int opendrip_jvm_set_hud_panel_input_bytes(uint8_t enabled) {
    if (enabled > 1) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status == OPENDRIP_OK && runtime.hud_panel.byte_input != (enabled != 0)) {
        runtime.hud_panel.byte_input = enabled != 0;
        runtime.panel_input.high_surrogate = 0;
    }
    return status;
}

int opendrip_jvm_edit_hud_panel(uint32_t key, uint8_t shift, uint8_t control) {
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    auto& panel = runtime.hud_panel;
    if (status != OPENDRIP_OK || !panel.unread.panel_open) {
        return status;
    }
    try {
        return edit_panel(panel, key, shift != 0, control != 0);
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

int opendrip_jvm_insert_hud_panel_text(const char* text, uint8_t paste) {
    if (!text) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    auto& panel = runtime.hud_panel;
    if (status != OPENDRIP_OK || !panel.unread.panel_open) {
        return status;
    }
    try {
        return panel.composer().insert(text, paste != 0) ? OPENDRIP_OK : OPENDRIP_INVALID_ARGUMENT;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

int opendrip_jvm_copy_hud_panel_selection(char* destination, size_t capacity, size_t* required, uint8_t cut) {
    if (!required || (!destination && capacity)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    auto& panel = runtime.hud_panel;
    auto& composer = panel.composer();
    const auto selected = panel.unread.panel_open ? composer.selected_text() : std::string_view{};
    const int result = copy_panel_text(selected, destination, capacity, required);
    if (result == OPENDRIP_OK && destination && cut && *required) {
        composer.erase_selection();
    }
    return result;
}

int opendrip_jvm_take_hud_panel_submission(char* destination, size_t capacity, size_t* required) {
    if (!required || (!destination && capacity)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    auto& outbox = runtime.hud_panel.outbox;
    const auto* event = outbox.front();
    if (event && event->tag != opendrip::HudPanelSlotTag::submission) {
        *required = 0;
        return OPENDRIP_BUSY;
    }
    const auto text = event ? std::string_view(event->text) : std::string_view{};
    const int result = copy_panel_text(text, destination, capacity, required);
    if (result == OPENDRIP_OK && destination && *required) {
        outbox.pop();
    }
    return result;
}

int opendrip_jvm_set_hud_panel_outbound(uint8_t enabled) {
    if (enabled > 1) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    runtime.hud_panel.outbox.native_mode = enabled != 0;
    return OPENDRIP_OK;
}

int opendrip_jvm_take_hud_panel_outbound_slot(uint8_t* destination, size_t capacity, size_t* required) {
    static_assert(OPENDRIP_JVM_HUD_PANEL_SLOT_SIZE == opendrip::hud_panel_slot_size);
    if (!required || (!destination && capacity)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    auto& outbox = runtime.hud_panel.outbox;
    const auto* event = outbox.front();
    *required = event ? OPENDRIP_JVM_HUD_PANEL_SLOT_SIZE : 0;
    if (!destination || !event) {
        return OPENDRIP_OK;
    }
    if (capacity < *required) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    event->copy_slot(destination);
    outbox.pop();
    return OPENDRIP_OK;
}

static int set_hud_list_locked(const OpenDripJvmHudListV1* list, HudModuleListSource source) {
    const bool live = source == HudModuleListSource::live;
    if (!list || (!live && !list->module_count)) {
        runtime.module_list_draft = runtime.module_list_appearance();
        runtime.module_list.reset();
        runtime.module_list_visible = false;
        ++runtime.control_revision;
        return OPENDRIP_OK;
    }
    const float text_size = list->font_scale * 10.0f;
    if ((list->module_count && !list->modules) ||
        !(text_size > 1.0f) || text_size >= static_cast<float>(std::numeric_limits<int>::max())) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const uint64_t now_ms = input_wall_millis();
    auto input = *list;
    std::array<OpenDripHudModule, hud_module_catalog.size()> modules{};
    if (live) {
        if (list->module_count > modules.size()) {
            return OPENDRIP_INVALID_ARGUMENT;
        }
        for (size_t index = 0; index < list->module_count; ++index) {
            const auto& row = list->modules[index];
            if (!row.id || row.id > modules.size() || modules[row.id - 1].id) {
                return OPENDRIP_INVALID_ARGUMENT;
            }
            modules[row.id - 1] = row;
        }
        for (size_t index = 0; index < modules.size(); ++index) {
            auto& row = modules[index];
            const auto& entry = hud_module_catalog[index];
            const auto& state = runtime.observed_modules[index];
            row.id = static_cast<uint32_t>(index + 1);
            row.category = entry.category;
            row.listed = entry.listed;
            row.enabled = state.enabled;
            row.transition_ms = state.transition_ms(now_ms);
            if (!row.name) {
                row.name = entry.name;
            }
        }
        input.frame_ms = now_ms;
        input.modules = modules.data();
        input.module_count = modules.size();
    } else {
        for (size_t index = 0; index < list->module_count; ++index) {
            if (!list->modules[index].name) {
                return OPENDRIP_INVALID_ARGUMENT;
            }
        }
    }
    try {
        runtime.module_list = std::make_shared<opendrip::HudModuleList>(input, source, now_ms);
        runtime.module_list_visible = true;
        ++runtime.control_revision;
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

static int set_hud_list(const OpenDripJvmHudListV1* list, HudModuleListSource source) {
    if (list ? list->size != sizeof(*list) : source != HudModuleListSource::live) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    return status == OPENDRIP_OK ? set_hud_list_locked(list, source) : status;
}

int opendrip_jvm_set_hud_list(const OpenDripJvmHudListV1* list) {
    return set_hud_list(list, HudModuleListSource::plain);
}

int opendrip_jvm_set_hud_list_catalog(const OpenDripJvmHudListV1* list) {
    return set_hud_list(list, HudModuleListSource::catalog);
}

int opendrip_jvm_set_hud_list_live(const OpenDripJvmHudListV1* list) {
    return set_hud_list(list, HudModuleListSource::live);
}

static void set_hud_module_key_locked(uint32_t module_id, uint8_t virtual_key) noexcept {
    auto& key = runtime.hud_module_inputs.virtual_keys[module_id - 1];
    if (key != virtual_key) {
        key = virtual_key;
        ++runtime.control_revision;
    }
}

int opendrip_jvm_set_hud_module_key(uint32_t module_id, uint32_t virtual_key) {
    if (!module_id || module_id > hud_module_catalog.size() || virtual_key > 255) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    if (const int status = active_status(); status != OPENDRIP_OK) {
        return status;
    }
    set_hud_module_key_locked(module_id, static_cast<uint8_t>(virtual_key));
    return OPENDRIP_OK;
}

int opendrip_jvm_post_notice(const OpenDripHudNoticeEventV1* event) {
    if (!event || event->size != sizeof(*event)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    try {
        auto notice = *event;
        notice.lowercase = notice.lowercase || runtime.hud_settings.lowercase_notices;
        runtime.notices.push(notice, notice_wall_clock);
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

int opendrip_jvm_set_hud_status(const OpenDripHudStatusV1* status) {
    if (status && status->size != sizeof(*status)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int active = active_status();
    if (active != OPENDRIP_OK) {
        return active;
    }
    runtime.status_host_owned = status != nullptr;
    try {
        runtime.notices.set_status(status);
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

int opendrip_jvm_get_self_status(OpenDripJvmSelfStatusV1* status) {
    if (!status || status->size != sizeof(*status)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int active = active_status();
    if (active != OPENDRIP_OK) {
        return active;
    }
    status->state = runtime.self_status_state;
    status->count = runtime.self_status_count;
    std::snprintf(status->message, sizeof(status->message), "%s", runtime.self_status_message.c_str());
    return OPENDRIP_OK;
}

int opendrip_jvm_post_module_change(const char* name, int enabled) {
    if (!name) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const std::lock_guard lock(runtime_mutex);
    const int status = active_status();
    if (status != OPENDRIP_OK) {
        return status;
    }
    try {
        runtime.notices.collect_module_change(name, enabled != 0, runtime.hud_settings.lowercase_notices != 0);
        publish_self_status(enabled ? 4 : 3, enabled ? "Module has been enabled" : "Module has been disabled");
        return OPENDRIP_OK;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

int opendrip_jvm_stop() {
    const std::lock_guard lock(runtime_mutex);
    if (runtime.mode != Mode::idle) {
        module14_requested.store(false, std::memory_order_relaxed);
        runtime.game.reset_blocking_axe_hold();
        runtime.game.reset_mushroom_stew();
        runtime.game.reset_offhand_totem();
        reset_module26();
        reset_module28();
        runtime.module39.configure(std::nullopt);
        runtime.mode = Mode::stopping;
    }
    return OPENDRIP_OK;
}

#include "control_settings.inc"
