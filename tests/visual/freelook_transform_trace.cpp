#include "modules/visual/freelook_transform.hpp"

#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string>

namespace {

using namespace opendrip;

template <typename Number>
bool read_number(Number& value, Number (*parse)(const char*, char**)) {
    std::string token;
    if (!(std::cin >> token)) {
        return false;
    }
    char* end = nullptr;
    value = parse(token.c_str(), &end);
    return end == token.c_str() + token.size();
}

bool trace_translation(ViewOverrideTransform& camera) {
    float x, y, z;
    bool present;
    ViewDistances distances;
    if (!read_number(x, std::strtof) || !read_number(y, std::strtof) || !read_number(z, std::strtof) ||
        !(std::cin >> present) || !read_number(distances.physical, std::strtod) ||
        !read_number(distances.display, std::strtod)) {
        return false;
    }
    const auto match = camera.translate(x, y, z, present ? std::optional{distances} : std::nullopt);
    std::cout << match.sync_renderer << ' ' << match.correction.has_value();
    if (match.correction) {
        std::cout << ' ' << match.correction->undo_z << ' ' << match.correction->display_z;
    }
    std::cout << '\n';
    return true;
}

bool trace_rotation(ViewOverrideTransform& camera) {
    float angle, x, y;
    ViewRotation host, physical, display;
    for (float* value : {&angle, &x, &y, &host.yaw, &host.pitch, &physical.yaw, &physical.pitch,
                         &display.yaw, &display.pitch}) {
        if (!read_number(*value, std::strtof)) {
            return false;
        }
    }
    const auto match = camera.rotate(angle, x, y, host, physical);
    if (!match) {
        std::cout << "0\n";
        return true;
    }
    std::cout << (match->axis == ViewRotationAxis::pitch ? 1 : 2) << ' ' << match->undo_angle << ' '
              << match->display_angle(display) << ' ' << match->physical_angle.has_value();
    if (match->physical_angle) {
        std::cout << ' ' << *match->physical_angle;
    }
    std::cout << '\n';
    return true;
}

}

int main() {
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    opendrip::ViewOverrideTransform camera;
    char operation;
    while (std::cin >> operation) {
        switch (operation) {
        case 'b':
            camera.begin();
            break;
        case 'a':
            camera.rearm();
            break;
        case 'e':
            camera.end();
            break;
        case 't':
            if (!trace_translation(camera)) {
                return 1;
            }
            break;
        case 'r':
            if (!trace_rotation(camera)) {
                return 1;
            }
            break;
        default:
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
