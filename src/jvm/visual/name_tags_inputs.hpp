#pragma once

#include <jni.h>

#include <string>

namespace opendrip {

enum class GameVersion;
class JniClassLookup;
namespace world_entities { class EntitySample; }

struct PlayerTagInputs {
    std::string name;
    std::string display_name;
    float height = 0.0f;
    bool scoreboard = false;
};

// Bind and use within the same enclosing JNI local frame.
class PlayerTagReader {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, GameVersion version);
    bool read(JNIEnv* env, const JniClassLookup& lookup, world_entities::EntitySample& sample,
              float height, PlayerTagInputs& output) const;

private:
    bool read_display(JNIEnv* env, jobject display, std::string& text, unsigned& color) const;

    bool legacy_ = false;
    jclass player_type_ = nullptr;
    jmethodID profile_name_ = nullptr;
    jmethodID display_name_ = nullptr;
    jmethodID component_text_ = nullptr;
    jmethodID siblings_ = nullptr;
    jmethodID to_array_ = nullptr;
    jmethodID style_ = nullptr;
    jmethodID text_color_ = nullptr;
    jmethodID color_value_ = nullptr;
};

}
