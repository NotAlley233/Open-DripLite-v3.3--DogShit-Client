#include "auto_item_buckets.hpp"

#include <cstring>
#include <iostream>
#include <vector>

using namespace opendrip;

namespace {

struct Frame : BlockingAxeBucketQueries {
    struct Player {
        TrajectoryBounds bounds{};
        bool local = false;
        bool alive = true;
    };

    bool on_ground = false;
    bool on_fire = false;
    int32_t player_tick = 0;
    double player_y = 0.0;
    TrajectoryBounds player_bounds{};
    BlockingAxeBucketHitKind crosshair_kind = BlockingAxeBucketHitKind::miss;
    BlockingAxeBucketCell crosshair_cell{};
    std::optional<BlockingAxeBucketHit> pick;
    std::vector<Player> players;
    int32_t selected = 0;
    int32_t held = 0;
    std::array<int32_t, 9> hotbar{};

    std::optional<int32_t> prepare() override { return selected; }
    std::optional<int32_t> age() override { return player_tick; }
    BlockingAxeBucketHitKind hit_kind() override { return crosshair_kind; }
    bool burning() override { return on_fire; }
    std::optional<BlockingAxeBucketCell> block_cell() override { return crosshair_cell; }
    std::optional<TrajectoryBounds> local_bounds() override { return player_bounds; }
    std::optional<double> water_y() override { return player_y; }
    std::optional<int32_t> item_id(int32_t slot) override {
        return slot == selected ? held : hotbar.at(slot);
    }
    std::optional<BlockingAxeBucketHit> lava_pick() override { return pick; }
    bool lava_player_at(const BlockingAxeBucketCell& cell) override {
        for (const auto& player : players) {
            if (player.alive && !player.local && blocking_axe_bucket_covers(player.bounds, cell)) {
                return true;
            }
        }
        return false;
    }
};

void read_bounds(TrajectoryBounds& bounds) {
    for (auto& value : bounds.minimum) {
        std::cin >> value;
    }
    for (auto& value : bounds.maximum) {
        std::cin >> value;
    }
}

void read_cell(std::array<int32_t, 3>& cell) {
    for (auto& value : cell) {
        std::cin >> value;
    }
}

}

int main() {
    BlockingAxeBuckets buckets;
    int state = 0;
    while (std::cin >> state) {
        Frame frame;
        BlockingAxeBucketOptions options;
        bool modern = false;
        std::cin >> options.water >> options.lava >> options.water_setting >> modern >>
            frame.on_ground >> frame.on_fire >> frame.player_tick >> frame.player_y;
        read_bounds(frame.player_bounds);
        int kind = 0;
        std::cin >> kind;
        frame.crosshair_kind = static_cast<BlockingAxeBucketHitKind>(kind);
        read_cell(frame.crosshair_cell);
        bool has_pick = false;
        BlockingAxeBucketHit pick;
        std::cin >> has_pick >> pick.face;
        read_cell(pick.cell);
        if (has_pick) {
            frame.pick = pick;
        }
        std::cin >> frame.selected >> frame.held;
        for (auto& id : frame.hotbar) {
            std::cin >> id;
        }
        std::size_t player_count = 0;
        std::cin >> player_count;
        frame.players.resize(player_count);
        for (auto& player : frame.players) {
            std::cin >> player.local >> player.alive;
            read_bounds(player.bounds);
        }
        std::array<double, 4> draws;
        for (auto& value : draws) {
            std::cin >> value;
        }
        BlockingAxeBucketDecision decision;
        if (state == 2) {
            buckets.reset();
        } else if (state == 0) {
            buckets.observe_motion(frame.on_ground, frame.player_y);
            decision = buckets.step(options, modern, frame, draws);
        }
        const double distance = buckets.fall_distance();
        uint64_t distance_bits = 0;
        std::memcpy(&distance_bits, &distance, sizeof(distance));
        std::cout << static_cast<int>(decision.path) << ' ' << decision.select_slot.value_or(-1) << ' '
                  << buckets.saved_water_slot() << ' ' << buckets.last_water_tick() << ' ' << buckets.last_lava_tick()
                  << ' ' << buckets.water_action_ticks() << ' ' << distance_bits;
        for (std::size_t index = 0; index < decision.action_count; ++index) {
            const auto& action = decision.actions[index];
            std::cout << ' ' << static_cast<int>(action.input) << ' ' << action.virtual_key << ' '
                      << action.pressed << ' ' << action.delay_millis;
        }
        std::cout << '\n';
    }
}
