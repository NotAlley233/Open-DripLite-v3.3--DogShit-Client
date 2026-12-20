#pragma once

#include <jni.h>

#include <array>
#include <optional>
#include <string_view>
#include <vector>

namespace opendrip {

struct FireballWarningCamera;
struct PlayerTagCpuPose;
struct PlayerTagLine;

struct PlayerTagLegacyDrawState {
    bool cull_enabled;
    bool cull_back;
    bool premultiplied;
};

// Bind and use within the same enclosing JNI local frame.
class PlayerTagLegacyFont {
public:
    bool bind(JNIEnv* env, jclass client_type, jobject font);
    std::optional<int> measure(JNIEnv* env, std::string_view text) const;
    bool draw(JNIEnv* env, const FireballWarningCamera& camera, const PlayerTagCpuPose& pose,
              const std::vector<PlayerTagLine>& lines, PlayerTagLegacyDrawState state) const;

private:
    jobject font_ = nullptr;
    jmethodID measure_ = nullptr;
    jmethodID draw_ = nullptr;

    jclass state_ = nullptr;
    jobject alpha_ = nullptr;
    jobject texture_ = nullptr;
    jobject texture_enable_ = nullptr;
    jobject color_ = nullptr;
    jfieldID active_texture_ = nullptr;
    jfieldID enabled_ = nullptr;
    jfieldID binding_ = nullptr;
    std::array<jfieldID, 4> rgba_{};
};

}
