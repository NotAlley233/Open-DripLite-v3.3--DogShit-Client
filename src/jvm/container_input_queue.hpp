#pragma once

#include "scheduled_window_route.hpp"
#include "../modules/shared/container_input.hpp"
#include "../modules/shared/scheduled_bindings.hpp"

namespace opendrip {

enum class GameVersion;
class Module39Keys;

class ContainerInputQueue {
public:
    void enqueue(ContainerKeyRoute route, int32_t key, bool pressed, uint64_t deadline) noexcept;
    void send_shift(HWND window, bool modern, bool pressed) noexcept;
    bool needs_dispatch() const noexcept;
    void cancel() noexcept;
    void dispatch(GameVersion version, ScheduledWindowRoute& route, Module39Keys& keys,
                  bool ready, bool interactable, void* context, void (*select_hotbar)(void*, int32_t));

private:
    struct WindowAction {
        ContainerKeyRoute route;
        int32_t key;
        bool pressed;
        uint64_t deadline;
        int32_t source = 1;
    };

    ScheduledBindings bindings_;
    std::vector<WindowAction> window_actions_;
    INPUT shift_press_{};
    uint16_t inventory_scan_down_ = 0;
    bool shift_down_ = false;
};

}
