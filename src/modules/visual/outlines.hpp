#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace opendrip {

struct PlayerSkeletonRecord;
struct PlayerSkeletonView;

struct PlayerModelSettings {
    std::int32_t distance_limit = 0;
    bool show_invisible = false;
    bool hide_excluded = false;
    bool fixed_rgb = false;
    std::array<float, 3> rgb{};
    std::array<float, 3> associated_rgb{};
    std::optional<std::array<float, 3>> roster_rgb;
    std::optional<std::array<float, 3>> teammate_rgb;
};

struct PlayerModel {
    // Column-major transforms from the [0, 1] cube into camera-relative space.
    std::array<std::array<double, 16>, 6> parts;
    std::array<float, 4> color;
};

std::optional<PlayerModel> layout_player_model(const PlayerSkeletonRecord& record,
                                               const PlayerSkeletonView& view,
                                               const PlayerModelSettings& settings);
std::array<float, 4> player_model_gpu_color(const PlayerSkeletonRecord& record,
                                           const PlayerModelSettings& settings);

}
