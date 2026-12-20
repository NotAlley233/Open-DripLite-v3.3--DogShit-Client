#include "friends_roster.hpp"

#include <utility>

namespace opendrip {

std::uint64_t radar_roster_key(std::string_view name) noexcept {
    std::uint64_t key = 0;
    for (const auto character : name) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte == 0) {
            break;
        }
        const int signed_byte = byte < 0x80 ? byte : byte - 0x100;
        key = key * 31 + (static_cast<std::uint64_t>(signed_byte) ^ 0x0d);
    }
    return key;
}

bool HudRadarRoster::set(std::string_view name, bool member) {
    const auto key = radar_roster_key(name);
    return member ? keys_.insert(key).second : keys_.erase(key) != 0;
}

bool HudRadarRoster::contains(std::string_view name) const {
    return keys_.find(radar_roster_key(name)) != keys_.end();
}

bool HudRadarRoster::empty() const noexcept {
    return keys_.empty();
}

bool HudRadarRoster::observe_button(bool held) noexcept {
    return !std::exchange(button_held_, held) && held;
}

bool HudRadarRoster::toggle(std::string_view name) {
    const auto key = radar_roster_key(name);
    const bool added = keys_.erase(key) == 0;
    if (added) {
        keys_.insert(key);
    }
    return added;
}

}
