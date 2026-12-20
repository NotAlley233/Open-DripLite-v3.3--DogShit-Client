#include "modules/movement/strafe_geometry.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

template <class Value>
bool read_number(Value& value) {
    std::string token;
    if (!(std::cin >> token)) {
        return false;
    }
    char* end = nullptr;
    value = static_cast<Value>(std::strtod(token.c_str(), &end));
    return end == token.c_str() + token.size();
}

bool read_position(std::array<double, 3>& position) {
    return read_number(position[0]) && read_number(position[1]) && read_number(position[2]);
}

}

int main() {
    opendrip::Module36Geometry geometry;
    std::string operation;
    while (std::cin >> operation) {
        opendrip::Module36Player player;
        opendrip::Module36Target target;
        float range;
        if (operation == "reset") {
            geometry = {};
        } else if (operation == "select") {
            float bearing;
            if (!read_number(bearing) || !read_number(range) || !read_position(player.position) ||
                !read_number(player.yaw) || !read_position(target.position)) {
                return 1;
            }
            std::cout << opendrip::module36_candidate_in_range(player, target, bearing, range) << '\n';
        } else if (operation == "mask") {
            bool present, excluded;
            if (!read_number(range) || !(std::cin >> player.age >> player.last_attack_age >> present >> excluded) ||
                !read_position(player.position) || !read_position(target.position) || !(std::cin >> target.hurt_time)) {
                return 1;
            }
            std::cout << geometry.movement_mask(player, present ? &target : nullptr, range, excluded) << '\n';
        } else {
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
