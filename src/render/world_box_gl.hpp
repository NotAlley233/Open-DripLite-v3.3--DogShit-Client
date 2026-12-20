#pragma once

#include "../modules/visual/item_esp_boxes.hpp"
#include "../modules/visual/name_tags_background.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>

namespace opendrip {

class GlBlurWork;
struct FireballWarningCamera;
struct BlockHighlightMesh;
struct PlayerBoxSettings;
struct PlayerBoxStyle;
struct PlayerModelSettings;
struct PlayerSkeletonRecord;
struct PlayerSkeletonSettings;
struct PlayerTracer;
struct PositionTrailLayout;

struct TracerCameraRestore {
    void* context = nullptr;
    void (*restore)(void*) noexcept = nullptr;
};

struct BlockHighlightDrawSettings {
    int32_t version_selection;
    int32_t mode;
    int32_t box_mode;
    int32_t effect_mode;
    float outline_width;
};

struct PlayerModelEffects {
    float outline_width;
    float effect_strength;
    bool extended_effect;
};

enum class PlayerBoxPass { none, direct, offscreen };

class PolygonOffsetRestore {
public:
    PolygonOffsetRestore() noexcept;
    ~PolygonOffsetRestore();
    PolygonOffsetRestore(const PolygonOffsetRestore&) = delete;
    PolygonOffsetRestore& operator=(const PolygonOffsetRestore&) = delete;

private:
    bool enabled_ = false;
    float factor_ = 0.0f;
    float units_ = 0.0f;
};

class WorldBoxGl {
public:
    explicit WorldBoxGl(GlBlurWork& work);
    ~WorldBoxGl();

    void begin_frame(const std::array<int, 2>& physical_size) noexcept;
    bool draw_dropped_items(const std::vector<DroppedItemRecord>& records, const FireballWarningCamera& camera,
                            const DroppedItemBoxView& view, const DroppedItemBoxStyle& style,
                            const std::array<int, 2>& physical_size, const std::array<float, 2>& logical_size);
    bool draw_block_highlights(const BlockHighlightMesh& mesh, std::uint64_t revision,
                               const FireballWarningCamera& camera, const BlockHighlightDrawSettings& settings,
                               const std::array<int, 2>& physical_size, const std::array<float, 2>& logical_size,
                               std::optional<PolygonOffsetRestore>& polygon_offset);
    void prepare_player_mesh();
    void initialize_player_gpu_input();
    void publish_players(const std::vector<PlayerSkeletonRecord>& records, const PlayerSkeletonSettings& skeleton,
                         const PlayerBoxSettings& boxes, const PlayerModelSettings& model,
                         float eye_height, float previous_eye_height, const PlayerTagGpuPublication* tags);
    void prepare_players(const FireballWarningCamera& camera, int32_t version_selection,
                         const PlayerBoxSettings* boxes, const PlayerSkeletonSettings* skeleton, bool model,
                         const PlayerTagGpuDraw* tags);
    std::size_t published_player_count() const noexcept;
    bool player_blend_is_premultiplied() const noexcept { return player_blend_ == PlayerBlend::premultiplied; }
    PlayerBlend player_tag_background_blend(bool translucent) const noexcept {
        return translucent ? PlayerBlend::source_alpha : player_blend_;
    }
    bool player_boxes_restored_back_cull() const noexcept { return player_boxes_drawn_; }
    bool draw_gpu_player_tag_backgrounds(const FireballWarningCamera& camera, bool translucent);
    std::vector<PlayerTagBackground> player_tag_backgrounds(const PlayerTagView& view,
                                                            const PlayerTagSettings& settings, bool translucent) const;
    bool draw_player_skeletons(const std::vector<PlayerSkeletonRecord>& records,
                               const FireballWarningCamera& camera, const PlayerSkeletonSettings& settings,
                               bool outlined, const std::array<int, 2>& physical_size,
                               const std::array<float, 2>& logical_size, PlayerBoxPass box_pass);
    bool draw_player_boxes(const std::vector<PlayerSkeletonRecord>& records,
                           const FireballWarningCamera& camera, const PlayerBoxSettings& settings,
                           const PlayerBoxStyle& style, const std::array<int, 2>& physical_size,
                           const std::array<float, 2>& logical_size);
    bool draw_player_models(const std::vector<PlayerSkeletonRecord>& records,
                            const FireballWarningCamera& camera, const PlayerModelSettings& settings,
                            const PlayerModelEffects& effects,
                            const std::array<int, 2>& physical_size, const std::array<float, 2>& logical_size,
                            PlayerBoxPass box_pass);
    bool draw_player_tracers(const std::vector<PlayerTracer>& tracers, const FireballWarningCamera& camera,
                             int32_t version_selection, TracerCameraRestore restore_camera = {});
    bool draw_position_trail(const PositionTrailLayout& trail, const FireballWarningCamera& camera,
                             const std::array<int, 2>& physical_size, const std::array<float, 2>& logical_size);
    bool draw_reach_history(const PositionTrailLayout& trail, const FireballWarningCamera& camera,
                             const std::array<int, 2>& physical_size, const std::array<float, 2>& logical_size);
    // Returns whether a deferred composite was submitted.
    bool present(float effect_strength, const std::array<int, 2>& physical_size);
    bool stop();

private:
    bool draw_path_boxes(const PositionTrailLayout& trail, const FireballWarningCamera& camera,
                         const std::array<int, 2>& physical_size, const std::array<float, 2>& logical_size,
                         bool always_depth);
    bool ready();
    struct Resources;
    GlBlurWork& work_;
    std::unique_ptr<Resources> resources_;
    PlayerBlend player_blend_ = PlayerBlend::disabled;
    bool player_boxes_drawn_ = false;
};

}
