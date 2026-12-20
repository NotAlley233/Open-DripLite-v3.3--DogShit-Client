#include "render/visual/world_glyph_sort.hpp"

#include <cstdint>
#include <iostream>
#include <vector>

namespace {

struct Glyph {
    std::uint32_t style;
    std::uint32_t ordinal;
};

} // namespace

int main() {
    std::ios::sync_with_stdio(false);
    int depth;
    std::uint32_t count;
    while (std::cin >> depth >> count) {
        std::vector<Glyph> glyphs(count);
        for (std::uint32_t index = 0; index < count; ++index) {
            if (!(std::cin >> glyphs[index].style)) {
                return 1;
            }
            glyphs[index].ordinal = index;
        }
        if (depth < 0) {
            opendrip::sort_world_glyphs(glyphs.data(), glyphs.size());
        } else {
            opendrip::world_glyph_sort_detail::sort(glyphs.data(), glyphs.size(), depth, true);
        }
        for (const auto& glyph : glyphs) {
            std::cout << glyph.ordinal << ' ';
        }
        std::cout << '\n';
    }
}
