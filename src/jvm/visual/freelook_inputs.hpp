#pragma once

#include <jni.h>

#include <array>
#include <cstdint>
#include <optional>

#include "../../modules/visual/freelook_distance.hpp"

namespace opendrip {

struct LegacyViewOverrideAngles {
    float yaw;
    float pitch;
    float previous_yaw;
    float previous_pitch;
};

struct LegacyViewOverrideFrame {
    LegacyViewOverrideAngles camera;
    float partial;
    int32_t perspective;
};

class LegacyViewOverrideInputs {
public:
    bool bind(JNIEnv* env, jclass client_class, jclass settings_class);
    explicit operator bool() const { return perspective_ != nullptr; }

    std::optional<LegacyViewOverrideFrame> sample(JNIEnv* env, jobject client, jobject settings,
                                                   jobject camera) const;
    std::optional<ViewDistances> sample_distances(JNIEnv* env, jclass client_type, jobject world, jobject camera,
                                                  const LegacyViewOverrideFrame& frame, ViewRotation display,
                                                  float multiplier, bool bypass_display_collision,
                                                  ViewOverrideDistance& distance) const;
    std::optional<LegacyViewOverrideAngles> read_angles(JNIEnv* env, jobject entity) const;
    bool set_perspective(JNIEnv* env, jobject settings, int32_t perspective) const;
    bool set_angles(JNIEnv* env, jobject entity, const LegacyViewOverrideAngles& angles) const;
    bool set_angle(JNIEnv* env, jobject entity, ViewRotationAxis axis, float value) const;
    bool set_renderer_angles(JNIEnv* env, jobject client, ViewRotation angles,
                             std::optional<ViewRotationAxis> axis = std::nullopt) const;
    bool set_terrain_angle(JNIEnv* env, jobject client, ViewRotationAxis axis, float value) const;

private:
    jfieldID timer_ = nullptr;
    jfieldID partial_ = nullptr;
    jfieldID perspective_ = nullptr;
    jfieldID yaw_ = nullptr;
    jfieldID pitch_ = nullptr;
    jfieldID previous_yaw_ = nullptr;
    jfieldID previous_pitch_ = nullptr;
    jfieldID render_manager_ = nullptr;
    jfieldID renderer_yaw_ = nullptr;
    jfieldID renderer_pitch_ = nullptr;
    jfieldID terrain_renderer_ = nullptr;
    jfieldID terrain_yaw_ = nullptr;
    jfieldID terrain_pitch_ = nullptr;
    std::array<jfieldID, 3> position_{};
    std::array<jfieldID, 3> previous_position_{};
    jmethodID eye_height_ = nullptr;
};

}
