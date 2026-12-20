#include "auto_item_buckets.hpp"

#include <cmath>
#include <iterator>

namespace opendrip {
namespace {

constexpr int32_t right_button = 2;
constexpr int32_t first_hotbar_key = 0x31;
constexpr int32_t water_bucket_id(bool modern) { return modern ? 942 : 326; }
constexpr int32_t lava_bucket_id(bool modern) { return modern ? 943 : 327; }

float minss(float first, float second) noexcept {
    return first < second ? first : second;
}

float maxss(float first, float second) noexcept {
    return first > second ? first : second;
}

int32_t truncated_int(double value) noexcept {
    constexpr double lower = std::numeric_limits<int32_t>::min();
    constexpr double upper = static_cast<double>(std::numeric_limits<int32_t>::max()) + 1.0;
    return value >= lower && value < upper ? static_cast<int32_t>(value) : std::numeric_limits<int32_t>::min();
}

uint64_t truncated_delay(float value) noexcept {
    const double wide = value;
    if (!(wide >= -0x1p63 && wide < 0x1p64)) {
        return uint64_t{1} << 63;
    }
    return wide < 0.0 ? static_cast<uint64_t>(static_cast<int64_t>(wide)) : static_cast<uint64_t>(wide);
}

bool cooling_down(int32_t now, int32_t previous) noexcept {
    if (previous == -1 || now < previous) {
        return false;
    }
    const auto difference = static_cast<uint32_t>(now) - static_cast<uint32_t>(previous);
    return difference < 20 || difference >= (uint32_t{1} << 31);
}

uint64_t press_length(double draw) noexcept {
    const float duration = minss(maxss(static_cast<float>(40.0 + 70.0 * draw), 40.0f), 110.0f);
    return truncated_delay(duration / 50.0f);
}

void schedule_clicks(BlockingAxeBucketDecision& decision, uint64_t span, const std::array<double, 4>& draws) noexcept {
    const uint64_t first_press = decision.path == BlockingAxeBucket::water ? span / 2 : 0;
    const uint64_t first_release = first_press + press_length(draws[1]);
    const float multiplier = minss(maxss(static_cast<float>(60.0 + 60.0 * draws[2]), 60.0f), 120.0f) / 50.0f;
    const uint64_t second_press = first_release + truncated_delay(multiplier * static_cast<float>(span));
    const uint64_t second_release = second_press + press_length(draws[3]);
    constexpr auto mouse = BlockingAxeBucketInput::mouse_button;
    decision.actions[0] = {mouse, right_button, true, first_press};
    decision.actions[1] = {mouse, right_button, false, first_release};
    decision.actions[2] = {mouse, right_button, true, second_press};
    decision.actions[3] = {mouse, right_button, false, second_release};
    decision.action_count = 4;
}

BlockingAxeBucketCell adjacent_cell(BlockingAxeBucketHit hit) noexcept {
    constexpr int32_t axes[] = {1, 1, 2, 2, 0, 0};
    if (hit.face >= 0 && static_cast<std::size_t>(hit.face) < std::size(axes)) {
        auto& coordinate = hit.cell[axes[hit.face]];
        if (hit.face % 2 == 1) {
            coordinate = coordinate == std::numeric_limits<int32_t>::max() ?
                std::numeric_limits<int32_t>::min() : coordinate + 1;
        } else {
            coordinate = coordinate == std::numeric_limits<int32_t>::min() ?
                std::numeric_limits<int32_t>::max() : coordinate - 1;
        }
    }
    return hit.cell;
}

}

bool blocking_axe_bucket_covers(const TrajectoryBounds& bounds, const BlockingAxeBucketCell& cell) noexcept {
    for (const std::size_t axis : {0, 2, 1}) {
        if (!(cell[axis] >= std::floor(bounds.minimum[axis]) &&
              cell[axis] <= std::floor(bounds.maximum[axis]))) {
            return false;
        }
    }
    return true;
}

std::optional<int32_t> BlockingAxeBuckets::water_slot(bool modern, int32_t selected, BlockingAxeBucketQueries& inputs) {
    const int32_t water_id = water_bucket_id(modern);
    if (inputs.item_id(selected) == water_id) {
        return -1;
    }
    for (int32_t slot = 0; slot < 9; ++slot) {
        if (inputs.item_id(slot) == water_id) {
            return slot;
        }
    }
    return std::nullopt;
}

void BlockingAxeBuckets::observe_motion(bool on_ground, double player_y) noexcept {
    if (on_ground) {
        fall_distance_ = 0.0;
    } else if (previous_y_ != static_cast<double>(std::numeric_limits<float>::max())) {
        fall_distance_ += previous_y_ - player_y;
    }
    previous_y_ = player_y;
}

BlockingAxeBucketDecision BlockingAxeBuckets::water(const BlockingAxeBucketOptions& options, bool modern, int32_t selected,
                                                   BlockingAxeBucketQueries& inputs, const std::array<double, 4>& draws) {
    BlockingAxeBucketDecision decision;
    const auto age = inputs.age();
    if (!age) {
        return decision;
    }
    if (*age < last_water_tick_) {
        last_water_tick_ = -1;
    }
    const bool short_fall = fall_distance_ < 3.0;
    if (inputs.hit_kind() != BlockingAxeBucketHitKind::block || (short_fall && !inputs.burning())) {
        return decision;
    }
    const auto cell = inputs.block_cell();
    const auto bounds = cell ? inputs.local_bounds() : std::nullopt;
    if (!bounds) {
        return decision;
    }
    for (const std::size_t axis : {0, 2}) {
        if (std::floor(bounds->minimum[axis]) > (*cell)[axis] ||
            (*cell)[axis] > std::floor(bounds->maximum[axis])) {
            return decision;
        }
    }
    const auto y = inputs.water_y();
    if (!y) {
        return decision;
    }
    const int32_t player_cell_y = truncated_int(std::floor(*y));
    const int32_t block_y = (*cell)[1];
    if (short_fall ? (block_y != player_cell_y && static_cast<int64_t>(block_y) + 1 != player_cell_y)
                   : block_y > player_cell_y) {
        return decision;
    }
    const auto slot = water_slot(modern, selected, inputs);
    if (!slot) {
        return decision;
    }
    decision.path = BlockingAxeBucket::water;
    if (cooling_down(*age, last_water_tick_)) {
        return decision;
    }
    const float setting = modern && block_y == player_cell_y ?
        minss(4.0f, options.water_setting) : options.water_setting;
    const float base = !short_fall && setting > 8.0f ? 4.0f : 12.0f - setting;
    const float low = maxss(base - 1.0f, 1.0f);
    const float high = base + 1.0f;
    const auto draw = static_cast<float>(static_cast<double>(low) + static_cast<double>(high - low) * draws[0]);
    const auto span = truncated_delay(minss(maxss(draw, low), high) * 0.4f * 50.0f);
    schedule_clicks(decision, span, draws);
    const uint64_t end = decision.actions[3].delay_millis;
    water_action_ticks_ = truncated_int(static_cast<float>(end) / 50.0f);
    last_water_tick_ = *age;
    if (*slot != -1 && *slot != selected) {
        decision.select_slot = *slot;
        if (saved_water_slot_ == -1) {
            saved_water_slot_ = selected;
        }
        if (selected >= 0 && selected < 9) {
            decision.actions[4] = {BlockingAxeBucketInput::keyboard, first_hotbar_key + selected, true, end + 100};
            decision.action_count = 5;
        }
    }
    return decision;
}

BlockingAxeBucketDecision BlockingAxeBuckets::lava(bool modern, int32_t selected, BlockingAxeBucketQueries& inputs,
                                                  const std::array<double, 4>& draws) {
    BlockingAxeBucketDecision decision;
    if (inputs.hit_kind() == BlockingAxeBucketHitKind::miss) {
        return decision;
    }
    const auto pick = inputs.lava_pick();
    if (!pick || !inputs.lava_player_at(adjacent_cell(*pick)) || inputs.item_id(selected) != lava_bucket_id(modern)) {
        return decision;
    }
    const auto age = inputs.age();
    if (!age) {
        return decision;
    }
    decision.path = BlockingAxeBucket::lava;
    if (!cooling_down(*age, last_lava_tick_)) {
        const float delay = minss(maxss(static_cast<float>(2.0 + 2.0 * draws[0]), 2.0f), 4.0f);
        schedule_clicks(decision, truncated_delay(delay * 0.4f * 50.0f), draws);
        last_lava_tick_ = *age;
    }
    return decision;
}

BlockingAxeBucketDecision BlockingAxeBuckets::step(const BlockingAxeBucketOptions& options, bool modern,
                                                  BlockingAxeBucketQueries& inputs, const std::array<double, 4>& draws) {
    const auto selected = inputs.prepare();
    if (!selected) {
        reset();
        return {};
    }
    if (options.water) {
        const auto decision = water(options, modern, *selected, inputs, draws);
        if (decision.path == BlockingAxeBucket::water) {
            return decision;
        }
    }
    return options.lava ? lava(modern, *selected, inputs, draws) : BlockingAxeBucketDecision{};
}

}
