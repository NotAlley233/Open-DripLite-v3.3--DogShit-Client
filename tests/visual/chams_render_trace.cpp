#include "modules/visual/chams_render.hpp"

#include <cstring>
#include <iostream>

namespace {

using namespace opendrip;

uint32_t bits(float value) {
    uint32_t result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

bool read_rgb(Module14Rgb& color) {
    for (auto& component : color) {
        uint32_t word;
        if (!(std::cin >> word)) {
            return false;
        }
        std::memcpy(&component, &word, sizeof(word));
    }
    return true;
}

const Module14RenderHost host{
    nullptr,
    [](void*, uint32_t capability, bool enabled) { std::cout << "cap:" << capability << ':' << enabled << ' '; },
    [](void*, float factor, float units) { std::cout << "offset:" << bits(factor) << ':' << bits(units) << ' '; },
    [](void*, const Module14Rgb& rgb) {
        std::cout << "color:" << bits(rgb[0]) << ':' << bits(rgb[1]) << ':' << bits(rgb[2]) << ' ';
    },
    [](void*) { std::cout << "white "; },
};

bool apply(char operation, Module14Render& render, Module14RenderOptions& options) {
    Module14Record record;
    Module14Rgb vector;
    uint32_t capability;
    int version;
    switch (operation) {
    case 'z':
        render = Module14Render{};
        return true;
    case 'o':
        return (std::cin >> options.polygon_offset >> options.tint >> options.tint_roster >> options.tint_teammates) &&
               read_rgb(options.primary) && read_rgb(options.secondary) && read_rgb(options.roster) &&
               read_rgb(options.teammate) && read_rgb(options.associated);
    case 'm':
        if (!read_rgb(record.translation) ||
            !(std::cin >> record.primary_color >> record.roster_match >> record.teammate >> record.associated)) {
            return false;
        }
        render.remember(record);
        return true;
    case 't':
    case 's':
        if (!read_rgb(vector)) {
            return false;
        }
        if (operation == 't') {
            render.translate(vector[0], vector[1], vector[2]);
        } else {
            render.scale(vector[0], vector[1], vector[2], options, host);
        }
        return true;
    case 'c':
        render.reapply_tint(options, host);
        return true;
    case 'e':
        if (!(std::cin >> capability)) {
            return false;
        }
        if (render.enable(capability, host)) {
            std::cout << "collect ";
        }
        return true;
    case 'd':
        if (!(std::cin >> capability >> version)) {
            return false;
        }
        render.disable(capability, version, options, host);
        return true;
    case 'r':
        render.reset_frame();
        return true;
    case 'x':
        render.deactivate(host);
        return true;
    case 'n':
        return true;
    default:
        return false;
    }
}

}

int main() {
    Module14Render render;
    Module14RenderOptions options;
    char operation;
    while (std::cin >> operation) {
        if (!apply(operation, render, options)) {
            return 1;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
