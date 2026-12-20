#include "modules/visual/block_esp_scan.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

using opendrip::BlockHighlightRecord;

struct World {
    std::vector<std::array<std::int32_t, 4>> chunks;
    std::vector<std::array<std::int32_t, 3>> validations;
    std::int32_t record_count{};
    std::int32_t first_position{};
};

void scan_chunk(void* context, std::int32_t x, std::int32_t z, std::int32_t sections,
                std::int32_t min_y, std::vector<BlockHighlightRecord>& pending) {
    auto& world = *static_cast<World*>(context);
    world.chunks.push_back({x, z, sections, min_y});
    if (world.chunks.size() == 1) {
        for (std::int32_t index = 0; index < world.record_count; ++index) {
            BlockHighlightRecord record;
            record.position[0] = world.first_position + index;
            pending.push_back(record);
        }
    }
}

void validate_range(void* context, BlockHighlightRecord* first, std::size_t count, std::int32_t min_y) {
    auto& world = *static_cast<World*>(context);
    world.validations.push_back({first->position[0], static_cast<std::int32_t>(count), min_y});
    for (std::size_t index = 0; index < count; ++index) {
        first[index].validated = true;
    }
}

void write_trace(const World& world, opendrip::BlockHighlightScan& scan) {
    std::cout << world.chunks.size();
    for (const auto& chunk : world.chunks) {
        for (const auto value : chunk) {
            std::cout << ' ' << value;
        }
    }
    std::cout << ' ' << world.validations.size();
    for (const auto& range : world.validations) {
        for (const auto value : range) {
            std::cout << ' ' << value;
        }
    }
    const auto& records = scan.records();
    const auto validated = std::count_if(records.begin(), records.end(),
                                         [](const auto& record) { return record.validated; });
    std::cout << ' ' << records.size()
              << ' ' << (records.empty() ? 0 : records.front().position[0])
              << ' ' << (records.empty() ? 0 : records.back().position[0])
              << ' ' << validated
              << ' ' << scan.validation_mode()
              << ' ' << scan.take_dirty() << '\n';
}

}

int main() {
    opendrip::BlockHighlightScan scan;
    for (char command; std::cin >> command;) {
        if (command == 'R') {
            scan.clear();
            continue;
        }
        World world;
        opendrip::BlockHighlightScanSettings settings;
        std::array<double, 3> player{};
        std::int32_t min_y{};
        if (command != 'T' || !(std::cin >> settings.version_selection >> settings.chunk_span >> settings.mode >>
                                settings.validate >> player[0] >> player[1] >> player[2] >> min_y >>
                                world.record_count >> world.first_position)) {
            return 1;
        }
        scan.tick(player, min_y, settings, {&world, scan_chunk, validate_range});
        write_trace(world, scan);
    }
    return std::cin.eof() ? 0 : 1;
}
