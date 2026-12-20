#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace opendrip {

struct ScheduledBinding {
    uint64_t deadline_millis;
    int32_t slot;
    bool pressed;
    bool scan_code_only = false;
};

struct ScheduledScanInput {
    uint16_t code;
    bool pressed;
    int32_t slot;
};

struct ScheduledBindingHost {
    void* context;
    bool ready;
    bool direct;
    int32_t (*scan_code)(void*, int32_t slot);
    void (*set_binding)(void*, int32_t slot, bool pressed);
    void (*send_scan_codes)(void*, const std::vector<ScheduledScanInput>& inputs);
};

class ScheduledBindings {
public:
    bool reserve_additional(std::size_t count) noexcept;
    bool enqueue(ScheduledBinding request) noexcept;
    void dispatch(uint64_t now_millis, const ScheduledBindingHost& host);
    void dispatch(const ScheduledBindingHost& host, uint64_t (*read_millis)(void*));
    void clear() noexcept { entries_.clear(); }
    bool empty() const noexcept { return entries_.empty(); }
    bool release_pending(int32_t slot) const noexcept;

private:
    void dispatch(const ScheduledBindingHost& host, uint64_t (*read_millis)(void*), uint64_t fixed_millis);
    std::vector<ScheduledBinding> entries_;
};

}
