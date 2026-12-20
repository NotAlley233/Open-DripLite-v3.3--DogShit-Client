#pragma once

#include <cstdint>
#include <optional>

namespace opendrip {

struct BlockingAxeHoldAges {
    int32_t current;
    int32_t last_attack;
};

struct BlockingAxeHoldAim {
    double player_x;
    double player_z;
    double target_x;
    double target_z;
    float target_yaw;
};

struct BlockingAxeHoldQueries {
    void* context;
    bool (*eligible)(void*);
    std::optional<BlockingAxeHoldAges> (*ages)(void*);
    std::optional<BlockingAxeHoldAim> (*aim)(void*);
};

enum class BlockingAxeHoldAction { none, down, up };

class BlockingAxeHold {
public:
    BlockingAxeHoldAction step(int32_t duration_millis, const BlockingAxeHoldQueries& queries);
    // Interaction loss releases the button while preserving the age of the press.
    BlockingAxeHoldAction release() noexcept;
    BlockingAxeHoldAction reset() noexcept;

    bool held() const noexcept { return held_; }
    int32_t press_age() const noexcept { return press_age_; }

private:
    int32_t press_age_ = -1;
    bool held_ = false;
};

}
