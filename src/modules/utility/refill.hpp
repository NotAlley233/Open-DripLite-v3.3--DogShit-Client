#pragma once

#include "../shared/container_input.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace opendrip {

struct Module33RefillOptions {
    int32_t trigger_key = 0;
    int32_t item_mode = 0;
    int32_t speed = 0;
    bool shift_click = false;
    bool merge_stacks = false;
    bool automatic = false;
    bool extended_range = false;
    float range = 0.0f;
};

struct Module33RefillFrame {
    int32_t version = 15;
    bool modern_input = false;
    bool has_player = false;
    bool has_world = false;
    bool has_settings = false;
    bool interactable = false;
    bool inventory_open = false;
    float partial_tick = 0.0f;
    uint64_t now_ms = 0;
};

struct Module33Stack {
    bool present = false;
    bool empty = true;
    bool first = false;
    bool second = false;
    bool merge_class = false;
    bool restore_class = false;
    int32_t count = 0;
    int32_t registry_id = 0;
};

using Module33KeyRoute = ContainerKeyRoute;

struct Module33RefillQueries {
    void* context = nullptr;
    int32_t (*binding_virtual_key)(void*, int32_t logical_slot) = nullptr;
    bool (*inventory_available)(void*) = nullptr;
    bool (*inventory_slot_occupied)(void*, int32_t slot, bool merge_is_space) = nullptr;
    Module33Stack (*inventory_stack)(void*, int32_t slot) = nullptr;
    std::optional<int32_t> (*menu_size)(void*) = nullptr;
    Module33Stack (*menu_stack)(void*, int32_t slot) = nullptr;
    std::optional<float> (*current_health)(void*) = nullptr;
    bool (*nearby_player)(void*, float range) = nullptr;
    void (*transfer_slot)(void*, int32_t menu_slot, bool shift_click) = nullptr;
    void (*set_filter)(void*, int32_t index, int32_t value) = nullptr;
    void (*send_shift)(void*, bool modern_input, bool pressed) = nullptr;
    void (*schedule_key)(void*, Module33KeyRoute route, int32_t key, bool pressed, uint64_t delay_ms) = nullptr;
    bool (*key_down)(void*, int32_t virtual_key) = nullptr;
    uint64_t (*clock_ms)(void*) = nullptr;
    double (*random_unit)(void*) = nullptr;
    bool (*inventory_category_matches)(void*, int32_t slot, bool second_class) = nullptr;
    int32_t (*hotbar_weapon_slot)(void*) = nullptr;
};

class Module33Refill {
public:
    void phase2(const Module33RefillOptions& options, const Module33RefillFrame& frame,
                const Module33RefillQueries& queries);
    void phase5(const Module33RefillOptions& options, const Module33RefillFrame& frame,
                const Module33RefillQueries& queries);
    void deactivate(const Module33RefillFrame& frame, const Module33RefillQueries& queries);
    void key_event(const Module33RefillOptions& options, int32_t virtual_key, bool pressed) noexcept;

    bool eligible() const noexcept { return eligible_; }
    bool active() const noexcept { return active_; }
    bool filters_active() const noexcept { return filters_active_; }
    int32_t attempts() const noexcept { return attempts_; }
    int32_t capacity() const noexcept { return capacity_; }
    int32_t last_menu_slot() const noexcept { return last_menu_slot_; }

private:
    bool eligible_for_automatic(const Module33RefillOptions& options, const Module33RefillFrame& frame,
                                const Module33RefillQueries& queries);
    bool transfer_next(const Module33RefillOptions& options, const Module33RefillFrame& frame,
                       const Module33RefillQueries& queries);
    void set_hotbar_filters(const Module33RefillQueries& queries, int32_t value);
    void clear_action(const Module33RefillFrame& frame, const Module33RefillQueries& queries);
    void close_inventory(const Module33RefillFrame& frame, const Module33RefillQueries& queries);

    std::array<int32_t, 9> hotbar_keys_{-1, -1, -1, -1, -1, -1, -1, -1, -1};
    int32_t inventory_key_ = -1;
    int32_t forward_key_ = -1;
    std::array<bool, 64> visited_{};
    uint64_t step_started_ms_ = 0;
    uint64_t step_delay_ms_ = 0;
    uint64_t automatic_started_ms_ = 0;
    int32_t attempts_ = 0;
    int32_t capacity_ = 0;
    int32_t last_menu_slot_ = -1;
    bool eligible_ = true;
    bool active_ = false;
    bool may_open_inventory_ = false;
    bool physical_shift_down_ = false;
    bool synthetic_shift_down_ = false;
    bool opened_inventory_ = false;
    bool close_requested_ = false;
    bool delayed_shift_release_ = false;
    bool filters_active_ = false;
    bool automatic_waiting_ = false;
};

} // namespace opendrip
