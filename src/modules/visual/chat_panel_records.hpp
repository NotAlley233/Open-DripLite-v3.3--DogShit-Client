#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace opendrip {

struct HudPanelRecord {
    int32_t id;
    uint32_t title_argb;
    uint8_t kind;
    uint8_t use_accent;
    std::string title;
    std::string body;
    bool read = false;
};

class HudPanelRecords {
public:
    void post(HudPanelRecord record);
    void clear() noexcept;
    void mark_all_read() noexcept;
    std::optional<uint32_t> unread_count() const noexcept;
    bool available() const noexcept { return available_; }
    const std::vector<HudPanelRecord>& entries() const { return entries_; }

private:
    std::vector<HudPanelRecord> entries_;
    bool available_ = false;
};

}
