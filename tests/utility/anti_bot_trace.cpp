#include "modules/utility/anti_bot.hpp"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

using opendrip::HudPlayerExclusions;
using opendrip::PlayerExclusionCheck;
using opendrip::PlayerExclusionQueries;
using opendrip::PlayerExclusionRules;

struct Observation {
    std::string name;
    std::int32_t id = -1;
    float pitch = 0.0f;
    bool grounded = false;
    bool invisible = false;
    bool moving = false;
    bool in_roster = false;
};

void sample(HudPlayerExclusions& exclusions, const PlayerExclusionRules& rules,
            const std::vector<Observation>& players, std::string* reads = nullptr) {
    struct Source {
        const Observation* player = nullptr;
        std::string* reads;

        void note(char read) const {
            if (reads) {
                reads->push_back(read);
            }
        }
    } source{nullptr, reads};
    const PlayerExclusionQueries queries{
        &source,
        [](void* context) -> std::optional<float> {
            const auto& input = *static_cast<Source*>(context);
            input.note('p');
            return input.player->pitch;
        },
        [](void* context) -> std::optional<std::int32_t> {
            const auto& input = *static_cast<Source*>(context);
            input.note('i');
            return input.player->id;
        },
        [](void* context, PlayerExclusionCheck check) -> std::optional<bool> {
            const auto& input = *static_cast<Source*>(context);
            switch (check) {
                case PlayerExclusionCheck::grounded: input.note('g'); return input.player->grounded;
                case PlayerExclusionCheck::visible: input.note('v'); return !input.player->invisible;
                case PlayerExclusionCheck::movement: input.note('m'); return input.player->moving;
                case PlayerExclusionCheck::roster: input.note('r'); return input.player->in_roster;
            }
            return std::nullopt;
        },
    };
    exclusions.clear_frame();
    for (const auto& player : players) {
        source.player = &player;
        exclusions.observe(rules, player.name, queries);
    }
}

bool check_state() {
    HudPlayerExclusions exclusions;
    sample(exclusions, {}, {{"Aa", 12, 90.01f}, {"BB", 16}});
    if (exclusions.empty() || !exclusions.contains("Aa") || !exclusions.contains("BB") ||
        exclusions.contains("Other")) {
        return false;
    }
    sample(exclusions, {}, {});
    if (exclusions.contains("Aa")) {
        return false;
    }
    sample(exclusions, {}, {{"Aa", 17, 90.0f}});
    if (!exclusions.contains("Aa")) {
        return false;
    }
    exclusions.clear_frame();
    if (!exclusions.empty()) {
        return false;
    }
    sample(exclusions, {}, {{"BB", 17}});
    if (!exclusions.contains("BB")) {
        return false;
    }
    exclusions.reset();
    sample(exclusions, {}, {{"Aa", 17, 90.0f}});
    if (exclusions.contains("Aa")) {
        return false;
    }

    const PlayerExclusionRules require_movement{false, false, false, true};
    sample(exclusions, {}, {{"Aa", 17, 90.0f, false, false, true}});
    sample(exclusions, require_movement, {{"Aa", 17}});
    if (!exclusions.contains("Aa")) {
        return false;
    }
    sample(exclusions, require_movement, {{"BB", 18, 0.0f, false, false, true}});
    sample(exclusions, require_movement, {{"Aa", 19}});
    return !exclusions.contains("Aa");
}

bool read_name(std::string& name) {
    std::string encoded;
    if (!(std::cin >> encoded)) {
        return false;
    }
    if (encoded == "-") {
        name.clear();
        return true;
    }
    if (encoded.size() % 2 != 0) {
        return false;
    }
    constexpr std::string_view digits = "0123456789abcdef";
    name.clear();
    name.reserve(encoded.size() / 2);
    for (std::size_t offset = 0; offset < encoded.size(); offset += 2) {
        const auto high = digits.find(encoded[offset]);
        const auto low = digits.find(encoded[offset + 1]);
        if (high == std::string_view::npos || low == std::string_view::npos) {
            return false;
        }
        name.push_back(static_cast<char>(high * 16 + low));
    }
    return true;
}

bool read_frame(HudPlayerExclusions& exclusions) {
    unsigned rules_bits;
    std::size_t count;
    if (!(std::cin >> rules_bits >> count)) {
        return false;
    }
    const PlayerExclusionRules rules{(rules_bits & 1) != 0, (rules_bits & 2) != 0,
                                     (rules_bits & 4) != 0, (rules_bits & 8) != 0};
    std::vector<Observation> players(count);
    for (auto& player : players) {
        std::uint32_t pitch_bits;
        unsigned player_flags;
        if (!read_name(player.name) || !(std::cin >> player.id >> pitch_bits >> player_flags)) {
            return false;
        }
        std::memcpy(&player.pitch, &pitch_bits, sizeof(pitch_bits));
        player.grounded = (player_flags & 1) != 0;
        player.invisible = (player_flags & 2) != 0;
        player.moving = (player_flags & 4) != 0;
        player.in_roster = (player_flags & 8) != 0;
    }
    std::string reads;
    sample(exclusions, rules, players, &reads);
    std::cout << "reads " << (reads.empty() ? "-" : reads) << '\n';
    return true;
}

}

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view(argv[1]) == "--check") {
        return check_state() ? 0 : 1;
    }
    HudPlayerExclusions exclusions;
    std::string command;
    while (std::cin >> command) {
        if (command == "frame") {
            if (!read_frame(exclusions)) {
                return 1;
            }
        } else if (command == "query") {
            std::string name;
            if (!read_name(name)) {
                return 1;
            }
            std::cout << exclusions.contains(name) << '\n';
        } else if (command == "reset") {
            exclusions.reset();
        } else {
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
