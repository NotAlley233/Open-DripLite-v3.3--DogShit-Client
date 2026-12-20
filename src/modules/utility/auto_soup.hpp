#pragma once

#include <cstdint>
#include <optional>

namespace opendrip {

struct MushroomStewOptions {
    int32_t mode = 0;
    int32_t virtual_key = 0;
    int32_t health_threshold = 0;
    int32_t delay_ticks = 0;
    bool drop_bowl = false;
};

struct MushroomStewHealth {
    float value;
    bool cached = false;
};

struct MushroomStewQueries {
    void* context;
    int32_t (*selected_slot)(void*);
    std::optional<MushroomStewHealth> (*current_health)(void*);
    std::optional<MushroomStewHealth> (*maximum_health)(void*);
    int32_t (*stew_slot)(void*);
    int32_t (*restore_weapon_slot)(void*);
    double (*random_unit)(void*);
};

struct MushroomStewRestore {
    int32_t slot;
    int64_t delay_ms;
};

struct MushroomStewPlan {
    int32_t stew_slot;
    int32_t previous_slot;
    int64_t use_down_ms;
    int64_t use_up_ms;
    std::optional<int64_t> drop_ms = std::nullopt;
    std::optional<MushroomStewRestore> restore = std::nullopt;
};

class MushroomStew {
public:
    bool key(const MushroomStewOptions& options, int32_t key, bool was_down, bool pressed) noexcept;
    std::optional<MushroomStewPlan> step(const MushroomStewOptions& options, const MushroomStewQueries& queries,
                                         bool is_interactable, bool has_inventory);
    void reset() noexcept { *this = {}; }

    bool armed() const noexcept { return armed_; }
    int32_t last_stew_slot() const noexcept { return last_stew_slot_; }
    int32_t saved_slot() const noexcept { return saved_slot_; }
    float last_health() const noexcept { return last_health_; }

private:
    bool armed_ = false;
    int32_t last_stew_slot_ = -1;
    int32_t saved_slot_ = -1;
    float last_health_ = -1.0f;
};

}
