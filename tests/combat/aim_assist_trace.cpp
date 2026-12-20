#include "modules/combat/aim_assist.hpp"

#include <iomanip>
#include <iostream>
#include <limits>
#include <string>

namespace {

bool bit(unsigned flags, unsigned index) {
    return (flags & (1u << index)) != 0;
}

bool read_options(opendrip::TrackedAssociationOptions& options) {
    unsigned flags;
    if (!(std::cin >> options.target_mode >> flags >> options.range >> options.angular_limit >>
          options.retention_millis >> options.reach)) {
        return false;
    }
    options.require_attack = bit(flags, 0);
    options.require_held_item = bit(flags, 1);
    options.pause_on_block_hit = bit(flags, 2);
    options.retain_until_attack_release = bit(flags, 3);
    options.allow_invisible = bit(flags, 4);
    options.minimum_range = bit(flags, 5);
    options.require_line_of_sight = bit(flags, 6);
    options.extended_reach = bit(flags, 7);
    options.exclude_teammates = bit(flags, 8);
    options.exclude_listed = bit(flags, 9);
    options.exclude_classified_players = bit(flags, 10);
    return true;
}

bool read_frame(opendrip::TrackedAssociationFrame& frame) {
    unsigned flags;
    std::size_t count;
    auto& position = frame.player_position;
    if (!(std::cin >> flags >> frame.player_age >> frame.millis >> frame.last_other_attack_millis >>
          position[0] >> position[1] >> position[2] >> frame.eye_height >> frame.yaw >> frame.pitch >> count)) {
        return false;
    }
    frame.interaction_allowed = bit(flags, 0);
    frame.player_available = bit(flags, 1);
    frame.world_available = bit(flags, 2);
    frame.settings_available = bit(flags, 3);
    frame.attack_down = bit(flags, 4);
    frame.other_attack_enabled = bit(flags, 5);
    frame.held_item_passes = bit(flags, 6);
    frame.block_hit = bit(flags, 7);
    for (std::size_t index = 0; index < count; ++index) {
        opendrip::TrackedAssociationCandidate candidate;
        auto& center = candidate.position;
        if (!(std::cin >> candidate.id >> flags >> center[0] >> center[1] >> center[2] >>
              candidate.eye_height >> candidate.health)) {
            return false;
        }
        candidate.local_player = bit(flags, 0);
        candidate.local_vehicle = bit(flags, 1);
        candidate.player = bit(flags, 2);
        candidate.dead = bit(flags, 3);
        candidate.invisible = bit(flags, 4);
        candidate.invisible_to_player = bit(flags, 5);
        candidate.teammate = bit(flags, 6);
        candidate.listed = bit(flags, 7);
        candidate.classified_player = bit(flags, 8);
        candidate.line_of_sight = bit(flags, 9);
        frame.living.push_back(candidate);
        if (candidate.player) {
            frame.players.push_back(candidate);
        }
    }
    return true;
}

int trace_turn(bool modern) {
    opendrip::TrackedAssociation association;
    opendrip::TrackedAssociationOptions options;
    auto& turn = options.turn.emplace();
    opendrip::TrackedAssociationFrame frame;
    frame.interaction_allowed = true;
    frame.player_available = frame.world_available = frame.settings_available = true;
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    std::string command;
    while (std::cin >> command) {
        if (command == "seed") {
            std::uint32_t perturbation, horizontal, vertical;
            if (!(std::cin >> perturbation >> horizontal >> vertical)) {
                return 1;
            }
            association = {};
            association.seed_turn(perturbation, horizontal, vertical);
        } else if (command == "settings") {
            float sensitivity;
            if (!(std::cin >> turn.point_mode >> turn.adjust_pitch >> turn.horizontal_speed >>
                  turn.vertical_speed >> turn.deadzone_degrees >> sensitivity)) {
                return 1;
            }
            frame.turn_sensitivity = sensitivity;
            association.phase6(options, frame);
        } else if (command == "disable") {
            association.deactivate();
        } else if (command == "frame") {
            opendrip::TrackedAssociationTurnSample sample;
            bool available;
            double elapsed;
            if (!(std::cin >> available >> elapsed >> sample.yaw >> sample.pitch >>
                  sample.origin[0] >> sample.origin[1] >> sample.origin[2] >>
                  sample.target[0] >> sample.target[1] >> sample.target[2])) {
                return 1;
            }
            const auto result = association.turn(turn, available ? std::optional(sample) : std::nullopt, elapsed, modern);
            std::cout << result[0] << ' ' << result[1] << '\n';
        } else {
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}

}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--turn") {
        return trace_turn(std::string(argv[2]) == "modern");
    }
    opendrip::TrackedAssociation association;
    std::string command;
    while (std::cin >> command) {
        if (command == "reset") {
            association = {};
        } else if (command == "disable") {
            association.deactivate();
        } else if (command == "4" || command == "6") {
            opendrip::TrackedAssociationOptions options;
            opendrip::TrackedAssociationFrame frame;
            if (!read_options(options) || !read_frame(frame)) {
                return 1;
            }
            if (command == "4") {
                association.phase4(options, frame);
            } else {
                association.phase6(options, frame);
            }
        } else {
            return 1;
        }
        std::cout << association.published_id() << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
