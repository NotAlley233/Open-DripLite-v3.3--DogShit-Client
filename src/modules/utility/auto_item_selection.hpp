#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace opendrip {

enum class BlockingAxeSelectionHit { missing = -1, miss = 0, block = 1, entity = 2 };
enum class BlockingAxeSelectionPath { none, weapon, tool };

struct BlockingAxeWeapon {
    float damage;
    int32_t sharpness;
};

struct BlockingAxeTool {
    float speed;
    int32_t efficiency;
};

using BlockingAxeWeaponBar = std::array<std::optional<BlockingAxeWeapon>, 9>;
using BlockingAxeToolBar = std::array<std::optional<BlockingAxeTool>, 9>;

struct BlockingAxeSelectionOptions {
    bool weapons = false;
    bool tools = false;
    bool require_crouch = false;
    int32_t mining_delay = 0;
};

struct BlockingAxeSelectionQueries {
    void* context;
    BlockingAxeSelectionHit (*hit)(void*);
    bool (*crouching)(void*);
    bool (*mining)(void*);
    BlockingAxeWeaponBar (*weapons)(void*);
    std::optional<BlockingAxeToolBar> (*tools)(void*);
};

struct BlockingAxeSelectionDecision {
    BlockingAxeSelectionPath path = BlockingAxeSelectionPath::none;
    int32_t slot = -1;
};

class BlockingAxeSelection {
public:
    void latch_attack(bool pressed) noexcept { attack_latched_ = pressed; }
    void clear_attack() noexcept { attack_latched_ = false; }
    void reset() noexcept { *this = {}; }

    // Continue here once the bucket and blocking-axe branches decline selection.
    BlockingAxeSelectionDecision step(const BlockingAxeSelectionOptions& options,
                                      const BlockingAxeSelectionQueries& queries);

    bool attack_latched() const noexcept { return attack_latched_; }
    int32_t mining_ticks() const noexcept { return mining_ticks_; }

private:
    int32_t mining_ticks_ = 0;
    bool attack_latched_ = false;
};

}
