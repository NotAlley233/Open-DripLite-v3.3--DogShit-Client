#include "chat_panel_cursor.hpp"

#include "../jni_objects.hpp"
#include "../minecraft.hpp"

namespace opendrip {

namespace {

struct CursorProfile {
    const char* field;
    const char* descriptor;
    const char* capture;
    const char* release;
};

constexpr CursorProfile legacy{"u", "Lavf;", "a", "b"};
constexpr CursorProfile modern{"o", "Lfll;", "i", "j"};

}

bool set_panel_cursor(JNIEnv* env, jobject client, GameVersion version, bool capture) {
    if (!env || !client || env->ExceptionCheck()) {
        return false;
    }
    const LocalFrame locals(env, 3);
    if (!locals) {
        return false;
    }
    const auto& profile = version == GameVersion::legacy ? legacy : modern;
    const auto client_type = checked_jni(env, env->GetObjectClass(client));
    if (!client_type) {
        return false;
    }
    const auto mouse_field = checked_jni(env, host_get_field_id(env, client_type, profile.field, profile.descriptor));
    if (!mouse_field) {
        return false;
    }
    const auto mouse = checked_jni(env, env->GetObjectField(client, mouse_field));
    if (!mouse) {
        return false;
    }
    const auto mouse_type = checked_jni(env, env->GetObjectClass(mouse));
    if (!mouse_type) {
        return false;
    }
    const auto method_name = capture ? profile.capture : profile.release;
    const auto method = checked_jni(env, host_get_method_id(env, mouse_type, method_name, "()V"));
    if (!method) {
        return false;
    }
    env->CallVoidMethod(mouse, method);
    return !clear_jni_error(env);
}

}
