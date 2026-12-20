#pragma once

#include <cstdint>
#include <optional>

namespace opendrip {

struct Module28Options {
    bool clear_jump_delay;
    bool resume_food_use;
    bool clear_miss_time;
};

struct Module28Food {
    std::int32_t slot;
    bool food;
    std::int32_t remaining_use_ticks;
};

struct Module28Buttons {
    void* context;
    bool (*post_right)(void*, bool);
    bool (*physical_right_down)(void*);
};

struct Module28Host {
    void* context;
    Module28Buttons buttons;
    std::optional<Module28Food> (*read_selected_food)(void*);
    void (*clear_jump_delay)(void*);
    void (*clear_miss_time)(void*);
    void (*cancel_block_break)(void*);
};

class Module28 {
public:
    Module28() = default;
    Module28(std::int32_t tracked_slot, bool right_latched) noexcept
        : tracked_slot_(tracked_slot), right_latched_(right_latched) {}

    void phase_one(int version, bool interactable, const Module28Options& options, const Module28Host& host);
    void stop(const Module28Buttons& buttons);
    std::int32_t tracked_slot() const noexcept { return tracked_slot_; }
    bool right_latched() const noexcept { return right_latched_; }

private:
    void resume_food_use(const Module28Host& host);

    std::int32_t tracked_slot_ = -1;
    bool right_latched_ = false;
};

}
