#include "block_in_inventory.hpp"

#include <algorithm>
#include <iterator>

namespace opendrip {
namespace {

constexpr int32_t legacy_excluded_ids[] = {
    259, 261, 325, 326, 327, 328, 332, 333, 335, 344, 346, 358, 368, 381, 384,
    385, 395, 401, 444, 445, 446, 447, 448, 646, 710, 742,
};

constexpr int32_t modern_excluded_ids[] = {
    794, 803, 805, 807, 809, 811, 813, 815, 819, 829, 832, 941, 942, 943, 945,
    947, 948, 949, 950, 951, 952, 960, 980, 1009, 1031, 1042, 1055, 1138, 1139,
    1152, 1163, 1214, 1240, 1243,
};

int32_t restore_delay(float setting, double draw) noexcept {
    double ticks = 0.0;
    int32_t minimum = 0;
    int32_t maximum = 0;
    if (setting < 50.0f) {
        ticks = 2.0 + 3.0 * draw;
        minimum = 2;
        maximum = 5;
    } else if (setting < 75.0f) {
        ticks = 1.0 + 2.0 * draw;
        minimum = 1;
        maximum = 3;
    }
    if (!(ticks >= minimum && ticks < 2147483648.0)) {
        return minimum;
    }
    return static_cast<int32_t>(std::min(ticks, static_cast<double>(maximum)));
}

}

bool module39_excludes_offhand_id(Module39InventoryVersion version, int32_t registry_id) noexcept {
    if (version == Module39InventoryVersion::legacy) {
        return std::binary_search(std::begin(legacy_excluded_ids), std::end(legacy_excluded_ids), registry_id);
    }
    return std::binary_search(std::begin(modern_excluded_ids), std::end(modern_excluded_ids), registry_id);
}

bool module39_has_usable_block(Module39InventoryVersion version, const Module39InventoryFrame& frame) noexcept {
    if (!frame.available) {
        return false;
    }
    const auto& selected = frame.selected;
    if (selected.block != Module39BlockItem::other) {
        return selected.block == Module39BlockItem::solid;
    }
    return version == Module39InventoryVersion::modern && frame.offhand == Module39BlockItem::solid &&
           !selected.excludes_offhand_by_type && !selected.splash_potion &&
           !module39_excludes_offhand_id(version, selected.registry_id);
}

void Module39Inventory::start(float setting, double draw) noexcept {
    reset();
    restore_delay_ = restore_delay(setting, draw);
}

Module39InventoryDecision Module39Inventory::prepare(Module39InventoryVersion version,
                                                     const Module39InventoryFrame& frame) noexcept {
    if (module39_has_usable_block(version, frame)) {
        return {true, std::nullopt};
    }
    if (frame.available) {
        const auto found = std::find(frame.hotbar.begin(), frame.hotbar.end(), Module39BlockItem::solid);
        if (found != frame.hotbar.end()) {
            original_slot_ = frame.selected_slot;
            replacement_slot_ = static_cast<int32_t>(found - frame.hotbar.begin());
            return {true, replacement_slot_};
        }
    }
    reset();
    return {};
}

std::optional<int32_t> Module39Inventory::restore(Module39State state,
                                                 std::optional<int32_t> selected_slot) noexcept {
    if ((state != Module39State::idle && state != Module39State::restoring_view) || !has_pending_restore() ||
        restore_ticks_++ < restore_delay_) {
        return std::nullopt;
    }
    const int32_t original_slot = original_slot_;
    original_slot_ = -1;
    restore_ticks_ = 0;
    if (selected_slot == replacement_slot_ && selected_slot != original_slot) {
        return original_slot;
    }
    return std::nullopt;
}

void Module39Inventory::reset() noexcept {
    original_slot_ = -1;
    replacement_slot_ = -1;
}

}
