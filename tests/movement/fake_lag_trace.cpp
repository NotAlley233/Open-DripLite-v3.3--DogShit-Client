#include "modules/movement/fake_lag.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>

namespace {

void read_point(opendrip::PositionTrailPoint& point) {
    for (auto& coordinate : point) {
        std::cin >> coordinate;
    }
}

int layout_trace() {
    using namespace opendrip;
    PositionTrailSettings settings{};
    while (std::cin >> settings.active) {
        PositionTrailView view{};
        PositionTrailPoint anchor{};
        std::size_t count;
        std::cin >> settings.show_trail >> settings.effect_mode >> view.frame_ready >> view.version_selection
                 >> view.player_height >> count;
        if (!std::cin) {
            return 1;
        }
        for (auto& channel : settings.rgb) {
            std::cin >> channel;
        }
        read_point(view.origin);
        read_point(anchor);
        std::vector<PositionTrailPoint> points(count);
        for (auto& point : points) {
            read_point(point);
        }
        if (!std::cin) {
            return 1;
        }
        const auto plan = layout_position_trail(settings, view, anchor, points);
        std::cout << plan.composite_outline << ' ' << plan.boxes.size();
        for (const auto& model : plan.boxes) {
            for (const auto value : plan.color) {
                std::cout << ' ' << value;
            }
            for (const auto value : model) {
                std::cout << ' ' << value;
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

int capture_trace() {
    using namespace opendrip;
    PositionTrailCapture capture;
    PositionTrailCaptureSettings settings;
    char operation;
    while (std::cin >> operation) {
        std::size_t reads = 0;
        std::size_t searches = 0;
        std::size_t visited = 0;
        std::string accesses;
        int query_result = 0;
        std::int32_t delay = 0;
        switch (operation) {
        case 'N':
            capture = {};
            break;
        case 'C':
            std::cin >> settings.activation_key >> settings.mode >> settings.event_limit >> settings.show_trail
                     >> settings.require_weapon >> settings.alternate_sampling >> settings.cancel_on_recent_attack
                     >> settings.cancel_on_damage >> settings.check_damage_while_inactive;
            break;
        case 'K': {
            std::int32_t key;
            bool was_down, pressed;
            if (!(std::cin >> key >> was_down >> pressed)) {
                return 1;
            }
            capture.handle_key(settings, key, was_down, pressed);
            break;
        }
        case 'S': {
            PositionTrailCaptureFrame frame;
            bool holds_weapon;
            std::array<std::int32_t, 3> counters;
            unsigned position_fallback, integer_fallback;
            double alternate_random;
            std::size_t times, candidates;
            if (!(std::cin >> frame.ready >> holds_weapon >> counters[0] >> counters[1] >> counters[2]
                           >> alternate_random >> position_fallback >> integer_fallback >> times >> candidates) || times == 0) {
                return 1;
            }
            PositionTrailPoint position;
            read_point(position);
            std::vector<std::int64_t> clock(times);
            for (auto& time : clock) {
                std::cin >> time;
            }
            struct Candidate {
                PositionTrailPoint position;
                bool eligible;
            };
            std::vector<Candidate> players(candidates);
            for (auto& candidate : players) {
                std::cin >> candidate.eligible;
                read_point(candidate.position);
            }
            if (!std::cin) {
                return 1;
            }
            frame.position = [&] {
                for (std::size_t axis = 0; axis < position.size(); ++axis) {
                    if ((position_fallback & (1u << axis)) != 0) {
                        accesses += "xyz"[axis];
                        if (position[axis] != std::numeric_limits<double>::max()) {
                            position_fallback &= ~(1u << axis);
                        }
                    }
                }
                return position;
            };
            frame.holds_weapon = [&] {
                accesses += 'w';
                return holds_weapon;
            };
            frame.counter = [&](PositionTrailCounter counter) {
                const auto index = static_cast<std::size_t>(counter);
                if ((integer_fallback & (1u << index)) != 0) {
                    accesses += "abh"[index];
                    if (counters[index] != -1) {
                        integer_fallback &= ~(1u << index);
                    }
                }
                return counters[index];
            };
            capture.stage6(settings, frame, [&] {
                accesses += 't';
                return clock[std::min(reads++, times - 1)];
            }, [&] {
                accesses += 'r';
                return alternate_random;
            }, [&] {
                accesses += 's';
                ++searches;
                return std::any_of(players.begin(), players.end(), [&](const Candidate& candidate) {
                    accesses += 'v';
                    ++visited;
                    if (!candidate.eligible) {
                        return false;
                    }
                    accesses += 'c';
                    return is_within_position_trail_range(*frame.position(), candidate.position);
                });
            });
            break;
        }
        case 'R': {
            bool allowed;
            std::int32_t configured_delay;
            if (!(std::cin >> allowed >> configured_delay >> delay)) {
                return 1;
            }
            query_result = static_cast<int>(capture.query_delay(allowed, settings.alternate_sampling,
                                                                  configured_delay, delay));
            break;
        }
        case 'B': {
            bool allowed, hold_reads;
            if (!(std::cin >> allowed >> hold_reads)) {
                return 1;
            }
            query_result = capture.query_read(settings, allowed, hold_reads);
            break;
        }
        case 'D':
            capture.reset();
            break;
        default:
            return 1;
        }
        if (!std::cin) {
            return 1;
        }
        std::cout << (accesses.empty() ? "-" : accesses) << ' ' << reads << ' ' << searches << ' ' << visited
                  << ' ' << capture.active() << ' ' << capture.samples().size()
                  << ' ' << query_result << ' ' << delay;
        for (const double coordinate : capture.anchor()) {
            std::cout << ' ' << coordinate;
        }
        for (const auto& point : capture.samples()) {
            for (const double coordinate : point) {
                std::cout << ' ' << coordinate;
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

}

int main(int argc, char** argv) {
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    if (argc == 1) {
        return layout_trace();
    }
    return argc == 2 && std::string_view(argv[1]) == "--capture" ? capture_trace() : 1;
}
