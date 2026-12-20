#pragma once

#include <array>
#include <cstdint>

namespace opendrip {

struct Module36Player {
    std::array<double, 3> position{};
    int32_t age = 0;
    int32_t last_attack_age = 0;
    float yaw = 0.0f;
};

struct Module36Target {
    std::array<double, 3> position{};
    int32_t id = -1;
    int32_t hurt_time = 0;
};

bool module36_candidate_in_range(const Module36Player& player, const Module36Target& target,
                                 float bearing, float range) noexcept;

class Module36Geometry {
public:
    int movement_mask(const Module36Player& player, const Module36Target* target,
                      float range, bool excluded) noexcept;

private:
    int32_t pivot_age_ = 0;
    bool pivot_latched_ = false;
};

}
