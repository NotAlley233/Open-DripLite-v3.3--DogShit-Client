#pragma once

#include "block_in_actions.hpp"
#include "block_in_inventory.hpp"
#include "block_in_notice.hpp"

#include <random>

namespace opendrip {

struct Module39Options {
    int32_t activation_key;
    bool orient_to_bed;
    bool restore_view;
    bool suppress_movement;
    float speed;
    int32_t aim_delay;
    int32_t post_use_delay;
};

struct Module39InventoryAccess {
    void* context;
    std::optional<Module39InventoryFrame> (*read)(void*, bool prepare);
    std::optional<int32_t> (*selected)(void*);
    bool (*select)(void*, int32_t slot);
};

class Module39 {
public:
    explicit Module39(uint32_t rotation_seed = 0, uint32_t delay_seed = std::mt19937::default_seed) noexcept;
    bool key(const Module39Options& options, int32_t key, bool was_down, bool pressed) noexcept;
    bool blocks_axe_switch() const noexcept { return state_.blocks_axe_switch(); }
    std::optional<Module39NoticeRequest> take_notice() noexcept { return notice_.take(); }
    // Fixture-only completion trigger for the self-filled reason-one path.
    void force_reason_one_for_test() noexcept { notice_.force(Module39NoticeReason::reason_one); }
    void reset(const Module39ActionHost& actions);

    void phase_one(const Module39Options& options, const Module39ActionFrame& player, bool on_ground,
                   const Module39BlockQueries& blocks, const Module39PhaseOneQueries& targets,
                   const Module39InventoryAccess& inventory, const Module39ActionHost& actions);
    void phase_four(const Module39Options& options, const Module39ActionFrame& player,
                    const Module39ActionHost& actions);
    void sample_sensitivity(float sensitivity) noexcept { actions_.sample_sensitivity(sensitivity); }

private:
    void advance(bool restore_view) noexcept;
    double random_unit() noexcept;
    int32_t random_delay(int32_t setting) noexcept;

    Module39Interlock state_;
    Module39Targets targets_;
    Module39Inventory inventory_;
    Module39Actions actions_;
    Module39Notice notice_;
    std::mt19937 delays_;
};

}
