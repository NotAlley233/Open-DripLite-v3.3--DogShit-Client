#pragma once

#include "../visual/trajectories.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace opendrip {

enum class BlockingAxeBucket { none, water, lava };
enum class BlockingAxeBucketHitKind { miss, block, entity };
enum class BlockingAxeBucketInput { mouse_button, keyboard };

using BlockingAxeBucketCell = std::array<int32_t, 3>;

struct BlockingAxeBucketHit {
    BlockingAxeBucketCell cell{};
    int32_t face = -1;
};

struct BlockingAxeBucketOptions {
    bool water = false;
    bool lava = false;
    float water_setting = 0.0f;
};

struct BlockingAxeBucketQueries {
    virtual ~BlockingAxeBucketQueries() = default;

    virtual std::optional<int32_t> prepare() = 0;
    virtual std::optional<int32_t> age() = 0;
    virtual BlockingAxeBucketHitKind hit_kind() = 0;
    virtual bool burning() = 0;
    virtual std::optional<BlockingAxeBucketCell> block_cell() = 0;
    virtual std::optional<TrajectoryBounds> local_bounds() = 0;
    virtual std::optional<double> water_y() = 0;
    virtual std::optional<int32_t> item_id(int32_t slot) = 0;
    virtual std::optional<BlockingAxeBucketHit> lava_pick() = 0;
    virtual bool lava_player_at(const BlockingAxeBucketCell& cell) = 0;
};

bool blocking_axe_bucket_covers(const TrajectoryBounds& bounds, const BlockingAxeBucketCell& cell) noexcept;

struct BlockingAxeBucketAction {
    BlockingAxeBucketInput input = BlockingAxeBucketInput::mouse_button;
    int32_t virtual_key = 0;
    bool pressed = false;
    uint64_t delay_millis = 0;
};

struct BlockingAxeBucketDecision {
    // Any water or lava decision bypasses the later item paths, including a cooldown hit.
    BlockingAxeBucket path = BlockingAxeBucket::none;
    std::optional<int32_t> select_slot;
    std::array<BlockingAxeBucketAction, 5> actions{};
    std::size_t action_count = 0;
};

class BlockingAxeBuckets {
public:
    void observe_motion(bool on_ground, double player_y) noexcept;
    BlockingAxeBucketDecision step(const BlockingAxeBucketOptions& options, bool modern,
                                   BlockingAxeBucketQueries& inputs, const std::array<double, 4>& draws);
    void reset() noexcept { *this = {}; }

    int32_t saved_water_slot() const noexcept { return saved_water_slot_; }
    int32_t last_water_tick() const noexcept { return last_water_tick_; }
    int32_t last_lava_tick() const noexcept { return last_lava_tick_; }
    int32_t water_action_ticks() const noexcept { return water_action_ticks_; }
    double fall_distance() const noexcept { return fall_distance_; }

private:
    std::optional<int32_t> water_slot(bool modern, int32_t selected, BlockingAxeBucketQueries& inputs);
    BlockingAxeBucketDecision water(const BlockingAxeBucketOptions& options, bool modern, int32_t selected,
                                    BlockingAxeBucketQueries& inputs, const std::array<double, 4>& draws);
    BlockingAxeBucketDecision lava(bool modern, int32_t selected, BlockingAxeBucketQueries& inputs,
                                   const std::array<double, 4>& draws);

    double previous_y_ = static_cast<double>(std::numeric_limits<float>::max());
    double fall_distance_ = 0.0;
    int32_t saved_water_slot_ = -1;
    int32_t last_water_tick_ = -1;
    int32_t last_lava_tick_ = -1;
    int32_t water_action_ticks_ = -1;
};

}
