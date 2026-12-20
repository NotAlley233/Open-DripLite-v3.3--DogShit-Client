#include "block_esp_scan.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace opendrip {
namespace {

std::int32_t chunk_coordinate(double position) {
    const double block = std::floor(position);
    constexpr auto minimum = std::numeric_limits<std::int32_t>::min();
    constexpr auto maximum = std::numeric_limits<std::int32_t>::max();
    if (!(block >= minimum && block <= maximum)) {
        return minimum / 16;
    }
    return static_cast<std::int32_t>(std::floor(block / 16));
}

}

void BlockHighlightScan::tick(const std::array<double, 3>& player, std::int32_t world_min_y,
                              const BlockHighlightScanSettings& settings, const BlockHighlightScanWorld& world) {
    const auto version = settings.version_selection;
    const auto minimum_y = version >= 37 ? world_min_y : 0;
    const bool capped_mode = settings.mode == 1 && version <= 35;
    const bool request_validation = settings.validate || capped_mode;
    if (request_validation && !validation_complete_) {
        validate(version, minimum_y, world);
        return;
    }
    if (!world.scan_chunk) {
        return;
    }

    const auto span = capped_mode ? std::max(settings.chunk_span, 12) : settings.chunk_span;
    const auto adjusted = static_cast<std::int64_t>(span) + (span < 0);
    const auto width = adjusted | 1;
    const auto area = width * width;
    if (area > std::numeric_limits<std::int32_t>::max()) {
        return;
    }

    const auto chunks = static_cast<std::size_t>(area);
    const float chunks_per_step = version < 25 ? 32.0f : 16.0f;
    const auto scan_steps = static_cast<std::size_t>(std::ceil(static_cast<float>(chunks) / chunks_per_step));
    const auto quotient = chunks / scan_steps;
    const auto remainder = chunks % scan_steps;
    const auto count = quotient + (scan_cursor_ < remainder);
    // The original adds the remainder only once the shorter batches begin.
    const auto start = static_cast<std::int64_t>(quotient * scan_cursor_ + (scan_cursor_ >= remainder ? remainder : 0));
    const auto half_span = static_cast<std::int64_t>(std::floor(static_cast<double>(adjusted) / 2));
    const auto origin_x = chunk_coordinate(player[0]) - half_span;
    const auto origin_z = chunk_coordinate(player[2]) - half_span;
    const auto player_section = chunk_coordinate(player[1]);
    const auto base_sections = player_section < 8 ? 6 + 2 * (player_section >= 4) : 16;
    const auto below_zero = static_cast<std::int32_t>(std::abs(static_cast<std::int64_t>(minimum_y)) / 16);
    const auto sections = capped_mode ? 3 : base_sections + below_zero;
    for (std::size_t i = 0; i < count; ++i) {
        const auto index = start + static_cast<std::int64_t>(i);
        world.scan_chunk(world.context, static_cast<std::int32_t>(origin_x + index % width),
                         static_cast<std::int32_t>(origin_z + index / width), sections, minimum_y, pending_);
    }
    if (++scan_cursor_ < scan_steps) {
        return;
    }

    scan_cursor_ = 0;
    published_.swap(pending_);
    pending_.clear();
    if (published_.size() == published_count_) {
        return;
    }
    published_count_ = published_.size();
    validation_mode_ = request_validation;
    if (request_validation) {
        validation_complete_ = false;
        validation_cursor_ = 0;
    } else {
        dirty_ = true;
    }
}

void BlockHighlightScan::validate(std::int32_t version_selection, std::int32_t world_min_y,
                                  const BlockHighlightScanWorld& world) {
    const auto count = published_.size();
    if (count != 0) {
        if (!world.validate_range) {
            return;
        }
        const double records_per_step = version_selection < 25 ? 2048.0 : 1024.0;
        const auto steps = static_cast<std::size_t>(std::ceil(static_cast<double>(count) / records_per_step));
        // Validation reads the frozen scan cursor to distribute the remainder.
        const auto batch = count / steps + (scan_cursor_ < count % steps);
        if (validation_cursor_ < count) {
            world.validate_range(world.context, published_.data() + validation_cursor_,
                                 std::min(batch, count - validation_cursor_), world_min_y);
        }
        validation_cursor_ += batch;
        if (validation_cursor_ < count) {
            return;
        }
    }
    validation_complete_ = true;
    dirty_ = true;
}

void BlockHighlightScan::configuration_changed(bool restart_scan, bool invalidate_count) noexcept {
    if (restart_scan) {
        scan_cursor_ = 0;
        dirty_ = true;
    }
    if (invalidate_count) {
        published_count_ = std::numeric_limits<std::size_t>::max();
    }
}

void BlockHighlightScan::clear() noexcept {
    pending_.clear();
    published_.clear();
    scan_cursor_ = validation_cursor_ = published_count_ = 0;
    validation_complete_ = true;
    validation_mode_ = dirty_ = false;
}

bool BlockHighlightScan::take_dirty() noexcept {
    return std::exchange(dirty_, false);
}

}
