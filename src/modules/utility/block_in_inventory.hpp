#pragma once

#include "block_in_interlock.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace opendrip {

enum class Module39InventoryVersion { legacy, modern };
enum class Module39BlockItem { other, missing_block, nonsolid, solid };

struct Module39Item {
    int32_t registry_id = 0;
    Module39BlockItem block = Module39BlockItem::other;
    bool excludes_offhand_by_type = false;
    bool splash_potion = false;
};

struct Module39InventoryFrame {
    bool available = false;
    int32_t selected_slot = 0;
    Module39Item selected;
    Module39BlockItem offhand = Module39BlockItem::other;
    std::array<Module39BlockItem, 9> hotbar{};
};

struct Module39InventoryDecision {
    bool ready = false;
    std::optional<int32_t> select_slot;
};

bool module39_excludes_offhand_id(Module39InventoryVersion version, int32_t registry_id) noexcept;
bool module39_has_usable_block(Module39InventoryVersion version, const Module39InventoryFrame& frame) noexcept;

class Module39Inventory {
public:
    // Called on entering state 2 from state 0 or 1. The draw is supplied by the caller.
    void start(float setting, double draw) noexcept;
    Module39InventoryDecision prepare(Module39InventoryVersion version, const Module39InventoryFrame& frame) noexcept;
    // Called during stage 1 after the active operation and cancellation check.
    std::optional<int32_t> restore(Module39State state, std::optional<int32_t> selected_slot) noexcept;
    void reset() noexcept;

    bool has_pending_restore() const noexcept { return original_slot_ != -1; }

private:
    int32_t restore_delay_ = -1;
    int32_t restore_ticks_ = 0;
    int32_t original_slot_ = -1;
    int32_t replacement_slot_ = -1;
};

}
