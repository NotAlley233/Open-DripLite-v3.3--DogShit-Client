#pragma once

#include "fireballs_warning.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace opendrip {

struct PlayerSkeletonRecord;

struct PlayerArrowRecord {
    std::array<double, 3> position{};
    std::array<double, 3> previous_position{};
    double distance_squared = 0;
    double scaled_distance_squared = 0;
    float height = 0;
    std::array<float, 3> dynamic_rgb{};
    bool sneaking = false;
    bool invisible = false;
    bool roster_match = false;
    bool teammate = false;
    bool associated = false;
};

struct PlayerArrowSettings {
    std::int32_t mode = 0;
    std::int32_t distance_limit = 0;
    bool show_invisible = false;
    bool hide_onscreen = false;
    bool color_by_distance = false;
    bool pulse_nearby = false;
    float scale_adjustment = 0;
    float distance_adjustment = 0;
    std::optional<std::array<float, 3>> fixed_rgb;
    std::optional<std::array<float, 3>> roster_rgb;
    std::optional<std::array<float, 3>> teammate_rgb;
    std::array<float, 3> associated_rgb{};
};

struct PlayerArrowHudFrame {
    const std::vector<PlayerSkeletonRecord>& records;
    PlayerArrowSettings settings;
    FireballWarningCamera camera;
    int version;
    bool hide_excluded;
};

PlayerArrowRecord player_arrow_record(const PlayerSkeletonRecord& record) noexcept;

std::optional<FireballWarningArrow> layout_player_arrow(const PlayerArrowRecord& player,
                                                      const FireballWarningCamera& camera,
                                                      const PlayerArrowSettings& settings,
                                                      int version, float width, float height,
                                                      std::uint64_t now_ms);

}
