#include "modules/visual/name_tags_held_item.hpp"

#include <cstring>
#include <iostream>

int main() {
    using namespace opendrip;
    char operation;
    while (std::cin >> operation) {
        switch (operation) {
        case 'I': {
            bool modern;
            int id;
            if (!(std::cin >> modern >> id)) {
                return 1;
            }
            std::cout << static_cast<unsigned>(fixed_player_tag_held_glyph(modern, id)) << ' '
                      << player_tag_sword_color(modern, id) << ' ' << is_player_tag_wool(modern, id) << '\n';
            break;
        }
        case 'T': {
            std::uint32_t raw_speed;
            if (!(std::cin >> raw_speed)) {
                return 1;
            }
            float speed;
            static_assert(sizeof(speed) == sizeof(raw_speed));
            std::memcpy(&speed, &raw_speed, sizeof(speed));
            std::cout << player_tag_tool_color(speed) << '\n';
            break;
        }
        case 'W': {
            int metadata;
            if (!(std::cin >> metadata)) {
                return 1;
            }
            const auto color = player_tag_wool_metadata_color(metadata);
            std::cout << color.has_value() << ' ' << color.value_or(0) << '\n';
            break;
        }
        default:
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
