#pragma once

#include <jni.h>
#include <jvmti.h>

#include <array>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>

#include "../modules/utility/refill_inventory_hint.hpp"
#include "../modules/visual/target_indicator.hpp"
#include "../render/world_depth_gl.hpp"
#include "../render/world_texture_state.hpp"
#include "../modules/visual/bed_plates_layout.hpp"
#include "../modules/visual/block_esp_mesh.hpp"
#include "../modules/utility/auto_item.hpp"
#include "../modules/utility/auto_item_buckets.hpp"
#include "../modules/utility/auto_item_hold.hpp"
#include "../modules/utility/auto_item_selection.hpp"
#include "../modules/utility/auto_soup.hpp"
#include "../modules/utility/auto_totem.hpp"
#include "../modules/visual/item_esp_labels.hpp"
#include "../modules/visual/fireballs_warning.hpp"
#include "../modules/visual/tracers.hpp"
#include "../modules/movement/fake_lag.hpp"
#include "../modules/settings/options_brightness.hpp"
#include "../modules/visual/trajectories.hpp"
#include "../modules/visual/freelook.hpp"
#include "../modules/visual/freelook_transform.hpp"
#include "visual/bed_plates_world.hpp"
#include "visual/fireballs_camera.hpp"
#include "visual/radar.hpp"
#include "visual/player_esp_skeleton_inputs.hpp"
#include "combat/aim_assist_inputs.hpp"
#include "jni_objects.hpp"
#include "mouse_controls.hpp"
#include "visual/freelook_inputs.hpp"
#include "world_entity_frame.hpp"

namespace opendrip {

struct FastBreakSettings;
struct FastPlaceSettings;
class InteractionDelayState;
struct NativeReadGatePolicy;
class NativeReadGate;
class WriteDelayState;

class PlayerTagLegacyFont;

enum class GameVersion { legacy, modern };
enum class HudView { hidden, game, chat };
using LegacyCameraSetup = void (*)(JNIEnv*, jobject, jmethodID, jfloat);

class LegacyTracerCamera {
public:
    LegacyTracerCamera() = default;
    ~LegacyTracerCamera();

    LegacyTracerCamera(const LegacyTracerCamera&) = delete;
    LegacyTracerCamera& operator=(const LegacyTracerCamera&) = delete;

    void restore() noexcept;

private:
    friend class Minecraft;
    std::optional<FireballWarningMatrix> capture(JNIEnv* env, jclass client_type, jobject client,
                                                 jobject settings, jfieldID option, float partial, LegacyCameraSetup setup);

    std::optional<LocalFrame> locals_;
    JNIEnv* env_ = nullptr;
    jobject settings_ = nullptr;
    jfieldID option_ = nullptr;
    int matrix_mode_ = 0;
    FireballWarningMatrix model_view_{};
    FireballWarningMatrix projection_{};
};

struct PlayerExclusionRules;
class ReachHistory;
class ReachHitState;
struct ReachHitPolicy;
struct SecondaryAssociationPolicy;
class SecondaryAssociation;
class Module1;
struct Module1Options;
class Module7;
struct Module7Options;
struct Module7Host;
struct Module7Sources;
class Module15Transfer;
struct Module15TransferOptions;
struct Module15TransferQueries;
class Module33Refill;
class ContainerInputQueue;
struct Module33RefillOptions;
struct Module33RefillQueries;
class Module34;
struct Module34Options;
struct Module34Frame;
struct Module34Sources;
class Module13;
struct Module13Options;
struct Module14Record;
class Module26;
struct Module26Options;
class Module35;
class Module36;
class Module36Geometry;
struct Module36Options;
class Module37;
class Module28;
struct Module28Buttons;
struct Module28Options;
struct Module37Options;
class Module38;
struct Module38Options;
class Module39Runtime;
class Module44;
struct Module44Options;
enum class Module39Stage;
struct Module39InputContext;
class ScheduledWindowEvents;
class ScheduledWindowRoute;
class ScheduledBindings;

struct PanelHostState {
    bool screen_open;
    bool chat_open;
    bool phase_ready;
};

struct TrajectoryHeldPrediction {
    TrajectoryPath path;
    TrajectoryHeldReplayState replay;
};

struct TrajectoryDrawFrame {
    TrajectoryPath path;
    float yaw;
};

class LoadedClasses {
public:
    LoadedClasses(JNIEnv* env, jvmtiEnv* ti);
    ~LoadedClasses();
    LoadedClasses(const LoadedClasses&) = delete;
    LoadedClasses& operator=(const LoadedClasses&) = delete;

    jclass find(const char* signature, jobject loader = nullptr, bool match_loader = false) const;

private:
    JNIEnv* env_;
    jvmtiEnv* ti_;
    jint count_ = 0;
    jclass* classes_ = nullptr;
    std::unordered_multimap<std::string, jclass> signatures_;
};

bool clear_jni_error(JNIEnv* env);

class Minecraft {
public:
    bool bind(JNIEnv* env, jvmtiEnv* ti, const LoadedClasses& classes, GameVersion version);
    bool shared_host_layout() const noexcept { return shared_host_layout_; }
    bool requested_host_layout() const noexcept { return requested_host_layout_; }
    int32_t scene_texture(JNIEnv* env) const;
    // Local live-test control: create or load an integrated singleplayer world.
    bool launch_integrated_world(JNIEnv* env, GameVersion version, const std::string& folder,
                                 const std::string& name);
    bool read_legacy_clear_color(JNIEnv* env, std::array<float, 4>& color);
    bool write_legacy_clear_color(JNIEnv* env, const std::array<float, 4>& color) const;
    std::optional<bool> read_world_cull(JNIEnv* env, GameVersion version);
    std::optional<WorldDepthState> read_world_depth(JNIEnv* env, GameVersion version);
    bool read_world_blend_enabled(JNIEnv* env, GameVersion version);
    std::optional<WorldAlphaState> read_legacy_world_alpha(JNIEnv* env);
    void publish_legacy_world_alpha(JNIEnv* env, const WorldAlphaState& alpha) const;
    bool read_legacy_world_lighting(JNIEnv* env);
    void publish_legacy_world_lighting(JNIEnv* env, bool enabled) const;
    WorldTextureState read_world_texture_state(JNIEnv* env, GameVersion version);
    void publish_world_texture_state(JNIEnv* env, const WorldTextureState& textures) const;
    void publish_world_blend(JNIEnv* env, const WorldBlendState& blend) const;
    void publish_world_cull(JNIEnv* env, bool enabled = true) const;
    bool publish_world_depth(JNIEnv* env, const WorldDepthState& depth) const;
    std::optional<uint32_t> main_framebuffer(JNIEnv* env) const;
    HudView hud_view(JNIEnv* env, bool require_camera = true);
    bool hud_stage16_eye_source_available(GameVersion version) const noexcept {
        return !camera_entity_ || world_view_camera_.entity ||
               (version == GameVersion::modern && world_eye_history_.initialized());
    }
    std::optional<int32_t> hud_gui_tick(JNIEnv* env);
    std::optional<int32_t> hud_display_dimension(JNIEnv* env, bool width) const;
    std::optional<std::array<float, 2>> world_outline_size(JNIEnv* env, GameVersion version) const;
    std::optional<PanelHostState> panel_host_state(JNIEnv* env, bool check_phase_references = false);
    bool set_panel_cursor(JNIEnv* env, GameVersion version, bool capture);
    jmethodID view_override_world_pass() const noexcept { return view_override_world_pass_; }
    jmethodID view_override_orient() const noexcept { return view_override_orient_; }
    bool view_override_active() const noexcept { return view_override_camera_ != nullptr; }
    bool view_override_rendering() const noexcept { return view_override_frame_.has_value(); }
    bool needs_view_translation(float x, float y, float z) const noexcept {
        return view_override_transform_.needs_translation(x, y, z, view_distances_);
    }
    bool needs_view_rotation(float x, float y) const noexcept {
        return view_override_transform_.needs_rotation(x, y);
    }
    void update_view_override(JNIEnv* env, bool requested, bool configured);
    void add_view_motion(int32_t x, int32_t y) noexcept;
    bool add_view_wheel(int32_t delta, bool enabled) noexcept;
    void reset_view_distance() noexcept;
    void begin_view_override_pass(JNIEnv* env, bool allowed, bool configured, const OpenDripJvmViewDistanceV1* distance);
    void replay_view_override_camera(JNIEnv* env, jobject renderer, jmethodID setup_camera, jfloat partial);
    ViewTranslationMatch match_view_translation(float x, float y, float z) noexcept;
    std::optional<ViewRotationMatch> match_view_rotation(JNIEnv* env, float angle, float x, float y);
    ViewRotation update_view_display(JNIEnv* env, ViewRotationAxis axis, bool clamp_pitch);
    void sync_view_renderer(JNIEnv* env, std::optional<ViewRotationAxis> axis = std::nullopt);
    void end_view_override_pass() noexcept;
    void finish_view_override_frame() noexcept;
    bool stop_view_override(JNIEnv* env, bool restore_terrain = false);
    void refresh_inventory_counts(JNIEnv* env, GameVersion version, HudInventoryHint* hint, bool depth_stage);
    void refresh_radar(JNIEnv* env, GameVersion version, HudRadar* radar,
                       const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster,
                       const HudPlayerExclusions* exclusions, float partial);
    std::optional<HudRadarView> radar_view(JNIEnv* env, GameVersion version, float partial);
    void refresh_player_exclusions(JNIEnv* env, GameVersion version, const PlayerExclusionRules& rules,
                                   HudPlayerExclusions& exclusions);
    void sample_backtrack(JNIEnv* env, GameVersion version, const NativeReadGatePolicy& policy, bool allow_axe,
                          const OpenDripJvmHudRadarPolicyV1& colors, const HudRadarRosterState& roster,
                          const HudPlayerExclusions* exclusions, world_entities::WorldEntityFrame* entities,
                          bool allowed, uint64_t frame_millis, uint64_t secondary_activity, NativeReadGate& state);
    void sample_lag_range(JNIEnv* env, GameVersion version, const OpenDripJvmLagRangeV1& settings,
                          const OpenDripJvmHudRadarPolicyV1& colors, const HudRadarRosterState& roster,
                          const HudPlayerExclusions* exclusions, world_entities::WorldEntityFrame* entities,
                          bool allowed, uint64_t frame_millis, WriteDelayState& state, std::mt19937& random);
    jobject radar_target_player(JNIEnv* env, GameVersion version) const;
    std::optional<TrackedAssociationHostSnapshot> sample_tracked_association(
        JNIEnv* env, GameVersion version, const TrackedAssociationOptions& options,
        const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster,
        const HudPlayerExclusions* exclusions, TrackedAssociation* phase6, TrackedAssociationFrame& frame,
        const std::function<bool()>& attack_active, float partial);
    world_entities::EntitySample* tracked_association_turn_target(
        JNIEnv* env, GameVersion version, int32_t target_mode, int32_t candidate_id);
    std::optional<TrackedAssociationTurnInput> sample_tracked_association_turn(
        JNIEnv* env, GameVersion version, const TrackedAssociationHostSnapshot& host,
        world_entities::EntitySample& target, int32_t point_mode, float partial) const;
    bool apply_tracked_association_turn(JNIEnv* env, GameVersion version, const TrackedAssociationHostSnapshot& host,
                                       float mouse_x, float mouse_y);
    void sample_secondary_association(JNIEnv* env, GameVersion version, const SecondaryAssociationPolicy& policy,
                                      std::optional<int32_t> tick,
                                      const OpenDripJvmHudRadarPolicyV1& radar, const HudRadarRosterState& roster,
                                      const HudPlayerExclusions* exclusions, bool allowed, bool manual_attack,
                                      int32_t higher_priority_id, int32_t lower_priority_id,
                                      SecondaryAssociation& association, Module35& sprint,
                                      std::optional<bool>& frame_sprinting, ScheduledWindowEvents* window_events,
                                      ScheduledWindowRoute& window_route, bool* pressed);
    void sample_blocking_axe(JNIEnv* env, GameVersion version, std::optional<int32_t> tick,
                             const BlockingAxeOptions* options,
                             const BlockingAxeBucketOptions* buckets, const BlockingAxeSelectionOptions* selection,
                             std::optional<int32_t> hold_duration_ms, ScheduledWindowEvents& window_events,
                             const OpenDripJvmHudRadarPolicyV1& radar, const HudRadarRosterState& roster,
                             const HudPlayerExclusions* exclusions, bool allowed, bool interlocked);
    void sample_input_phase(JNIEnv* env, GameVersion version, Module39Runtime& module, Module39Stage stage,
                            bool allowed, double elapsed, Module39InputContext input, bool run_stage, bool stopping = false,
                            ScheduledWindowEvents* window_events = nullptr, ScheduledWindowRoute* window_route = nullptr,
                            std::optional<int32_t> phase_one_tick = std::nullopt);
    bool blocking_axe_active() const noexcept { return blocking_axe_.active(); }
    void latch_blocking_axe_attack(bool pressed) noexcept { blocking_axe_selection_.latch_attack(pressed); }
    void reset_blocking_axe() noexcept;
    void reset_blocking_axe_hold() noexcept;
    void set_blocking_axe_hold_window(uintptr_t window) noexcept;
    void disable_blocking_axe_switch() noexcept { blocking_axe_.reset(); }
    void seed_blocking_axe_buckets(uint32_t seed) noexcept { blocking_axe_bucket_rng_.seed(seed); }
    bool mushroom_stew_key(const MushroomStewOptions& options, int32_t key, bool was_down, bool pressed) noexcept {
        return mushroom_stew_.key(options, key, was_down, pressed);
    }
    void sample_mushroom_stew(JNIEnv* env, GameVersion version, const MushroomStewOptions& options, bool include_axe,
                              bool allowed, ScheduledWindowEvents& windows, ScheduledBindings& bindings);
    void reset_mushroom_stew() noexcept {
        mushroom_stew_.reset();
        mushroom_stew_tick_.reset();
    }
    void seed_mushroom_stew(uint32_t seed) noexcept { mushroom_stew_rng_.seed(seed); }
    void sample_offhand_totem(JNIEnv* env, const OffhandTotemOptions* options, bool allowed, ScheduledBindings& bindings);
    void seed_offhand_totem(uint32_t seed) noexcept { offhand_totem_rng_.seed(seed); }
    void reset_offhand_totem() noexcept {
        offhand_totem_ = {};
    }
    bool capture_warning_projection(JNIEnv* env, FireballWarningMatrix& projection);
    std::optional<FireballWarningCamera> player_arrow_camera(JNIEnv* env, GameVersion version,
                                                            const WorldViewMatrices& matrices, float partial);
    bool hud_host_available(JNIEnv* env) const;
    bool input_screen_closed(JNIEnv* env) const;
    std::optional<PlayerTracerView> player_tracer_view(JNIEnv* env, GameVersion version,
                                                       const FireballWarningCamera& camera,
                                                       const WorldViewHistory& history, LegacyCameraSetup setup,
                                                       LegacyTracerCamera& legacy_camera);
    std::optional<int32_t> world_texture_tick(JNIEnv* env, bool* frame_available);
    void advance_world_eye(JNIEnv* env);
    bool world_frame_available() const noexcept {
        return world_view_world_ && world_view_player_ && world_view_settings_;
    }
    bool world_draw_ready() const noexcept {
        return world_frame_available() && world_view_camera_.entity;
    }
    void rebuild_world_frame(JNIEnv* env, GameVersion version, bool window_allows_input);
    void clear_host_samples(JNIEnv* env) noexcept;
    std::optional<float> frame_partial(JNIEnv* env, GameVersion version) const;
    std::optional<FireballWarningCamera> world_camera(JNIEnv* env, GameVersion version,
                                                    const FireballWarningMatrix* projection,
                                                    WorldViewHistory* history = nullptr);
    bool refresh_dropped_items(JNIEnv* env, GameVersion version, const DroppedItemConfig& settings,
                               bool allow_axe, const FireballWarningPosition& origin);
    std::vector<DroppedItemLabel> collect_dropped_item_labels(const WorldViewHistory& history);
    const auto& dropped_item_records() const { return dropped_items_.records(); }
    bool refresh_player_skeletons(JNIEnv* env, GameVersion version, const OpenDripJvmHudRadarPolicyV1& policy,
                                  const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions,
                                  const PlayerSkeletonCaptureOptions& options);
    void clear_player_skeletons() noexcept;
    bool take_player_gpu_publication() noexcept;
    const auto& player_skeletons() const noexcept { return player_skeletons_.primary; }
    const auto& player_tag_inputs() const noexcept { return player_skeletons_.primary_tags; }
    const auto& player_equipment_inputs() const noexcept { return player_skeletons_.primary_equipment; }
    bool has_player_overlay_alternate() const noexcept { return !player_skeletons_.alternate.empty(); }
    bool player_render_ready(JNIEnv* env);
    bool bind_player_tag_legacy_font(JNIEnv* env, PlayerTagLegacyFont& font) const;
    std::uint64_t player_skeleton_revision() const noexcept { return player_skeleton_revision_; }
    PositionTrailCaptureFrame position_trail_frame(JNIEnv* env, GameVersion version, bool allow_axe, bool& world_changed);
    std::optional<bool> has_nearby_trail_player(JNIEnv* env, GameVersion version,
                                                const PositionTrailPositionReader& position,
                                                const HudRadarRoster* roster, const HudPlayerExclusions* exclusions);
    std::optional<float> position_trail_height(JNIEnv* env, GameVersion version) const;
    void refresh_block_highlights(JNIEnv* env, GameVersion version, const BlockHighlightPaletteConfig& config);
    const BlockHighlightMesh* block_highlight_mesh(JNIEnv* env, std::int32_t version_selection,
                                                   const BlockHighlightPaletteConfig& config, bool effects);
    std::uint64_t block_highlight_mesh_revision() const noexcept { return block_highlight_mesh_revision_; }
    std::optional<AssociatedMarkerInput> associated_marker_input(
        JNIEnv* env, GameVersion version, int32_t id, int32_t mode, const FireballWarningCamera& camera,
        const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster, uint64_t now_ms,
        void (*begin_draw)(), std::optional<std::array<float, 3>> color_override = std::nullopt);
    void refresh_trajectory(JNIEnv* env, GameVersion version, const OpenDripJvmTrajectoryV1& settings,
                            int32_t gui_tick, std::optional<TrajectoryHeldPrediction>& held,
                            int32_t& published_hit);
    std::optional<TrajectoryDrawFrame> replay_trajectory(JNIEnv* env, GameVersion version, float partial,
                                                        TrajectoryHeldPrediction& held);
    const auto& flying_trajectories() const { return flying_trajectories_; }
    world_entities::WorldEntityFrame& world_entity_frame() noexcept { return world_entities_; }
    void refresh_reach_history(JNIEnv* env, GameVersion version, const OpenDripJvmReachHistoryV1& settings,
                               const OpenDripJvmHudRadarPolicyV1& radar_policy, const HudRadarRoster* roster,
                               const HudPlayerExclusions* exclusions, float range, bool require_chase,
                               ReachHistory& history);
    bool reach_history_models(JNIEnv* env, GameVersion version, const ReachHistory& history,
                              const FireballWarningPosition& origin, std::vector<FireballWarningMatrix>& models);
    void refresh_reach_hit(JNIEnv* env, GameVersion version, const ReachHitPolicy& policy, float range,
                           const ReachHistory* history, ReachHitState& state);
    void sample_interaction_delays(JNIEnv* env, GameVersion version, const FastBreakSettings* fast_break,
                                   const FastPlaceSettings* fast_place, bool module39_active, InteractionDelayState& state);
    void sample_module1(JNIEnv* env, GameVersion version, const Module1Options& options, Module1& module,
                        Module35& sprint, int32_t associated_id, bool allowed,
                        ScheduledWindowRoute& route, std::optional<bool>& frame_sprinting);
    void sample_module7_phase_one(JNIEnv* env, GameVersion version, Module7& state, bool input_allowed);
    void sample_module7_phase_five(JNIEnv* env, GameVersion version, const Module7Options& options, Module7& state,
                                   bool input_allowed, bool allow_axe, uintptr_t window, const Module7Host& output,
                                   const Module7Sources& sources);
    void sample_module15_transfer(JNIEnv* env, GameVersion version, const Module15TransferOptions* options,
                                  Module15Transfer& state, bool phase_five, bool input_allowed, bool allow_axe,
                                  const std::array<std::string_view, 2>& titles, const Module15TransferQueries& outputs,
                                  void (*click_slot_at)(void*, int32_t, int32_t));
    void sample_module33_refill(JNIEnv* env, GameVersion version, const Module33RefillOptions* options,
                                Module33Refill& state, bool phase_five, bool input_allowed, bool allow_axe,
                                uint64_t now_ms, std::string_view effect_substring, const Module33RefillQueries& outputs,
                                void (*click_slot_at)(void*, int32_t, int32_t));
    void sample_module34(JNIEnv* env, GameVersion version, const Module34Options& options, Module34& state,
                         bool input_allowed, Module34Frame frame, const Module34Sources& sources);
    bool dispatch_container_input(JNIEnv* env, GameVersion version, bool input_allowed,
                                        ScheduledWindowRoute& route, ContainerInputQueue& input);
    void sample_module13(JNIEnv* env, GameVersion version, const Module13Options* options, Module13& state,
                         bool input_allowed, ScheduledWindowRoute& route);
    bool sample_module14_entities(JNIEnv* env, GameVersion version, const OpenDripJvmHudRadarPolicyV1& policy,
                                  const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions,
                                  bool hide_excluded, int32_t associated_id, std::vector<Module14Record>& records);
    void sample_module26(JNIEnv* env, GameVersion version, const Module26Options& options, Module26& state,
                         std::string_view splash_effect_substring, bool input_allowed,
                         ScheduledWindowEvents& events, ScheduledWindowRoute& route);
    void sample_module28(JNIEnv* env, GameVersion version, const Module28Options& options, Module28& state,
                         const Module28Buttons& buttons);
    void sample_module35(JNIEnv* env, GameVersion version, Module35& state, bool input_allowed, bool deactivating,
                         std::optional<bool>* frame_sprinting);
    void sample_module37(JNIEnv* env, GameVersion version, const Module37Options* options, Module37& state,
                         bool phase_six, bool trail_active, uint64_t now, bool (*key_down)(int32_t));
    void sample_module36(JNIEnv* env, GameVersion version, const Module36Options& options, Module36& state,
                         Module36Geometry& geometry, const OpenDripJvmHudRadarPolicyV1& radar,
                         const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions, bool allowed,
                         bool deactivating, bool secondary_enabled, uint64_t secondary_attack_millis,
                         ScheduledWindowEvents& events, ScheduledWindowRoute& route);
    void sample_module38(JNIEnv* env, GameVersion version, Module38Options& options, Module38& state,
                         uint64_t now, std::optional<uint64_t> last_secondary_attack,
                         bool input_allowed, ScheduledWindowRoute& route);
    void sample_module44(JNIEnv* env, GameVersion version, const Module44Options& options, Module44& state,
                         bool input_allowed);
    void refresh_fireball_warning(JNIEnv* env, GameVersion version, FireballWarning& warning,
                                  const WorldViewMatrices* matrices, std::optional<float> partial);
    void refresh_bed_labels(JNIEnv* env, GameVersion version, BedLabels* labels);
    std::optional<BedLabelView> bed_label_view(JNIEnv* env, GameVersion version, const WorldViewMatrices& matrices,
                                              float partial);
    void advance_brightness(JNIEnv* env, bool enabled, double elapsed_seconds);
    bool stop(JNIEnv* env);
    void release(JNIEnv* env);

private:
    struct GammaHost;
    jobject current_render_target(JNIEnv* env, jfieldID target_field) const;
    bool framebuffer_supported(JNIEnv* env) const;
    std::optional<jobject> boxed_gamma(JNIEnv* env, jobject settings) const;
    std::optional<int32_t> gui_tick(JNIEnv* env, jobject client);
    void post_blocking_axe_hold(BlockingAxeHoldAction action) const noexcept;
    bool sample_blocking_axe_buckets(JNIEnv* env, GameVersion version, jobject client, jobject player,
                                    const BlockingAxeBucketOptions& settings, ScheduledWindowEvents& window_events);
    void clear_block_highlights();
    struct HudSampleHost {
        jobject client;
        jobject world;
        jobject player;
    };
    struct HudSampleIdentity {
        bool matches(JNIEnv* env, const HudSampleHost& host) const;
        bool capture(JNIEnv* env, const HudSampleHost& host);
        void clear(JNIEnv* env);

        jweak world = nullptr;
        jweak player = nullptr;
    };
    std::optional<HudSampleHost> hud_sample_host(JNIEnv* env) const;
    jobject hud_sample_settings(JNIEnv* env, const HudSampleHost& host) const;
    void clear_world_view(JNIEnv* env) noexcept;
    bool bind_legacy_clear_color(JNIEnv* env);
    struct WorldRasterBinding {
        jobject state = nullptr;
        jfieldID capability = nullptr;
        jfieldID enabled = nullptr;
        jfieldID function = nullptr;
        jfieldID write = nullptr;
        jfieldID source = nullptr;
        jfieldID destination = nullptr;
        jfieldID reference = nullptr;
    };
    enum class WorldRasterKind { cull, depth, blend, lighting, alpha };
    bool bind_world_raster(JNIEnv* env, GameVersion version, WorldRasterKind kind, WorldRasterBinding& binding);
    static bool read_world_test(JNIEnv* env, const WorldRasterBinding& binding);
    static void write_world_test(JNIEnv* env, const WorldRasterBinding& binding, bool enabled);
    struct WorldTextureBinding {
        jclass manager = nullptr;
        std::array<jobject, 4> records{};
        jfieldID active = nullptr;
        jfieldID name = nullptr;
        jfieldID capability = nullptr;
        jfieldID enabled = nullptr;
        bool ready = false;
    };
    bool bind_world_texture_state(JNIEnv* env, GameVersion version);
    const WorldViewEndpoints* world_view_endpoints(JNIEnv* env, GameVersion version);
    std::optional<bool> is_chat_screen(JNIEnv* env, jobject screen);

    struct ViewOverrideHost {
        jobject client;
        jobject world;
        jobject settings;
        jobject camera;
    };
    std::optional<ViewOverrideHost> view_override_host(JNIEnv* env) const;

    jclass client_class_ = nullptr;
    jclass double_class_ = nullptr;
    jclass framebuffer_helper_ = nullptr;
    jclass chat_class_ = nullptr;
    jobject legacy_clear_color_ = nullptr;
    std::array<jfieldID, 4> legacy_clear_color_fields_{};
    WorldRasterBinding world_cull_;
    WorldRasterBinding world_depth_;
    WorldRasterBinding world_blend_;
    WorldRasterBinding world_lighting_;
    WorldRasterBinding world_alpha_;
    WorldTextureBinding world_texture_;
    jfieldID instance_ = nullptr;
    jfieldID settings_ = nullptr;
    jfieldID player_ = nullptr;
    jfieldID world_ = nullptr;
    jfieldID gamma_ = nullptr;
    bool direct_double_gamma_ = false;
    bool shared_host_layout_ = false;
    bool requested_host_layout_ = false;
    jfieldID option_value_ = nullptr;
    jfieldID double_value_ = nullptr;
    jfieldID render_target_ = nullptr;
    jfieldID color_texture_ = nullptr;
    jfieldID main_render_target_ = nullptr;
    jfieldID framebuffer_id_ = nullptr;
    jmethodID framebuffer_enabled_ = nullptr;
    jfieldID current_screen_ = nullptr;
    float module37_timer_factor_ = 1.0f;
    jfieldID camera_entity_ = nullptr;
    LegacyViewOverrideInputs view_override_inputs_;
    jmethodID view_override_world_pass_ = nullptr;
    jmethodID view_override_orient_ = nullptr;
    jobject view_override_settings_ = nullptr;
    jobject view_override_camera_ = nullptr;
    jweak view_override_world_ = nullptr;
    int32_t view_override_saved_mode_ = 0;
    ViewOverride view_override_;
    ViewOverrideTransform view_override_transform_;
    ViewOverrideDistance view_override_distance_;
    std::optional<LegacyViewOverrideFrame> view_override_frame_;
    std::optional<ViewDistances> view_distances_;
    bool view_distances_sampled_ = false;
    const char* chat_class_name_ = nullptr;
    jfieldID gui_ = nullptr;
    jfieldID gui_tick_ = nullptr;
    const char* gui_tick_name_ = nullptr;
    bool legacy_ = true;
    jfieldID display_window_ = nullptr, display_width_ = nullptr, display_height_ = nullptr;
    HudRadarReader radar_reader_;
    world_entities::WorldEntityFrame world_entities_;
    HudSampleIdentity reach_history_identity_;
    jobject world_view_client_ = nullptr;
    struct PlayerRenderObject {
        jfieldID field = nullptr;
        jobject object = nullptr;
        bool retain(JNIEnv* env, jobject client);
    };
    PlayerRenderObject player_renderer_, player_render_manager_, player_render_font_;
    jobject world_view_world_ = nullptr;
    world_entities::EntitySample world_view_camera_{nullptr};
    jobject world_view_player_ = nullptr;
    world_entities::EntitySample world_view_player_sample_{nullptr};
    std::optional<WorldViewEndpoints> world_view_endpoints_;
    std::optional<float> world_view_eye_;
    WorldEyeHistory world_eye_history_;
    jobject world_view_settings_ = nullptr;
    MouseSensitivityCache world_view_sensitivity_;
    std::optional<bool> world_view_mining_;
    bool world_view_interaction_allowed_ = false;
    jweak blocking_axe_world_ = nullptr;
    std::optional<int32_t> blocking_axe_tick_;
    BlockingAxe blocking_axe_;
    BlockingAxeHold blocking_axe_hold_;
    uintptr_t blocking_axe_hold_window_ = 0;
    BlockingAxeBuckets blocking_axe_buckets_;
    std::mt19937 blocking_axe_bucket_rng_;
    BlockingAxeSelection blocking_axe_selection_;
    MushroomStew mushroom_stew_;
    std::optional<int32_t> mushroom_stew_tick_;
    std::mt19937 mushroom_stew_rng_;
    OffhandTotem offhand_totem_;
    std::mt19937 offhand_totem_rng_;
    DroppedItems dropped_items_;
    jweak player_skeleton_view_ = nullptr;
    PlayerSkeletonInputs player_skeletons_;
    std::uint64_t player_skeleton_revision_ = 0;
    bool player_gpu_publication_pending_ = false;
    jweak position_trail_world_ = nullptr;
    BlockHighlightPalette block_highlight_palette_;
    BlockDescriptionPalette block_highlight_descriptions_{};
    BlockHighlightScan block_highlight_scan_;
    BlockHighlightMesh block_highlight_mesh_;
    std::optional<bool> block_highlight_effects_{false};
    std::uint64_t block_highlight_mesh_revision_{};
    BedLabelPalette bed_label_palette_{};
    int32_t trajectory_player_age_ = 0;
    std::unordered_map<int32_t, TrajectoryFlightPath> trajectory_cache_;
    std::vector<TrajectoryFlightPath> flying_trajectories_;

    Brightness brightness_;
    std::thread::id brightness_thread_;
};

}
