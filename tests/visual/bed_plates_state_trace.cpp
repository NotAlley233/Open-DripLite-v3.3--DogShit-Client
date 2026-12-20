#include "modules/visual/bed_plates.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <vector>

namespace {

using opendrip::BedBlock;
using opendrip::BedBlockPos;
using opendrip::BedBlockRead;
using opendrip::BedLabelPositionRead;

struct World {
    std::map<BedBlockPos, BedBlock> blocks;
    std::vector<BedBlockPos> discovered;
    std::vector<std::array<std::int32_t, 4>> chunks;
    std::vector<BedBlockPos> queries;
    std::int32_t minimum_y{};
    std::optional<std::int32_t> minimum_y_on_block;
    std::array<double, 3> player{};
    std::optional<std::array<double, 3>> cached_player;
    std::optional<double> player_x_on_block;
    bool warm_player{};
};

bool scan(void* context, std::int32_t x, std::int32_t z, std::int32_t sections,
          std::int32_t min_y, std::vector<BedBlockPos>& output) {
    auto& world = *static_cast<World*>(context);
    world.chunks.push_back({x, z, sections, min_y});
    output.swap(world.discovered);
    return true;
}

std::optional<BedBlock> block(void* context, BedBlockPos position, BedBlockRead read) {
    auto& world = *static_cast<World*>(context);
    world.queries.push_back(position);
    if (world.minimum_y_on_block) {
        world.minimum_y = *world.minimum_y_on_block;
        world.minimum_y_on_block.reset();
    }
    if (world.player_x_on_block) {
        world.player[0] = *world.player_x_on_block;
        world.player_x_on_block.reset();
    }
    const auto item = world.blocks.find(position);
    if (item == world.blocks.end()) {
        return std::nullopt;
    }
    auto result = item->second;
    if (read != BedBlockRead::map_color) {
        result.fallback_argb.reset();
    }
    return result;
}

std::optional<std::int32_t> minimum_y(void* context) {
    return static_cast<const World*>(context)->minimum_y;
}

std::optional<std::array<double, 3>> player_position(void* context, BedLabelPositionRead) {
    auto& world = *static_cast<World*>(context);
    if (!world.cached_player) {
        world.cached_player = world.player;
    }
    return world.cached_player;
}

template<typename T, std::size_t Size>
void write_values(const std::array<T, Size>& values) {
    for (const auto value : values) {
        std::cout << ' ' << value;
    }
}

void write_state(const World& world, const opendrip::BedLabels& state) {
    std::cout << world.chunks.size();
    for (const auto& chunk : world.chunks) {
        write_values(chunk);
    }
    std::cout << ' ' << world.queries.size();
    for (const auto& query : world.queries) {
        write_values(query);
    }
    std::cout << ' ' << state.labels().size();
    for (const auto& label : state.labels()) {
        write_values(label.position);
        std::cout << ' ' << label.materials.size();
        for (const auto& material : label.materials) {
            std::cout << ' ' << material.category << ' ' << material.argb;
        }
    }
    std::cout << '\n';
}

bool trace_order() {
    std::size_t count{};
    std::array<double, 3> player{};
    if (!(std::cin >> count >> player[0] >> player[1] >> player[2])) {
        return false;
    }
    std::vector<opendrip::BedLabel> labels(count);
    for (std::size_t index = 0; index < labels.size(); ++index) {
        auto& label = labels[index];
        if (!(std::cin >> label.position[0] >> label.position[1] >> label.position[2])) {
            return false;
        }
        label.materials.push_back({1, static_cast<std::uint32_t>(index)});
    }
    opendrip::order_bed_labels(labels, player);
    std::cout << labels.size();
    for (const auto& label : labels) {
        std::cout << ' ' << label.materials.front().argb;
    }
    std::cout << '\n';
    return true;
}

}

int main() {
    World world;
    opendrip::BedLabels state;
    for (char command; std::cin >> command;) {
        if (command == 'S') {
            if (!trace_order()) {
                return 1;
            }
            continue;
        }
        if (command == 'M') {
            std::int32_t min_y{};
            if (!(std::cin >> min_y)) {
                return 1;
            }
            world.minimum_y_on_block = min_y;
            continue;
        }
        if (command == 'W') {
            world.warm_player = true;
            continue;
        }
        if (command == 'X') {
            double x{};
            if (!(std::cin >> x)) {
                return 1;
            }
            world.player_x_on_block = x;
            continue;
        }
        if (command == 'T' || command == 'I') {
            world.chunks.clear();
            world.queries.clear();
            if (command == 'T') {
                std::int32_t age{};
                if (!(std::cin >> age >> world.player[0] >> world.player[1] >> world.player[2] >> world.minimum_y)) {
                    return 1;
                }
                world.cached_player = world.warm_player ? std::optional{world.player} : std::nullopt;
                world.warm_player = false;
                state.tick(age, {&world, scan, block, minimum_y, player_position});
            } else {
                state.invalidate_frame();
            }
            write_state(world, state);
            continue;
        }

        BedBlockPos position{};
        if (!(std::cin >> position[0] >> position[1] >> position[2])) {
            return 1;
        }
        if (command == 'D') {
            world.discovered.push_back(position);
        } else if (command == 'B') {
            std::int32_t id{}, shell_id{};
            std::int64_t color{};
            if (!(std::cin >> id >> color >> shell_id)) {
                return 1;
            }
            const auto fallback = color < 0 ? std::nullopt :
                std::optional<std::uint32_t>{static_cast<std::uint32_t>(color)};
            const auto shell = shell_id == 0 ? std::nullopt : std::optional<std::int32_t>{shell_id};
            world.blocks[position] = {id, fallback, shell};
        } else if (command == 'R') {
            world.blocks.erase(position);
        } else {
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
