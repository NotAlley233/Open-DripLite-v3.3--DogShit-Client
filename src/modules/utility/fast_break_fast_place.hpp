#pragma once

#include <cstdint>
#include <functional>
#include <optional>

namespace opendrip {

struct FastBreakSettings {
    bool require_tool = false;
    bool instant = false;
    bool ignore_beds = false;
    std::int32_t hit_delay = 5;
    float damage_multiplier = 1.0f;
};

struct FastPlaceSettings {
    std::int32_t use_delay = 0;
};

struct FastPlaceItem {
    bool is_block = false;
    std::optional<std::int32_t> item_id;
};

struct InteractionDelayHost {
    std::function<std::int32_t()> read_break_delay;
    std::function<void(std::int32_t)> write_break_delay;
    std::function<float()> read_break_progress;
    std::function<void(float)> write_break_progress;
    std::function<bool()> holds_break_tool;
    std::function<bool()> targets_bed;
    std::function<std::int32_t()> read_item_use_ticks;
    std::function<FastPlaceItem(bool offhand)> read_place_item;
    std::function<std::int32_t()> read_use_delay;
    std::function<void(std::int32_t)> write_use_delay;
};

class InteractionDelayState {
public:
    // A null settings pointer denotes a module absent from the stage subscription.
    void stage1(bool ready, bool module39_active, std::int32_t host_version,
                const FastBreakSettings* fast_break, const FastPlaceSettings* fast_place,
                const InteractionDelayHost& host);

    float previous_break_progress() const noexcept { return previous_break_progress_; }

private:
    void stage1_fast_break(bool ready, const FastBreakSettings& settings, const InteractionDelayHost& host);

    float previous_break_progress_ = 0.0f;
};

}
