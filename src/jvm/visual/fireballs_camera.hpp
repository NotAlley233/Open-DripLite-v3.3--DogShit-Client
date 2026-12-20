#pragma once

#include "../../modules/visual/fireballs_warning.hpp"

namespace opendrip {

enum class GameVersion;

namespace world_entities {
class EntitySample;
}

struct WorldViewMatrices {
    FireballWarningMatrix model_view, projection;
};

struct WorldViewEndpoints {
    FireballWarningPosition current, previous;
};

struct WorldEyeHistory {
    float current = 0.0f;
    float previous = -1.0f;

    bool initialized() const noexcept { return previous != -1.0f; }
};

struct WorldViewHistory {
    FireballWarningPosition current, previous;
    std::optional<std::array<float, 2>> yaw_pitch;
    float eye_height = 0.0f;
    float previous_eye_height = 0.0f;
    int perspective = 0;
};

std::optional<int> read_world_camera_mode(JNIEnv* env, GameVersion version, jobject options);
std::optional<float> read_render_partial_tick(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                                              std::optional<float> missing_timer = std::nullopt);
std::optional<WorldViewEndpoints> read_world_view_endpoints(JNIEnv* env, GameVersion version, jobject camera);
std::optional<float> read_entity_eye_height(JNIEnv* env, GameVersion version, jobject entity);
std::optional<float> read_world_eye_height(JNIEnv* env, jobject camera, float partial, const WorldEyeHistory& eye,
                                           std::optional<float>& fallback_eye, WorldViewHistory* history = nullptr);
bool capture_fireball_warning_projection(JNIEnv* env, jclass client_type, FireballWarningMatrix& projection);

std::optional<FireballWarningCamera> read_fireball_warning_camera(
    JNIEnv* env, GameVersion version, jclass client_type, jobject client, world_entities::EntitySample& camera,
    jobject options,
    const FireballWarningMatrix* modern_projection, const WorldViewEndpoints& endpoints, const WorldEyeHistory& eye,
    std::optional<float>& fallback_eye, WorldViewHistory* history);
std::optional<FireballWarningCamera> read_fireball_warning_draw_camera(
    JNIEnv* env, GameVersion version, float partial, jobject camera,
    const WorldViewMatrices* matrices, const WorldViewEndpoints& endpoints, const WorldEyeHistory& eye,
    std::optional<float>& fallback_eye);

}
