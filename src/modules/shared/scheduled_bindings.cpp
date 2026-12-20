#include "scheduled_bindings.hpp"

#include <algorithm>
#include <exception>

namespace opendrip {

bool ScheduledBindings::reserve_additional(std::size_t count) noexcept {
    if (count > entries_.max_size() - entries_.size()) {
        return false;
    }
    try {
        entries_.reserve(entries_.size() + count);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool ScheduledBindings::enqueue(ScheduledBinding request) noexcept {
    try {
        entries_.push_back(request);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool ScheduledBindings::release_pending(int32_t slot) const noexcept {
    return std::any_of(entries_.begin(), entries_.end(), [slot](const ScheduledBinding& request) {
        return request.slot == slot && !request.pressed;
    });
}

void ScheduledBindings::dispatch(uint64_t now_millis, const ScheduledBindingHost& host) {
    dispatch(host, nullptr, now_millis);
}

void ScheduledBindings::dispatch(const ScheduledBindingHost& host, uint64_t (*read_millis)(void*)) {
    dispatch(host, read_millis, 0);
}

void ScheduledBindings::dispatch(const ScheduledBindingHost& host, uint64_t (*read_millis)(void*),
                                 uint64_t fixed_millis) {
    if (!host.ready) {
        clear();
        return;
    }
    std::vector<ScheduledBinding> due;
    due.reserve(entries_.size());
    std::vector<ScheduledScanInput> scan_inputs;
    if (!host.direct || std::any_of(entries_.begin(), entries_.end(), [](const ScheduledBinding& request) {
            return request.scan_code_only;
        })) {
        scan_inputs.reserve(entries_.size());
    }
    auto retained = entries_.begin();
    for (const auto& request : entries_) {
        const auto now_millis = read_millis ? read_millis(host.context) : fixed_millis;
        if (request.deadline_millis <= now_millis) {
            due.push_back(request);
        } else {
            *retained++ = request;
        }
    }
    entries_.erase(retained, entries_.end());

    for (const auto& request : due) {
        if (host.direct && !request.scan_code_only) {
            host.set_binding(host.context, request.slot, request.pressed);
        } else {
            const auto code = host.scan_code(host.context, request.slot);
            if (code != 0) {
                scan_inputs.push_back({static_cast<uint16_t>(code), request.pressed, request.slot});
            }
        }
    }
    if (!scan_inputs.empty()) {
        host.send_scan_codes(host.context, scan_inputs);
    }
}

}
