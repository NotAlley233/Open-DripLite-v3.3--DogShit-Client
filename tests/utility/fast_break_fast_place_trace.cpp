#include "modules/utility/fast_break_fast_place.hpp"

#include <array>
#include <cstring>
#include <iostream>
#include <string_view>
#include <vector>

namespace {

float read_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

struct Observation {
    int32_t break_delay = 0;
    uint32_t progress = 0;
    int32_t use_delay = 0;
    int32_t use_ticks = 0;
    std::vector<int> events;
};

bool sample_break(opendrip::InteractionDelayState& state, int32_t version, Observation& observed) {
    using namespace opendrip;
    int refs, flags;
    FastBreakSettings settings;
    uint32_t multiplier;
    bool tool, bed;
    if (!(std::cin >> refs >> flags >> settings.hit_delay >> multiplier >> observed.break_delay >> observed.progress >>
          tool >> bed)) {
        return false;
    }
    settings.require_tool = (flags & 1) != 0;
    settings.instant = (flags & 2) != 0;
    settings.ignore_beds = (flags & 4) != 0;
    settings.damage_multiplier = read_float(multiplier);

    InteractionDelayHost host;
    host.read_break_delay = [&] { observed.events.push_back(1); return observed.break_delay; };
    host.write_break_delay = [&](int32_t delay) { observed.events.push_back(2); observed.break_delay = delay; };
    host.read_break_progress = [&] { observed.events.push_back(3); return read_float(observed.progress); };
    host.write_break_progress = [&](float progress) { observed.events.push_back(4); observed.progress = float_bits(progress); };
    host.holds_break_tool = [&] { observed.events.push_back(5); return tool; };
    host.targets_bed = [&] { observed.events.push_back(6); return bed; };
    state.stage1(refs == 7, false, version, &settings, nullptr, host);
    return true;
}

opendrip::FastPlaceItem place_item(int32_t version, int code) {
    if (code < 0) {
        return {};
    }
    if (code == 1) {
        return {true, std::nullopt};
    }
    const std::array<int32_t, 3> ids = version == 15 ? std::array<int32_t, 3>{384, 332, 344}
                                                     : std::array<int32_t, 3>{1138, 945, 960};
    return {false, code >= 2 && code <= 4 ? ids[code - 2] : 1};
}

bool sample_place(opendrip::InteractionDelayState& state, int32_t version, Observation& observed) {
    using namespace opendrip;
    FastPlaceSettings settings;
    int refs, main_item, off_item;
    int32_t observed_ticks, interlocked;
    if (!(std::cin >> refs >> interlocked >> observed.use_ticks >> observed_ticks >> settings.use_delay >>
          observed.use_delay >> main_item >> off_item)) {
        return false;
    }
    InteractionDelayHost host;
    host.read_item_use_ticks = [&] {
        if (observed.use_ticks == -1) {
            observed.events.push_back(7);
            observed.use_ticks = observed_ticks;
        }
        return observed.use_ticks;
    };
    bool started_item_probe = false;
    host.read_place_item = [&](bool offhand) {
        if (!started_item_probe) {
            observed.events.push_back(8);
            started_item_probe = true;
        }
        observed.events.push_back(offhand ? 9 : 10);
        return place_item(version, offhand ? off_item : main_item);
    };
    host.read_use_delay = [&] { observed.events.push_back(12); return observed.use_delay; };
    host.write_use_delay = [&](int32_t delay) { observed.events.push_back(13); observed.use_delay = delay; };
    state.stage1(refs == 7, interlocked != 0, version, nullptr, &settings, host);
    return true;
}

}

int main(int argc, char** argv) {
    int32_t version = 15;
    if (argc == 2 && std::string_view(argv[1]) == "54") {
        version = 54;
    } else if (argc > 1 && (argc != 2 || std::string_view(argv[1]) != "15")) {
        return 1;
    }

    opendrip::InteractionDelayState state;
    char operation;
    while (std::cin >> operation) {
        Observation observed;
        switch (operation) {
        case 'b':
            if (!sample_break(state, version, observed)) {
                return 1;
            }
            break;
        case 'p':
            if (!sample_place(state, version, observed)) {
                return 1;
            }
            break;
        case 'r':
            // The disable slot leaves the recorded breaking progress intact.
            break;
        default:
            return 1;
        }
        std::cout << float_bits(state.previous_break_progress()) << ' ' << observed.break_delay << ' '
                  << observed.progress << ' ' << observed.use_delay << ' ' << observed.use_ticks;
        for (const int event : observed.events) {
            std::cout << ' ' << event;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
