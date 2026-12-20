#pragma once

#include "name_tags.hpp"

namespace opendrip {

enum class PlayerBlend { disabled, source_alpha, premultiplied };

struct PlayerTagView {
    std::array<std::array<float, 4>, 6> frustum{};
    float partial_tick = 0.0f;
    // The phase-14 camera angles include the front-view yaw and pitch correction.
    float yaw = 0.0f, pitch = 0.0f;
    float eye_height = 0.0f, previous_eye_height = 0.0f;
    std::int32_t perspective = 0;
    // The protocol variant word selects the 0.25 crouch offset instead of -0.225.
    bool alternate_sneaking_offset = false;
    // The frame context can supply a queried eye height when its history is unavailable.
    std::optional<float> cpu_eye_height = std::nullopt;
};

struct PlayerTagPhase14Paths {
    bool gpu_backgrounds = false, immediate_text = false, cpu_backgrounds = false;
};

PlayerTagPhase14Paths select_player_tag_phase14_paths(
    const std::vector<PlayerTagRecord>& primary, const PlayerTagSettings& settings,
    bool secondary_has_records, bool gpu_supported, bool gpu_has_instances,
    std::uint32_t& cpu_invocations) noexcept;

struct PlayerTagCpuPose {
    // Column-major transform for immediate text as well as the background.
    std::array<double, 16> model;
    bool host_text;
};

std::optional<PlayerTagCpuPose> layout_player_tag_cpu_pose(const PlayerTagRecord& record,
                                                          const PlayerTagView& view,
                                                          const PlayerTagSettings& settings) noexcept;

struct PlayerTagGpuDimensions {
    float half_width, half_height;
};

struct PlayerTagGpuBackgroundInput {
    std::array<float, 4> position, previous_position;
    PlayerTagGpuDimensions dimensions;
    float height;
    bool sneaking, scoreboard, fixed_scale;
};

struct PlayerTagGpuPublication {
    const std::vector<PlayerTagRecord>& records;
    const PlayerTagSettings& settings;
};

struct PlayerTagGpuDraw {
    float yaw, pitch;
    std::int32_t range_limit;
    bool translucent;
};

PlayerTagGpuDimensions player_tag_gpu_dimensions(const PlayerTagWords& words,
                                                  const PlayerTagSettings& settings) noexcept;

inline constexpr std::array<std::array<float, 3>, 4> player_tag_background_vertices{{
    {-1.f, -1.f, 0.f}, {-1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {1.f, -1.f, 0.f},
}};
inline constexpr std::array<std::uint16_t, 6> player_tag_background_indices{0, 1, 2, 0, 2, 3};
inline constexpr float player_tag_gpu_background_clip_bias = 0.0051f;

struct PlayerTagBackground {
    // Column-major transform from the centered XY quad into camera-relative space.
    std::array<double, 16> model;
    std::array<float, 4> rgba;
};

PlayerTagBackground layout_player_tag_cpu_background(const PlayerTagCpuPose& pose,
                                                      const PlayerTagWords& words,
                                                      const PlayerTagSettings& settings,
                                                      bool translucent) noexcept;

std::optional<PlayerTagBackground> layout_player_tag_gpu_background(const PlayerTagRecord& record,
                                                                    const PlayerTagView& view,
                                                                    const PlayerTagSettings& settings,
                                                                    bool translucent) noexcept;
std::optional<PlayerTagBackground> layout_player_tag_gpu_background(const PlayerTagGpuBackgroundInput& input,
                                                                    const PlayerTagView& view,
                                                                    const PlayerTagSettings& settings,
                                                                    bool translucent) noexcept;

}
