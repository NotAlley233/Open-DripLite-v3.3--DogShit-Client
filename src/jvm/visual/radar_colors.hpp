#pragma once

#include <jni.h>

#include <array>
#include <optional>

namespace opendrip {

enum class GameVersion;
class JniClassLookup;
class HudPlayerExclusions;
class HudRadarRoster;
namespace world_entities { class EntitySample; }

struct RadarMembership {
    bool excluded;
    bool listed;
};

class HudRadarColors {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, GameVersion version, jclass entity_type,
              bool dynamic, bool team_identity, bool team_prefix, bool entity_id, bool needs_name);
    std::optional<std::array<float, 3>> color(JNIEnv* env, jobject entity) const;
    std::optional<bool> same_team(JNIEnv* env, jobject player, jobject entity, bool identity, bool prefix) const;
    std::optional<bool> same_team(JNIEnv* env, jobject player, world_entities::EntitySample& entity,
                                  bool identity, bool prefix) const;
    std::optional<jint> entity_id(JNIEnv* env, jobject entity) const;
    std::optional<jint> entity_id(JNIEnv* env, world_entities::EntitySample& entity) const;
    std::optional<RadarMembership> memberships(JNIEnv* env, jobject entity, const HudRadarRoster* roster,
                                               const HudPlayerExclusions* exclusions) const;
    std::optional<bool> roster_member(JNIEnv* env, world_entities::EntitySample& entity,
                                     const HudRadarRoster& roster) const;
    std::optional<bool> classified(JNIEnv* env, world_entities::EntitySample& entity,
                                  const HudPlayerExclusions& exclusions) const;

private:
    bool bind_colors(JNIEnv* env, const JniClassLookup& lookup, jclass entity_type);
    std::optional<jint> component_color(JNIEnv* env, jobject component, const char* name,
                                       bool& has_color) const;
    std::optional<jint> modern_color(JNIEnv* env, jobject display, const char* name) const;

    bool legacy_ = false;
    jmethodID name_ = nullptr;
    jmethodID display_ = nullptr;
    jmethodID text_ = nullptr;
    jmethodID style_ = nullptr;
    jmethodID text_color_ = nullptr;
    jmethodID value_ = nullptr;
    jmethodID siblings_ = nullptr;
    jmethodID to_array_ = nullptr;
    jmethodID team_ = nullptr;
    jclass team_type_ = nullptr;
    jfieldID team_prefix_ = nullptr;
    jmethodID equals_ = nullptr;
    jfieldID id_ = nullptr;
};

}
