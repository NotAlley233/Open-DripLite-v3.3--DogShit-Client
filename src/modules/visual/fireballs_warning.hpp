#pragma once

#include <opendrip/jvm.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace opendrip {

using FireballWarningPosition = std::array<double, 3>;
using FireballWarningMatrix = std::array<double, 16>;

struct FireballWarningEntity {
    FireballWarningPosition position, previous, velocity, bounds_min, bounds_max;
};

struct FireballWarningCamera {
    FireballWarningPosition position;
    FireballWarningMatrix model_view, projection;
    float partial;
    bool has_projection = true;
    float eye_height = 0.0f;
};

struct FireballWarning {
    OpenDripJvmHudFireballWarningV1 settings{};
    std::string label;
    std::vector<FireballWarningEntity> entities;
    std::optional<FireballWarningCamera> camera;
    bool has_view = false;
};

struct FireballWarningArrow {
    float x, y;
    float width, height;
    float rotation;
    float red, green, blue, alpha;
};

struct FireballWarningLayout {
    std::vector<FireballWarningArrow> arrows;
    bool active = false;
    float pulse = 0.0f;
};

bool fireball_approaching(const FireballWarningEntity& entity, const FireballWarningCamera& camera);
FireballWarningLayout layout_fireball_warning(const FireballWarning& warning, float viewport_width,
                                             float viewport_height, uint64_t now_ms);

}
