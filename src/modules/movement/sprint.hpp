#pragma once

#include <cstdint>

namespace opendrip {

struct Module35Host {
    void* context = nullptr;
    void (*set_binding)(void*, bool pressed) = nullptr;
    bool (*sprinting)(void*) = nullptr;
    void (*set_sprinting)(void*, bool sprinting) = nullptr;
};

class Module35 {
public:
    explicit Module35(int32_t blocked_ticks = 0) noexcept : blocked_ticks_(blocked_ticks) {}

    void phase_one(bool interactable, const Module35Host& host);
    void deactivate(const Module35Host& host) const;
    void pause_for_secondary_attack(const Module35Host& host);
    void pause_next_phase() noexcept { blocked_ticks_ = 1; }

    int32_t blocked_ticks() const noexcept { return blocked_ticks_; }

private:
    int32_t blocked_ticks_;
};

}
