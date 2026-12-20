#include "../host_names.hpp"
#include "anti_bot.hpp"

#include "../../modules/utility/anti_bot.hpp"
#include "../world_entities.hpp"

#include <array>
#include <memory>
#include <optional>
#include <string>

namespace opendrip {

namespace {

using namespace world_entities;

struct ExclusionProfile {
    const char* player_type;
    const char* id;
    const char* pitch;
    const char* grounded;
    const char* invisible;
    const char* invisible_descriptor;
    const char* uuid;
    const char* connection;
    const char* connection_descriptor;
    const char* roster;
    const char* entry_type;
};

constexpr ExclusionProfile legacy_profile{
    "wn", "c", "z", "C", "f", "(Lwn;)Z", "aK", "u", "()Lbcy;", "d", "bdc"};
constexpr ExclusionProfile modern_profile{
    "coy", "p", "aB", "aD", "d", "(Lcoy;)Z", "cG", "L", "()Lggb;", "m", "ggm"};

class OnlinePlayerRoster {
public:
    explicit OnlinePlayerRoster(JNIEnv* env) : env_(env) {}
    ~OnlinePlayerRoster() {
        if (ids_) {
            env_->DeleteGlobalRef(ids_);
        }
    }
    OnlinePlayerRoster(const OnlinePlayerRoster&) = delete;
    OnlinePlayerRoster& operator=(const OnlinePlayerRoster&) = delete;

    bool has_entries() const { return ids_ != nullptr; }

    bool load(const JniClassLookup& lookup, jclass client_type, jobject client, const ExclusionProfile& profile) {
        auto* env = env_;
        const LocalFrame frame(env, 16);
        if (!frame) {
            return false;
        }
        const auto connection = get_method(env, client_type, profile.connection, profile.connection_descriptor);
        if (!connection) {
            return false;
        }
        const auto listener = env->CallObjectMethod(client, connection);
        if (clear_jni_error(env)) {
            return false;
        }
        if (!listener) {
            return true;
        }

        const auto listener_type = checked_jni(env, env->GetObjectClass(listener));
        const auto collection_type = checked_jni(env, host_find_class(env, "java/util/Collection"));
        if (!listener_type || !collection_type) {
            return false;
        }
        const auto roster = get_method(env, listener_type, profile.roster, "()Ljava/util/Collection;");
        const auto to_array = get_method(env, collection_type, "toArray", "()[Ljava/lang/Object;");
        if (!roster || !to_array) {
            return false;
        }
        const auto infos = env->CallObjectMethod(listener, roster);
        if (clear_jni_error(env)) {
            return false;
        }
        if (!infos) {
            return true;
        }
        const auto entries = static_cast<jobjectArray>(env->CallObjectMethod(infos, to_array));
        if (clear_jni_error(env)) {
            return false;
        }
        if (!entries) {
            return true;
        }
        const auto count = env->GetArrayLength(entries);
        if (clear_jni_error(env)) {
            return false;
        }
        if (count == 0) {
            return true;
        }

        const auto entry_type = lookup.find(profile.entry_type);
        const auto game_profile_type = lookup.find("com.mojang.authlib.GameProfile");
        const auto uuid_type = checked_jni(env, host_find_class(env, "java/util/UUID"));
        if (!entry_type || !game_profile_type || !uuid_type) {
            return false;
        }
        const auto game_profile = get_field(env, entry_type, "a", "Lcom/mojang/authlib/GameProfile;");
        const auto id = get_field(env, game_profile_type, "id", "Ljava/util/UUID;");
        equals_ = get_method(env, uuid_type, "equals", "(Ljava/lang/Object;)Z");
        if (!game_profile || !id || !equals_) {
            return false;
        }
        const auto ids = checked_jni(env, env->NewObjectArray(count, uuid_type, nullptr));
        if (!ids) {
            return false;
        }
        for (jsize index = 0; index < count; ++index) {
            const LocalFrame frame(env, 3);
            if (!frame) {
                return false;
            }
            const auto entry = env->GetObjectArrayElement(entries, index);
            if (clear_jni_error(env)) {
                return false;
            }
            if (!entry) {
                continue;
            }
            if (!env->IsInstanceOf(entry, entry_type)) {
                return false;
            }
            const auto info = env->GetObjectField(entry, game_profile);
            if (clear_jni_error(env)) {
                return false;
            }
            if (!info) {
                continue;
            }
            const auto uuid = env->GetObjectField(info, id);
            if (clear_jni_error(env)) {
                return false;
            }
            if (uuid) {
                env->SetObjectArrayElement(ids, index, uuid);
                if (clear_jni_error(env)) {
                    return false;
                }
            }
        }
        // EntityTraversal releases its local references after visiting each player.
        ids_ = static_cast<jobjectArray>(checked_jni(env, env->NewGlobalRef(ids)));
        size_ = count;
        return ids_ != nullptr;
    }

    std::optional<bool> contains(jobject uuid) const {
        if (!ids_ || !uuid) {
            return false;
        }
        auto* env = env_;
        for (jsize index = 0; index < size_; ++index) {
            const auto id = env->GetObjectArrayElement(ids_, index);
            if (clear_jni_error(env)) {
                return std::nullopt;
            }
            const bool equal = env->CallBooleanMethod(uuid, equals_, id);
            const bool failed = clear_jni_error(env);
            env->DeleteLocalRef(id);
            if (failed) {
                return std::nullopt;
            }
            if (equal) {
                return true;
            }
        }
        return false;
    }

private:
    JNIEnv* env_;
    jobjectArray ids_ = nullptr;
    jsize size_ = 0;
    jmethodID equals_ = nullptr;
};

std::optional<bool> read_movement(JNIEnv* env, EntitySample& entity, const Coordinates& coordinates) {
    std::array<double, 3> current, previous;
    if (!entity.current(env, coordinates, current) || !entity.previous(env, coordinates, previous)) {
        return std::nullopt;
    }
    const double dx = current[0] - previous[0];
    const double dy = current[1] - previous[1];
    const double dz = current[2] - previous[2];
    return dy * dy + dx * dx + dz * dz != 0.0;
}

std::optional<std::string> read_name(JNIEnv* env, jobject entity, jmethodID accessor) {
    const LocalFrame frame(env, 1);
    if (!frame) {
        return std::nullopt;
    }
    const auto name = static_cast<jstring>(env->CallObjectMethod(entity, accessor));
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!name) {
        return std::string{};
    }
    const auto release = [env, name](const char* chars) { env->ReleaseStringUTFChars(name, chars); };
    const std::unique_ptr<const char, decltype(release)> chars(env->GetStringUTFChars(name, nullptr), release);
    if (clear_jni_error(env) || !chars) {
        return std::nullopt;
    }
    return std::string(chars.get());
}

bool collect(JNIEnv* env, GameVersion version, jclass client_type, jobject client, WorldEntityFrame& entities, jobject player,
             const PlayerExclusionRules& rules, HudPlayerExclusions& exclusions) {
    const auto& profile = version == GameVersion::legacy ? legacy_profile : modern_profile;
    const auto& entity = entity_profile(version);
    const JniClassLookup lookup(env, client_type);
    const auto entity_type = lookup.find(entity.entity_type);
    const auto player_type = lookup.find(profile.player_type);
    if (!entity_type || !player_type || !env->IsInstanceOf(player, player_type)) {
        return false;
    }
    const auto name_accessor = bind_hud_player_name(env, version, entity_type);
    const auto id = get_field(env, entity_type, profile.id, "I");
    const auto pitch = get_field(env, entity_type, profile.pitch, "F");
    const auto grounded = rules.require_grounded ? get_field(env, entity_type, profile.grounded, "Z") : nullptr;
    const auto invisible = rules.require_visible
        ? get_method(env, entity_type, profile.invisible, profile.invisible_descriptor) : nullptr;
    const auto uuid = rules.require_roster ? get_method(env, entity_type, profile.uuid, "()Ljava/util/UUID;") : nullptr;
    Coordinates coordinates;
    if (!name_accessor || !id || !pitch || (rules.require_grounded && !grounded) ||
        (rules.require_visible && !invisible) || (rules.require_roster && !uuid) ||
        (rules.require_movement && !coordinates.bind(env, lookup, entity_type, entity))) {
        return false;
    }
    OnlinePlayerRoster roster(env);
    struct Queries {
        JNIEnv* env;
        jobject player;
        EntitySample* candidate = nullptr;
        jfieldID pitch, id, grounded;
        jmethodID invisible, uuid;
        const Coordinates& coordinates;
        OnlinePlayerRoster& roster;
        const JniClassLookup& lookup;
        jclass client_type;
        jobject client;
        const ExclusionProfile& profile;
    } state{env, player, nullptr, pitch, id, grounded, invisible, uuid, coordinates, roster, lookup, client_type,
            client, profile};
    const PlayerExclusionQueries queries{
        &state,
        [](void* context) -> std::optional<float> {
            const auto& input = *static_cast<Queries*>(context);
            const auto value = input.env->GetFloatField(input.candidate->entity, input.pitch);
            return clear_jni_error(input.env) ? std::nullopt : std::optional<float>(value);
        },
        [](void* context) -> std::optional<std::int32_t> {
            const auto& input = *static_cast<Queries*>(context);
            return input.candidate->id(input.env, input.id);
        },
        [](void* context, PlayerExclusionCheck check) -> std::optional<bool> {
            const auto& input = *static_cast<Queries*>(context);
            switch (check) {
                case PlayerExclusionCheck::grounded: {
                    const bool grounded = input.env->GetBooleanField(input.candidate->entity, input.grounded);
                    return clear_jni_error(input.env) ? std::nullopt : std::optional<bool>(grounded);
                }
                case PlayerExclusionCheck::visible: {
                    const bool invisible = input.env->CallBooleanMethod(input.candidate->entity, input.invisible,
                                                                         input.player);
                    return clear_jni_error(input.env) ? std::nullopt : std::optional<bool>(!invisible);
                }
                case PlayerExclusionCheck::movement:
                    return read_movement(input.env, *input.candidate, input.coordinates);
                case PlayerExclusionCheck::roster: {
                    const auto uuid = input.env->CallObjectMethod(input.candidate->entity, input.uuid);
                    if (clear_jni_error(input.env) || (!input.roster.has_entries() &&
                        !input.roster.load(input.lookup, input.client_type, input.client, input.profile))) {
                        return std::nullopt;
                    }
                    return input.roster.contains(uuid);
                }
            }
            return std::nullopt;
        },
    };
    return entities.visit(env, [&](EntitySample& candidate) {
        if (env->IsSameObject(candidate.entity, player)) {
            return true;
        }
        const auto name = read_name(env, candidate.entity, name_accessor);
        state.candidate = &candidate;
        return name && exclusions.observe(rules, *name, queries);
    }, EntityGroup::players);
}

}

jmethodID bind_hud_player_name(JNIEnv* env, GameVersion version, jclass entity_type) {
    return get_method(env, entity_type, version == GameVersion::legacy ? "e_" : "cI", "()Ljava/lang/String;");
}

void sample_hud_player_exclusions(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                                  WorldEntityFrame& entities, jobject player, const PlayerExclusionRules& rules,
                                  HudPlayerExclusions& exclusions) {
    exclusions.clear_frame();
    const LocalFrame frame(env, 32);
    if (!frame || !collect(env, version, client_type, client, entities, player, rules, exclusions)) {
        exclusions.clear_frame();
    }
}

}
