#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace opendrip {

inline std::vector<std::uint8_t> world_glyph_distance_field(
    const std::vector<std::uint8_t>& coverage, int width, int height) {
    if (width <= 0 || height <= 0) {
        return {};
    }
    const auto stride = static_cast<std::size_t>(width);
    const auto line_count = static_cast<std::size_t>(height);
    if (line_count > coverage.size() / stride || stride * line_count != coverage.size()) {
        return {};
    }

    const auto inside = [](std::uint8_t sample) { return sample >= 128; };
    const bool first_inside = inside(coverage.front());
    if (std::all_of(coverage.begin(), coverage.end(), [&](std::uint8_t sample) {
            return inside(sample) == first_inside;
        })) {
        return std::vector<std::uint8_t>(coverage.size(), first_inside ? 255 : 0);
    }

    // The captured shader decodes one normalized unit as 26 texels. The
    // thresholded contour sits half a texel from adjacent opposite samples.
    constexpr int center_limit = 14;
    constexpr int squared_limit = center_limit * center_limit;
    static const auto inside_bytes = [] {
        std::array<std::uint8_t, squared_limit + 1> bytes{};
        for (int squared = 1; squared <= squared_limit; ++squared) {
            const double distance = std::sqrt(static_cast<double>(squared)) - 0.5;
            const double normalized = (std::min)(1.0, 0.5 + distance / 26.0);
            bytes[squared] = static_cast<std::uint8_t>(std::lround(normalized * 255.0));
        }
        return bytes;
    }();

    std::vector<std::uint8_t> result(coverage.size());
    std::vector<std::uint8_t> horizontal(coverage.size());
    std::vector<int> sites(line_count);
    std::vector<std::int64_t> starts(line_count);

    for (const bool target_inside : {false, true}) {
        for (int y = 0; y < height; ++y) {
            const auto row = static_cast<std::size_t>(y) * stride;
            int distance = center_limit;
            for (int x = 0; x < width; ++x) {
                const auto index = row + x;
                distance = inside(coverage[index]) == target_inside
                    ? 0 : (std::min)(distance + 1, center_limit);
                horizontal[index] = static_cast<std::uint8_t>(distance * distance);
            }
            distance = center_limit;
            for (int x = width - 1; x >= 0; --x) {
                const auto index = row + x;
                distance = inside(coverage[index]) == target_inside
                    ? 0 : (std::min)(distance + 1, center_limit);
                horizontal[index] = (std::min)(horizontal[index],
                    static_cast<std::uint8_t>(distance * distance));
            }
        }

        // Each candidate row defines a parabola whose offset is its squared
        // horizontal distance. Keep the rows on the lower envelope and the
        // first integer coordinate where each becomes closest.
        for (int x = 0; x < width; ++x) {
            int count = 0;
            for (int y = 0; y < height; ++y) {
                const auto index = static_cast<std::size_t>(y) * stride + x;
                if (horizontal[index] == squared_limit) {
                    continue;
                }
                std::int64_t start = 0;
                while (count > 0) {
                    const int previous = sites[count - 1];
                    const auto previous_index = static_cast<std::size_t>(previous) * stride + x;
                    const std::int64_t delta = y - previous;
                    const auto numerator = delta * (static_cast<std::int64_t>(y) + previous)
                        + horizontal[index] - horizontal[previous_index];
                    const auto denominator = 2 * delta;
                    start = numerator / denominator + (numerator % denominator > 0);
                    if (start > starts[count - 1]) {
                        break;
                    }
                    --count;
                }
                sites[count] = y;
                starts[count] = count == 0 ? 0 : start;
                ++count;
            }

            int closest = 0;
            for (int y = 0; y < height; ++y) {
                const auto index = static_cast<std::size_t>(y) * stride + x;
                if (inside(coverage[index]) == target_inside) {
                    continue;
                }
                while (closest + 1 < count && starts[closest + 1] <= y) {
                    ++closest;
                }
                int squared = squared_limit;
                if (count > 0) {
                    const int nearest = sites[closest];
                    const int delta = y - nearest;
                    if (delta > -center_limit && delta < center_limit) {
                        const auto nearest_index = static_cast<std::size_t>(nearest) * stride + x;
                        squared = (std::min)(squared_limit, delta * delta + horizontal[nearest_index]);
                    }
                }
                const auto encoded = inside_bytes[squared];
                result[index] = target_inside ? static_cast<std::uint8_t>(255 - encoded) : encoded;
            }
        }
    }
    return result;
}

} // namespace opendrip
