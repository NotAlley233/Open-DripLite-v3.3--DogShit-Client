#pragma once

#include <cstdint>
#include <optional>

namespace opendrip {

struct OffhandTotemOptions {
    int32_t health_threshold = 0;
    int32_t delay_ms = 0;
    bool restore = false;
};

struct OffhandTotemFrame {
    int32_t version = 0;
    bool has_player = false;
    bool has_world = false;
    bool has_settings = false;
    bool interactable = false;
    bool inventory_open = false;
    uint64_t now_ms = 0;
};

struct OffhandTotemHealth {
    float value;
    bool cached = false;
};

enum class OffhandTotemStack { unavailable, empty, other, totem };

struct OffhandTotemQueries {
    void* context = nullptr;
    std::optional<OffhandTotemHealth> (*current_health)(void*) = nullptr;
    std::optional<OffhandTotemHealth> (*maximum_health)(void*) = nullptr;
    bool (*fire_resistance)(void*) = nullptr;
    bool (*regeneration)(void*) = nullptr;
    OffhandTotemStack (*offhand)(void*) = nullptr;
    // Uses the same offhand stack sampled before the swap.
    bool (*offhand_empty)(void*) = nullptr;
    bool (*inventory_has_totem)(void*) = nullptr;
    int32_t (*menu_totem_slot)(void*) = nullptr;
    double (*random_unit)(void*) = nullptr;
    bool (*open_inventory)(void*) = nullptr;
    bool (*close_inventory)(void*) = nullptr;
    bool (*swap_offhand)(void*, int32_t slot) = nullptr;
};

class OffhandTotem {
public:
    void step(const OffhandTotemOptions& options, const OffhandTotemFrame& frame,
              const OffhandTotemQueries& queries);
    void deactivate(const OffhandTotemFrame& frame, const OffhandTotemQueries& queries);

    uint64_t timer_start_ms() const noexcept { return timer_start_ms_; }
    int32_t restore_slot() const noexcept { return restore_slot_; }
    int32_t pending_delay_ms() const noexcept { return pending_delay_ms_; }
    int32_t effect_ticks() const noexcept { return effect_ticks_; }
    bool closing_inventory() const noexcept { return closing_inventory_; }
    bool opened_inventory() const noexcept { return opened_inventory_; }
    bool swap_latched() const noexcept { return swap_latched_; }

private:
    bool swap(const OffhandTotemOptions& options, const OffhandTotemFrame& frame,
              const OffhandTotemQueries& queries, int32_t slot);

    uint64_t timer_start_ms_ = 0;
    int32_t restore_slot_ = -1;
    int32_t pending_delay_ms_ = -1;
    int32_t effect_ticks_ = 0;
    bool closing_inventory_ = false;
    bool opened_inventory_ = false;
    bool swap_latched_ = false;
};

} // namespace opendrip
