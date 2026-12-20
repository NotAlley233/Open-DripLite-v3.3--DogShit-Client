#include "modules/settings/friends_roster.hpp"

#include <iostream>
#include <string>
#include <string_view>

namespace {

bool check_button() {
    opendrip::HudRadarRoster roster;
    if (!roster.observe_button(true) || !roster.toggle("bB") || roster.observe_button(true) ||
        !roster.contains("cc") || roster.contains("Peer")) {
        return false;
    }
    if (roster.observe_button(false) || !roster.observe_button(true) || roster.toggle("cc") || !roster.empty()) {
        return false;
    }
    // An unavailable player name still consumes the initial press.
    return !roster.observe_button(false) && roster.observe_button(true) && !roster.observe_button(true) &&
           !roster.observe_button(false) && roster.observe_button(true) && roster.toggle("") &&
           roster.contains("") && roster.set("", false) && roster.empty();
}

}

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view(argv[1]) == "--check") {
        return check_button() ? 0 : 1;
    }
    constexpr std::string_view digits = "0123456789abcdef";
    std::string encoded;
    std::string name;
    while (std::getline(std::cin, encoded)) {
        if (encoded.size() % 2 != 0) {
            return 1;
        }
        name.clear();
        name.reserve(encoded.size() / 2);
        for (std::size_t offset = 0; offset < encoded.size(); offset += 2) {
            const auto high = digits.find(encoded[offset]);
            const auto low = digits.find(encoded[offset + 1]);
            if (high == std::string_view::npos || low == std::string_view::npos) {
                return 1;
            }
            name.push_back(static_cast<char>(high * 16 + low));
        }
        std::cout << opendrip::radar_roster_key(name) << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
