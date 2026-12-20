#include "../host_names.hpp"
#include "name_tags_inputs.hpp"

#include "../world_entities.hpp"

#include <algorithm>
#include <utility>

namespace opendrip {

namespace {

using world_entities::get_method;

constexpr std::size_t modern_display_limit = 511;
constexpr unsigned white = 0xffffff;

bool append_string(JNIEnv* env, jstring string, std::string& text, std::size_t limit = std::string::npos) {
    const auto size = env->GetStringUTFLength(string);
    if (clear_jni_error(env) || size < 0) {
        return false;
    }
    const auto start = text.size();
    const auto count = std::min(static_cast<std::size_t>(size), limit - start);
    if (!count) {
        return true;
    }
    text.resize(start + count);
    const auto chars = checked_jni(env, env->GetStringUTFChars(string, nullptr));
    if (!chars) {
        return false;
    }
    std::copy_n(chars, count, text.data() + start);
    env->ReleaseStringUTFChars(string, chars);
    return true;
}

void append_color(std::string& text, unsigned color) {
    constexpr char digits[] = "0123456789ABCDEF";
    char token[] = "{000000}";
    if (text.size() + sizeof(token) - 1 <= modern_display_limit) {
        for (unsigned index = 0; index < 6; ++index) {
            token[6 - index] = digits[(color >> (index * 4)) & 0xf];
        }
        text.append(token);
    }
}

}

bool PlayerTagReader::bind(JNIEnv* env, const JniClassLookup& lookup, GameVersion version) {
    if (!env || env->ExceptionCheck()) {
        return false;
    }
    const bool legacy = version == GameVersion::legacy;
    const auto player = lookup.find(legacy ? "wn" : "coy");
    const auto component = lookup.find(legacy ? "eu" : "wp");
    if (!player || !component) {
        return false;
    }

    PlayerTagReader next;
    next.legacy_ = legacy;
    next.player_type_ = player;
    next.profile_name_ = get_method(env, player, legacy ? "e_" : "cI", "()Ljava/lang/String;");
    next.display_name_ = get_method(env, player, legacy ? "f_" : "p_", legacy ? "()Leu;" : "()Lwp;");
    next.component_text_ = get_method(env, component, legacy ? "d" : "getString", "()Ljava/lang/String;");
    if (!next.profile_name_ || !next.display_name_ || !next.component_text_) {
        return false;
    }
    if (!legacy) {
        const auto list = checked_jni(env, host_find_class(env, "java/util/List"));
        if (!list) {
            return false;
        }
        next.siblings_ = get_method(env, component, "c", "()Ljava/util/List;");
        next.to_array_ = get_method(env, list, "toArray", "()[Ljava/lang/Object;");
        if (!next.siblings_ || !next.to_array_) {
            return false;
        }
        next.style_ = get_method(env, component, "a", "()Lxm;");
        if (const auto style = lookup.find("xm")) {
            next.text_color_ = get_method(env, style, "a", "()Lxo;");
        }
        if (const auto color = lookup.find("xo")) {
            next.color_value_ = get_method(env, color, "a", "()I");
        }
    }

    *this = next;
    return true;
}

bool PlayerTagReader::read_display(JNIEnv* env, jobject display, std::string& text, unsigned& color) const {
    const LocalFrame refs(env, 8);
    if (!refs) {
        return false;
    }
    const auto string = static_cast<jstring>(env->CallObjectMethod(display, component_text_));
    if (clear_jni_error(env)) {
        return false;
    }
    const auto children = env->CallObjectMethod(display, siblings_);
    if (clear_jni_error(env)) {
        return false;
    }
    const auto array = children ? static_cast<jobjectArray>(env->CallObjectMethod(children, to_array_)) : nullptr;
    if (clear_jni_error(env)) {
        return false;
    }
    const auto count = array ? env->GetArrayLength(array) : 0;
    if (clear_jni_error(env)) {
        return false;
    }
    if (count > 0) {
        for (jsize index = 0; index < count && text.size() < modern_display_limit; ++index) {
            const auto child = env->GetObjectArrayElement(array, index);
            if (clear_jni_error(env)) {
                return false;
            }
            if (child) {
                const bool read = read_display(env, child, text, color);
                env->DeleteLocalRef(child);
                if (!read) {
                    return false;
                }
            }
        }
        return true;
    }
    if (!string) {
        return true;
    }
    const auto style = style_ ? env->CallObjectMethod(display, style_) : nullptr;
    if (clear_jni_error(env)) {
        return false;
    }
    const auto color_object = style && text_color_ ? env->CallObjectMethod(style, text_color_) : nullptr;
    if (clear_jni_error(env)) {
        return false;
    }
    if (color_object) {
        const auto rgb = color_value_ ? static_cast<unsigned>(env->CallIntMethod(color_object, color_value_)) : 0U;
        if (clear_jni_error(env)) {
            return false;
        }
        if (rgb != color) {
            append_color(text, rgb);
            color = rgb;
        }
    }
    return append_string(env, string, text, modern_display_limit);
}

bool PlayerTagReader::read(JNIEnv* env, const JniClassLookup& lookup, world_entities::EntitySample& sample,
                           float height, PlayerTagInputs& output) const {
    const auto entity = sample.entity;
    if (!env || !entity || !profile_name_ || env->ExceptionCheck()) {
        return false;
    }
    const LocalFrame refs(env, 8);
    if (!refs) {
        return false;
    }
    PlayerTagInputs next;
    next.height = height;
    const std::string* name = nullptr;
    if (!sample.profile_name(env, profile_name_, name) || !name) {
        return false;
    }
    next.name = *name;
    const auto display = env->CallObjectMethod(entity, display_name_);
    if (clear_jni_error(env)) {
        return false;
    }
    if (legacy_) {
        const auto text = display ? static_cast<jstring>(env->CallObjectMethod(display, component_text_)) : nullptr;
        if (clear_jni_error(env) || (text && !append_string(env, text, next.display_name))) {
            return false;
        }
        if (!text) {
            next.display_name = next.name;
        }
    } else if (display) {
        unsigned color = white;
        if (!read_display(env, display, next.display_name, color)) {
            return false;
        }
    }

    const auto scoreboard = sample.below_name_score(env, lookup, player_type_, legacy_);
    if (!scoreboard) {
        return false;
    }
    next.scoreboard = *scoreboard;
    output = std::move(next);
    return true;
}

}
