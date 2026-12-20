#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace opendrip {

struct FireballWarningCamera;
struct TrajectoryPath;

struct TrajectoryRenderSettings {
    bool show_line = true;
    bool show_block = true;
    bool show_entity = true;
    bool solid_marker = true;
    bool use_gl_line = true;
    std::array<float, 3> line_rgb{1.0f, 1.0f, 1.0f};
    std::array<float, 3> marker_rgb{1.0f, 0.0f, 0.0f};
    float line_alpha = 1.0f;
    std::size_t first_point = 0;
    bool world_projectile = false;
    std::optional<std::array<float, 3>> distant_rgb = std::nullopt;
    std::optional<std::array<float, 3>> entity_rgb = std::nullopt;
    // Local extension: overrides the fixed solid-box marker colors.
    std::optional<std::array<float, 3>> solid_rgb = std::nullopt;
    std::optional<std::array<double, 3>> line_camera_position = std::nullopt;
    float distance_scale = -1.0f;
};

class TrajectoryGl {
public:
    TrajectoryGl();
    ~TrajectoryGl();

    static void begin_world_draw();
    // The live framebuffer and viewport must be current. The line shader reads the cached viewport size.
    // A held cache can be nonempty even when its replay produces zero draw points.
    bool draw(const TrajectoryPath& path, const FireballWarningCamera& camera,
              const TrajectoryRenderSettings& settings, const std::array<float, 2>& viewport_size,
              bool legacy, uint64_t frame_millis, bool held_cache_nonempty = false);
    // GL resources can only be deleted on the WGL context that created them.
    bool stop();

private:
    struct Resources;
    std::unique_ptr<Resources> resources_;
};

}
