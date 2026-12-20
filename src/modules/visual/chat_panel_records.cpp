#include "chat_panel_records.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace opendrip {

void HudPanelRecords::post(HudPanelRecord record) {
    constexpr std::size_t limit = 100;
    entries_.reserve(limit);
    if (entries_.size() == limit) {
        entries_.erase(entries_.begin());
    }
    if (record.id != -1) {
        mark_all_read();
    }
    record.read = record.id != -1 || record.kind == 5;
    entries_.push_back(std::move(record));
    available_ = true;
}

void HudPanelRecords::clear() noexcept {
    entries_.clear();
    available_ = true;
}

void HudPanelRecords::mark_all_read() noexcept {
    for (auto& entry : entries_) {
        entry.read = true;
    }
}

std::optional<uint32_t> HudPanelRecords::unread_count() const noexcept {
    if (!available_) {
        return std::nullopt;
    }
    const auto count = std::count_if(entries_.begin(), entries_.end(), [](const auto& entry) { return !entry.read; });
    return static_cast<uint32_t>(count);
}

}
