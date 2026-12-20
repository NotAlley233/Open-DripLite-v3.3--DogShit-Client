#pragma once

#include <cstdint>
#include <string_view>
#include <unordered_set>

namespace opendrip {

std::uint64_t radar_roster_key(std::string_view name) noexcept;

class HudRadarRoster {
public:
    bool set(std::string_view name, bool member);
    bool contains(std::string_view name) const;
    bool empty() const noexcept;
    bool observe_button(bool held) noexcept;
    bool toggle(std::string_view name);

private:
    std::unordered_set<std::uint64_t> keys_;
    bool button_held_ = false;
};

}
