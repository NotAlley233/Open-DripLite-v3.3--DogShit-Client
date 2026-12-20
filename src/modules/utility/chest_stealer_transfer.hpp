#pragma once

#include "chest_stealer_plan.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace opendrip {

enum class ContainerKeyRoute;

struct Module15TransferOptions {
    bool shift_click = false;
    bool title_filter = false;
    int32_t speed = 0;
    Module15PlanOptions plan;
};

struct Module15TransferFrame {
    int32_t version = 15;
    bool modern_input = false;
    bool has_player = false;
    bool has_world = false;
    bool has_settings = false;
    bool inventory_open = false;
    bool container_open = false;
    float partial_tick = 0.0f;
    uint64_t now_ms = 0;
};

struct Module15TransferStack {
    bool present = false;
    bool empty = true;
    bool restore_class = false;
    int32_t count = 0;
    int32_t maximum_count = 0;
    int32_t registry_id = 0;
};

struct Module15TransferQueries {
    void* context = nullptr;
    int32_t (*binding_virtual_key)(void*, int32_t logical_slot) = nullptr;
    bool (*inventory_available)(void*) = nullptr;
    Module15TransferStack (*inventory_stack)(void*, int32_t slot) = nullptr;
    bool (*supported_container)(void*) = nullptr;
    // An unavailable title is admissible when the container type matches.
    std::optional<bool> (*matches_container_title)(void*) = nullptr;
    // Empty vectors are valid. A false return means the menu or inventory is unavailable.
    bool (*read_plan)(void*, std::vector<Module15Item>& container, std::vector<Module15Item>& inventory) = nullptr;
    bool (*menu_available)(void*) = nullptr;
    Module15TransferStack (*menu_stack)(void*, int32_t slot) = nullptr;
    void (*transfer_slot)(void*, int32_t menu_slot, bool shift_click) = nullptr;
    void (*set_filter)(void*, int32_t index, int32_t value) = nullptr;
    void (*send_shift)(void*, bool modern_input, bool pressed) = nullptr;
    void (*schedule_key)(void*, ContainerKeyRoute route, int32_t key, bool pressed, uint64_t delay_ms) = nullptr;
    bool (*key_down)(void*, int32_t virtual_key) = nullptr;
    uint64_t (*clock_ms)(void*) = nullptr;
    double (*random_unit)(void*) = nullptr;
    int32_t (*hotbar_weapon_slot)(void*) = nullptr;
    // Live hosts can defer the count and limit reads until the IDs match.
    bool (*inventory_has_space)(void*, int32_t slot) = nullptr;
};

class Module15Transfer {
public:
    void phase2(const Module15TransferOptions& options, const Module15TransferFrame& frame,
                const Module15TransferQueries& host);
    void phase5(const Module15TransferOptions& options, const Module15TransferFrame& frame,
                const Module15TransferQueries& host);
    void deactivate(const Module15TransferFrame& frame, const Module15TransferQueries& host);
    void key_event(int32_t virtual_key, bool pressed) noexcept;

    bool active() const noexcept { return active_; }
    bool has_plan() const noexcept { return has_plan_; }
    bool filters_active() const noexcept { return filters_active_; }
    bool synthetic_shift_down() const noexcept { return synthetic_shift_down_; }
    bool physical_shift_down() const noexcept { return physical_shift_down_; }
    bool resumed_forward() const noexcept { return resumed_forward_; }
    bool close_requested() const noexcept { return close_requested_; }
    bool delayed_shift_release() const noexcept { return delayed_shift_release_; }
    int32_t attempts() const noexcept { return attempts_; }
    int32_t capacity() const noexcept { return capacity_; }
    int32_t last_menu_slot() const noexcept { return last_menu_slot_; }
    uint64_t step_started_ms() const noexcept { return step_started_ms_; }
    uint64_t step_delay_ms() const noexcept { return step_delay_ms_; }

private:
    bool transfer_next(const Module15TransferOptions& options, const Module15TransferFrame& frame,
                       const Module15TransferQueries& host);
    void set_hotbar_filters(const Module15TransferQueries& host, int32_t value);
    void clear_action(const Module15TransferFrame& frame, const Module15TransferQueries& host);
    void close_container(const Module15TransferFrame& frame, const Module15TransferQueries& host);
    void end_plan() noexcept;

    Module15Plan plan_;
    std::array<int32_t, 9> hotbar_keys_{-1, -1, -1, -1, -1, -1, -1, -1, -1};
    std::array<bool, 54> visited_{};
    int32_t inventory_key_ = -1;
    int32_t forward_key_ = -1;
    int32_t attempts_ = 0;
    int32_t capacity_ = 0;
    int32_t last_menu_slot_ = -1;
    uint64_t step_started_ms_ = 0;
    uint64_t step_delay_ms_ = 0;
    bool active_ = false;
    bool has_plan_ = false;
    bool physical_shift_down_ = false;
    bool synthetic_shift_down_ = false;
    bool resumed_forward_ = false;
    bool close_requested_ = false;
    bool delayed_shift_release_ = false;
    bool filters_active_ = false;
};

}
