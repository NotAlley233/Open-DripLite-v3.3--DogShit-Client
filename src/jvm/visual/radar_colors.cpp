#include "radar_colors.hpp"

#include "../utility/anti_bot.hpp"
#include "../jni_objects.hpp"
#include "../world_entities.hpp"
#include "../../modules/utility/anti_bot.hpp"

#include <string_view>

namespace opendrip {

namespace {

using Color = std::array<float, 3>;
constexpr Color white{1.0f, 1.0f, 1.0f};
constexpr std::array<Color, 16> legacy_palette{{
    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.66f},   {0.0f, 0.66f, 0.0f},   {0.0f, 0.66f, 0.66f},
    {0.66f, 0.0f, 0.0f},  {0.66f, 0.0f, 0.66f},  {1.0f, 0.66f, 0.0f},   {0.66f, 0.66f, 0.66f},
    {0.33f, 0.33f, 0.33f}, {0.33f, 0.33f, 1.0f}, {0.33f, 1.0f, 0.33f},  {0.33f, 1.0f, 1.0f},
    {0.95f, 0.31f, 0.31f}, {1.0f, 0.33f, 1.0f},  {1.0f, 1.0f, 0.33f},   white,
}};

jmethodID method(JNIEnv* env, jclass owner, const char* name, const char* signature) {
    return checked_jni(env, host_get_method_id(env, owner, name, signature));
}

std::optional<jobject> read_object(JNIEnv* env, jobject object, jmethodID accessor) {
    if (!object || !accessor) {
        return std::optional<jobject>{nullptr};
    }
    const auto result = env->CallObjectMethod(object, accessor);
    return clear_jni_error(env) ? std::nullopt : std::optional<jobject>{result};
}

std::optional<jobject> read_prefix(JNIEnv* env, jobject team, jfieldID field, jmethodID text) {
    const auto prefix = env->GetObjectField(team, field);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    return text ? read_object(env, prefix, text) : std::optional<jobject>{prefix};
}

class UtfChars {
public:
    UtfChars(JNIEnv* env, jobject string) : env_(env), string_(static_cast<jstring>(string)),
                                            chars_(env->GetStringUTFChars(string_, nullptr)) {}

    ~UtfChars() {
        if (chars_) {
            env_->ReleaseStringUTFChars(string_, chars_);
        }
    }

    UtfChars(const UtfChars&) = delete;
    UtfChars& operator=(const UtfChars&) = delete;
    const char* data() const { return chars_; }

private:
    JNIEnv* env_;
    jstring string_;
    const char* chars_;
};

Color legacy_color(std::string_view display, std::string_view name) {
    const auto name_at = display.find(name);
    if (name_at == std::string_view::npos) {
        return white;
    }
    // The image searches the trailing byte of the section sign in JNI modified UTF-8.
    const auto marker = display.rfind('\xa7', name_at);
    if (marker == std::string_view::npos || marker == 0 || marker + 1 == display.size()) {
        return white;
    }
    const auto index = std::string_view("0123456789abcdef").find(display[marker + 1]);
    return index == std::string_view::npos ? white : legacy_palette[index];
}

Color unpack_color(jint color) {
    const auto rgb = static_cast<unsigned int>(color);
    return {static_cast<float>((rgb >> 16) & 0xff) / 255.0f,
            static_cast<float>((rgb >> 8) & 0xff) / 255.0f,
            static_cast<float>(rgb & 0xff) / 255.0f};
}

}

bool HudRadarColors::bind_colors(JNIEnv* env, const JniClassLookup& lookup, jclass entity_type) {
    const auto component = lookup.find(legacy_ ? "eu" : "wp");
    if (!component) {
        return false;
    }
    display_ = method(env, entity_type, legacy_ ? "f_" : "p_", legacy_ ? "()Leu;" : "()Lwp;");
    text_ = method(env, component, legacy_ ? "d" : "getString", "()Ljava/lang/String;");
    if (!display_ || !text_) {
        return false;
    }
    if (legacy_) {
        return true;
    }
    const auto list = checked_jni(env, host_find_class(env, "java/util/List"));
    if (!list) {
        return false;
    }
    style_ = method(env, component, "a", "()Lxm;");
    if (const auto style = lookup.find("xm")) {
        text_color_ = method(env, style, "a", "()Lxo;");
    }
    if (const auto color = lookup.find("xo")) {
        value_ = method(env, color, "a", "()I");
    }
    siblings_ = method(env, component, "c", "()Ljava/util/List;");
    to_array_ = method(env, list, "toArray", "()[Ljava/lang/Object;");
    return siblings_ && to_array_;
}

bool HudRadarColors::bind(JNIEnv* env, const JniClassLookup& lookup, GameVersion version, jclass entity_type,
                          bool dynamic, bool team_identity, bool team_prefix, bool entity_id, bool needs_name) {
    legacy_ = version == GameVersion::legacy;
    if (dynamic || needs_name) {
        name_ = bind_hud_player_name(env, version, entity_type);
        if (!name_) {
            return false;
        }
    }
    if (dynamic && !bind_colors(env, lookup, entity_type)) {
        return false;
    }
    if (entity_id) {
        id_ = checked_jni(env, host_get_field_id(env, entity_type, legacy_ ? "c" : "p", "I"));
        if (!id_) {
            return false;
        }
    }
    if (team_identity || team_prefix) {
        const auto owner = legacy_ ? lookup.find("wn") : entity_type;
        if (!owner) {
            return false;
        }
        team_ = method(env, owner, legacy_ ? "bO" : "cr", legacy_ ? "()Lauq;" : "()Lfcb;");
        if (!team_) {
            return false;
        }
    }
    if (!team_prefix) {
        return true;
    }
    team_type_ = lookup.find(legacy_ ? "aul" : "fcb");
    const auto string_type = checked_jni(env, host_find_class(env, "java/lang/String"));
    if (!team_type_ || !string_type) {
        return false;
    }
    team_prefix_ = checked_jni(env, host_get_field_id(env, team_type_, legacy_ ? "e" : "g",
                                                    legacy_ ? "Ljava/lang/String;" : "Lwp;"));
    equals_ = method(env, string_type, "equals", "(Ljava/lang/Object;)Z");
    if (!legacy_ && !text_) {
        const auto component = lookup.find("wp");
        if (!component) {
            return false;
        }
        text_ = method(env, component, "getString", "()Ljava/lang/String;");
    }
    return team_prefix_ && equals_ && (legacy_ || text_);
}

std::optional<jint> HudRadarColors::component_color(JNIEnv* env, jobject component, const char* name,
                                                    bool& has_color) const {
    has_color = false;
    const auto text = read_object(env, component, text_);
    if (!text || !*text) {
        return text ? std::optional<jint>{-1} : std::nullopt;
    }
    const UtfChars chars(env, *text);
    if (clear_jni_error(env) || !chars.data()) {
        return std::nullopt;
    }
    if (std::string_view(chars.data()).find(name) == std::string_view::npos) {
        return -1;
    }
    const auto style = read_object(env, component, style_);
    if (!style) {
        return std::nullopt;
    }
    const auto color = read_object(env, *style, text_color_);
    if (!color || !*color) {
        return color ? std::optional<jint>{-1} : std::nullopt;
    }
    const auto value = value_ ? env->CallIntMethod(*color, value_) : 0;
    has_color = true;
    return clear_jni_error(env) ? std::nullopt : std::optional<jint>{value};
}

std::optional<jint> HudRadarColors::modern_color(JNIEnv* env, jobject display, const char* name) const {
    bool has_color;
    const auto root = component_color(env, display, name, has_color);
    if (!root || has_color) {
        return root;
    }
    const auto siblings = read_object(env, display, siblings_);
    if (!siblings) {
        return std::nullopt;
    }
    const auto children = read_object(env, *siblings, to_array_);
    if (!children || !*children) {
        return children ? std::optional<jint>{-1} : std::nullopt;
    }
    const auto array = static_cast<jobjectArray>(*children);
    const auto length = env->GetArrayLength(array);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    for (jsize index = 0; index < length; ++index) {
        LocalFrame child_frame(env, 4);
        if (!child_frame) {
            return std::nullopt;
        }
        const auto child = env->GetObjectArrayElement(array, index);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        const auto child_color = component_color(env, child, name, has_color);
        if (!child_color || *child_color != -1) {
            return child_color;
        }
    }
    return -1;
}

std::optional<std::array<float, 3>> HudRadarColors::color(JNIEnv* env, jobject entity) const {
    LocalFrame refs(env);
    if (!refs) {
        return std::nullopt;
    }
    const auto name = read_object(env, entity, name_);
    const auto display = read_object(env, entity, display_);
    if (!name || !display) {
        return std::nullopt;
    }
    if (!*name || !*display) {
        return white;
    }
    const UtfChars name_chars(env, *name);
    if (clear_jni_error(env) || !name_chars.data()) {
        return std::nullopt;
    }
    if (!legacy_) {
        const auto rgb = modern_color(env, *display, name_chars.data());
        if (!rgb) {
            return std::nullopt;
        }
        return *rgb == -1 ? white : unpack_color(*rgb);
    }
    const auto text = read_object(env, *display, text_);
    if (!text || !*text) {
        return text ? std::optional<Color>{white} : std::nullopt;
    }
    const UtfChars display_chars(env, *text);
    if (clear_jni_error(env) || !display_chars.data()) {
        return std::nullopt;
    }
    return legacy_color(display_chars.data(), name_chars.data());
}

std::optional<bool> HudRadarColors::same_team(JNIEnv* env, jobject player, jobject entity,
                                            bool identity, bool prefix) const {
    if (!identity && !prefix) {
        return false;
    }
    LocalFrame refs(env, 6);
    if (!refs) {
        return std::nullopt;
    }
    const auto local_team = read_object(env, player, team_);
    if (!identity && local_team && !*local_team) {
        return false;
    }
    const auto other_team = read_object(env, entity, team_);
    if (!local_team || !other_team) {
        return std::nullopt;
    }
    if (!*local_team || !*other_team) {
        return false;
    }
    const bool same_object = identity && env->IsSameObject(*other_team, *local_team);
    if (!prefix || !env->IsInstanceOf(*local_team, team_type_) || !env->IsInstanceOf(*other_team, team_type_)) {
        return same_object;
    }
    const auto get_text = legacy_ ? nullptr : text_;
    const auto local_prefix = read_prefix(env, *local_team, team_prefix_, get_text);
    const auto other_prefix = read_prefix(env, *other_team, team_prefix_, get_text);
    if (!local_prefix || !other_prefix) {
        return std::nullopt;
    }
    if (!*local_prefix || !*other_prefix) {
        return same_object;
    }
    const auto same_prefix = env->CallBooleanMethod(*other_prefix, equals_, *local_prefix);
    return clear_jni_error(env) ? std::nullopt : std::optional<bool>{same_object || same_prefix};
}

std::optional<bool> HudRadarColors::same_team(JNIEnv* env, jobject player, world_entities::EntitySample& entity,
                                             bool identity, bool prefix) const {
    return entity.flag(world_entities::EntityFlag::teammate, [&]() -> std::optional<bool> {
        const auto same_object = identity ? same_team(env, player, entity.entity, true, false)
                                          : std::optional<bool>{false};
        if (!same_object || !prefix) {
            return same_object;
        }
        const auto same_prefix = same_team(env, player, entity.entity, false, true);
        return same_prefix ? std::optional(*same_object || *same_prefix) : std::nullopt;
    });
}

std::optional<jint> HudRadarColors::entity_id(JNIEnv* env, jobject entity) const {
    const auto id = env->GetIntField(entity, id_);
    return clear_jni_error(env) ? std::nullopt : std::optional<jint>{id};
}

std::optional<jint> HudRadarColors::entity_id(JNIEnv* env, world_entities::EntitySample& entity) const {
    return entity.id(env, id_);
}

std::optional<RadarMembership> HudRadarColors::memberships(JNIEnv* env, jobject entity, const HudRadarRoster* roster,
                                                          const HudPlayerExclusions* exclusions) const {
    const auto name = read_object(env, entity, name_);
    if (!name) {
        return std::nullopt;
    }
    if (!*name) {
        return RadarMembership{exclusions && exclusions->contains({}), false};
    }
    const UtfChars characters(env, *name);
    if (clear_jni_error(env) || !characters.data()) {
        return std::nullopt;
    }
    const std::string_view bytes(characters.data());
    const bool excluded = exclusions && exclusions->contains(bytes);
    return RadarMembership{excluded, !excluded && roster && roster->contains(bytes)};
}

std::optional<bool> HudRadarColors::roster_member(JNIEnv* env, world_entities::EntitySample& entity,
                                                 const HudRadarRoster& roster) const {
    const std::string* name = nullptr;
    const bool available = entity.profile_name(env, name_, name);
    return available ? std::optional(name && roster.contains(*name)) : std::nullopt;
}

std::optional<bool> HudRadarColors::classified(JNIEnv* env, world_entities::EntitySample& entity,
                                              const HudPlayerExclusions& exclusions) const {
    if (exclusions.empty()) {
        return false;
    }
    const auto key = entity.classification_key([&]() -> std::optional<std::uint64_t> {
        const auto object = read_object(env, entity.entity, name_);
        if (!object) {
            return std::nullopt;
        }
        if (!*object) {
            return 0;
        }
        const UtfChars bytes(env, *object);
        return clear_jni_error(env) || !bytes.data() ? std::nullopt : std::optional(player_exclusion_key(bytes.data()));
    });
    return key ? std::optional(exclusions.contains_key(*key)) : std::nullopt;
}

}
