#pragma once

#include <jni.h>

#include <limits>
#include <optional>

namespace opendrip {

enum class GameVersion;

class MouseSensitivityCache {
public:
    std::optional<float> read(JNIEnv* env, GameVersion version, jobject settings);
    void reset() noexcept { sensitivity_ = unread; }

private:
    static constexpr float unread = (std::numeric_limits<float>::max)();
    float sensitivity_ = unread;
};

jmethodID bind_entity_turn(JNIEnv* env, GameVersion version, jclass entity);
bool call_entity_turn(JNIEnv* env, GameVersion version, jobject entity, jmethodID turn, float x, float y);

}
