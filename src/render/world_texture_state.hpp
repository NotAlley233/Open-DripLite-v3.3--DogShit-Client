#pragma once

#include <array>
#include <cstdint>

namespace opendrip {

struct WorldTextureState {
    std::array<std::int32_t, 8> enabled{};
    std::array<std::int32_t, 8> names{};
    std::int32_t active_unit = 0;
};

struct GlTextureCache {
    void* context;
    WorldTextureState (*read)(void* context);
    void (*write)(void* context, const WorldTextureState& textures);
};

}
