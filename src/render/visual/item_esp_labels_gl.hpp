#pragma once

#include "../../modules/visual/name_tags.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace opendrip {

struct FireballWarningCamera;
struct PlayerTagBackground;
enum class PlayerBlend;
class WorldGlyphBatch;

struct DroppedItemLabelPose {
    float yaw, pitch, previous_yaw, previous_pitch;
    float eye_height, previous_eye_height;
    bool eye_relative; // The modern world transform uses eye-relative coordinates.
    int version_selection = eye_relative ? 54 : 15;
};

struct PlayerTagImmediateLine {
    PlayerTagLine line;
    std::array<double, 16> model;
};

struct PlayerTagCpuBackgroundState {
    bool premultiplied = false;
    bool cull_back = false;
};

struct WorldGlyphDrawState {
    bool cull_back = false;
    bool depth_write = false;
    bool inherit_raster = false;
};

class DroppedItemLabelsGl {
public:
    DroppedItemLabelsGl();
    ~DroppedItemLabelsGl();

    // Uses the current world framebuffer and viewport.
    bool draw_world_glyphs(const WorldGlyphBatch& batch, std::uint64_t publication,
                           const FireballWarningCamera& camera, const DroppedItemLabelPose& pose,
                           WorldGlyphDrawState state);
    // Returns whether glyphs were submitted.
    bool draw_immediate_player_tags(const std::vector<PlayerTagImmediateLine>& labels,
                                    const FireballWarningCamera& camera, bool legacy, bool shadow, bool cull_back);
    bool draw_player_tag_cpu_background(const PlayerTagBackground& tag, const FireballWarningCamera& camera,
                                        bool legacy, PlayerTagCpuBackgroundState state);
    bool draw_player_tag_backgrounds(const std::vector<PlayerTagBackground>& tags,
                                     const FireballWarningCamera& camera, float clip_bias, bool legacy, PlayerBlend blend);
    // Delete resources on their owning WGL context.
    bool stop();

private:
    bool ready();
    struct Resources;
    std::unique_ptr<Resources> resources_;
};

}
