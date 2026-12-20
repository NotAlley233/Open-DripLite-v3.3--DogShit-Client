#include "friends_target.hpp"

#include "../world_entities.hpp"

#include <memory>

namespace opendrip {

namespace {

using world_entities::get_field;
using world_entities::get_method;

thread_local CrosshairSampleScope* active_sample = nullptr;

std::optional<int> kind_ordinal(JNIEnv* env, jobject kind) {
    const auto type = kind ? checked_jni(env, env->GetObjectClass(kind)) : nullptr;
    const auto ordinal = type ? get_method(env, type, "ordinal", "()I") : nullptr;
    if (!ordinal) {
        return std::nullopt;
    }
    const auto value = env->CallIntMethod(kind, ordinal);
    return clear_jni_error(env) ? std::nullopt : std::optional<int>(value);
}

jfieldID bind_hit(JNIEnv* env, bool legacy, jclass client_type) {
    return get_field(env, client_type, legacy ? "s" : "w", legacy ? "Lauh;" : "Lfaz;");
}

jobject read_target(JNIEnv* env, bool legacy, const JniClassLookup& lookup, jclass hit_type, jobject hit) {
    if (legacy) {
        const auto entity = get_field(env, hit_type, "d", "Lpk;");
        return entity ? checked_jni(env, env->GetObjectField(hit, entity)) : nullptr;
    }
    const auto entity_hit_type = lookup.find("fay");
    if (!entity_hit_type || !env->IsInstanceOf(hit, entity_hit_type)) {
        return nullptr;
    }
    const auto entity = get_method(env, entity_hit_type, "a", "()Lbum;");
    return entity ? checked_jni(env, env->CallObjectMethod(hit, entity)) : nullptr;
}

}

CrosshairSampleScope::CrosshairSampleScope(JNIEnv* env) : env_(env), previous_(active_sample) {
    active_sample = this;
}

CrosshairSampleScope::~CrosshairSampleScope() {
    reset();
    active_sample = previous_;
}

void CrosshairSampleScope::reset() {
    if (hit_) {
        env_->DeleteGlobalRef(hit_);
        hit_ = nullptr;
    }
    if (client_) {
        env_->DeleteGlobalRef(client_);
        client_ = nullptr;
    }
    kind_.reset();
    block_cell_.reset();
}

void invalidate_crosshair_sample(JNIEnv* env) {
    if (active_sample && active_sample->env_ == env) {
        active_sample->reset();
    }
}

std::optional<jobject> read_crosshair_hit(JNIEnv* env, GameVersion version, jclass client_type,
                                         jobject client, jfieldID field) {
    if (!env || !client || (!client_type && !field) || env->ExceptionCheck()) {
        return std::nullopt;
    }
    auto* sample = active_sample && active_sample->env_ == env ? active_sample : nullptr;
    if (sample && sample->hit_) {
        if (env->IsSameObject(client, sample->client_)) {
            const auto hit = checked_jni(env, env->NewLocalRef(sample->hit_));
            return hit ? std::optional<jobject>{hit} : std::nullopt;
        }
        sample->reset();
    }
    if (!field) {
        field = bind_hit(env, version == GameVersion::legacy, client_type);
        if (!field) {
            return std::nullopt;
        }
    }
    const auto hit = env->GetObjectField(client, field);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (sample && hit) {
        sample->client_ = checked_jni(env, env->NewGlobalRef(client));
        if (sample->client_) {
            sample->hit_ = checked_jni(env, env->NewGlobalRef(hit));
            if (!sample->hit_) {
                sample->reset();
            }
        }
    }
    return hit;
}

std::optional<int> read_crosshair_hit_kind(JNIEnv* env, GameVersion version, jobject hit,
                                          std::optional<int> empty_kind) {
    if (!env || !hit || env->ExceptionCheck()) {
        return std::nullopt;
    }
    auto* sample = active_sample && active_sample->env_ == env && active_sample->hit_ &&
        env->IsSameObject(hit, active_sample->hit_) ? active_sample : nullptr;
    if (sample && sample->kind_) {
        return sample->kind_;
    }
    const LocalFrame refs(env, 3);
    const auto type = refs ? checked_jni(env, env->GetObjectClass(hit)) : nullptr;
    if (!type) {
        return std::nullopt;
    }
    jobject kind;
    if (version == GameVersion::legacy) {
        const auto field = get_field(env, type, "a", "Lauh$a;");
        if (!field) {
            return std::nullopt;
        }
        kind = env->GetObjectField(hit, field);
    } else {
        const auto method = get_method(env, type, "d", "()Lfaz$a;");
        if (!method) {
            return std::nullopt;
        }
        kind = env->CallObjectMethod(hit, method);
    }
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!kind) {
        return empty_kind;
    }
    const auto ordinal = kind_ordinal(env, kind);
    if (sample && ordinal && *ordinal != -1) {
        sample->kind_ = ordinal;
    }
    return ordinal;
}

std::optional<BlockHitCell> read_block_hit_cell(JNIEnv* env, GameVersion version, const JniClassLookup& lookup,
                                               jobject hit) {
    if (!env || !hit || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame refs(env, 6);
    const bool modern = version == GameVersion::modern;
    const auto hit_type = refs ? lookup.find(modern ? "fax" : "auh") : nullptr;
    if (!hit_type) {
        return std::nullopt;
    }
    if (!env->IsInstanceOf(hit, hit_type)) {
        return BlockHitCell{};
    }
    const auto get_position = get_method(env, hit_type, modern ? "b" : "a", modern ? "()Lji;" : "()Lcj;");
    if (!get_position) {
        return std::nullopt;
    }
    const auto position = env->CallObjectMethod(hit, get_position);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    BlockHitCell cell{};
    if (!position) {
        return cell;
    }
    const auto position_type = checked_jni(env, env->GetObjectClass(position));
    if (!position_type) {
        return std::nullopt;
    }
    const auto names = modern ? world_entities::Axes{"u", "v", "w"} : world_entities::Axes{"n", "o", "p"};
    for (std::size_t axis = 0; axis < cell.size(); ++axis) {
        const auto coordinate = get_method(env, position_type, names[axis], "()I");
        if (!coordinate) {
            return std::nullopt;
        }
        cell[axis] = env->CallIntMethod(position, coordinate);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
    }
    return cell;
}

std::optional<BlockHitCell> read_crosshair_block_cell(JNIEnv* env, GameVersion version, const JniClassLookup& lookup,
                                                     jobject hit) {
    if (!env || !hit || env->ExceptionCheck()) {
        return std::nullopt;
    }
    auto* sample = active_sample && active_sample->env_ == env && active_sample->hit_ &&
        env->IsSameObject(hit, active_sample->hit_) ? active_sample : nullptr;
    if (sample && sample->block_cell_) {
        return sample->block_cell_;
    }
    const auto cell = read_block_hit_cell(env, version, lookup, hit);
    // Every axis must match the wrapper's sentinel for the next read to retry.
    if (sample && cell && *cell != BlockHitCell{-1, -1, -1}) {
        sample->block_cell_ = cell;
    }
    return cell;
}

jobject make_block_position(JNIEnv* env, GameVersion version, const JniClassLookup& lookup, BlockHitCell cell) {
    LocalFrame refs(env, 6);
    const auto position_type = refs ? lookup.find(version == GameVersion::modern ? "ji" : "cj") : nullptr;
    const auto constructor = position_type ? get_method(env, position_type, "<init>", "(III)V") : nullptr;
    const auto position = constructor ? checked_jni(env, env->NewObject(position_type, constructor,
                                                                        cell[0], cell[1], cell[2])) : nullptr;
    return position ? refs.keep(position) : nullptr;
}

jobject read_crosshair_entity(JNIEnv* env, GameVersion version, jclass client_type, jobject client) {
    if (!env || !client_type || !client || env->ExceptionCheck()) {
        return nullptr;
    }
    LocalFrame refs(env);
    if (!refs) {
        return nullptr;
    }
    const bool legacy = version == GameVersion::legacy;
    const auto hit = read_crosshair_hit(env, version, client_type, client).value_or(nullptr);
    const auto hit_type = hit ? checked_jni(env, env->GetObjectClass(hit)) : nullptr;
    if (!hit_type) {
        return nullptr;
    }
    const JniClassLookup lookup(env, client_type);
    const auto entity = read_target(env, legacy, lookup, hit_type, hit);
    return entity && read_crosshair_hit_kind(env, version, hit) == 2 ? refs.keep(entity) : nullptr;
}

jobject radar_target_player(JNIEnv* env, GameVersion version, jclass client_type, jobject client) {
    if (!env || !client_type || !client || env->ExceptionCheck()) {
        return nullptr;
    }
    LocalFrame refs(env, 12);
    if (!refs) {
        return nullptr;
    }
    const bool legacy = version == GameVersion::legacy;
    const auto hit = read_crosshair_hit(env, version, client_type, client).value_or(nullptr);
    const auto hit_type = hit ? checked_jni(env, env->GetObjectClass(hit)) : nullptr;
    if (!hit_type || read_crosshair_hit_kind(env, version, hit) != 2) {
        return nullptr;
    }
    const JniClassLookup lookup(env, client_type);
    const auto entity = read_target(env, legacy, lookup, hit_type, hit);
    const auto player_type = entity ? lookup.find(legacy ? "wn" : "coy") : nullptr;
    return player_type && env->IsInstanceOf(entity, player_type) ? refs.keep(entity) : nullptr;
}

std::optional<std::string> radar_player_name(JNIEnv* env, GameVersion version, jobject player) {
    if (!env || !player || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame refs(env, 3);
    const auto type = refs ? checked_jni(env, env->GetObjectClass(player)) : nullptr;
    const auto get_name = type ?
        get_method(env, type, version == GameVersion::legacy ? "e_" : "cI", "()Ljava/lang/String;") : nullptr;
    const auto name = static_cast<jstring>(get_name ?
        checked_jni(env, env->CallObjectMethod(player, get_name)) : nullptr);
    if (!name) {
        return std::nullopt;
    }
    const auto release = [env, name](const char* chars) { env->ReleaseStringUTFChars(name, chars); };
    const std::unique_ptr<const char, decltype(release)> chars(env->GetStringUTFChars(name, nullptr), release);
    return !clear_jni_error(env) && chars ? std::optional<std::string>(std::in_place, chars.get()) : std::nullopt;
}

std::optional<int> radar_crosshair_type(JNIEnv* env, GameVersion version, jclass client_type, jobject client) {
    if (!env || !client_type || !client || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame locals(env);
    const auto hit = locals ? read_crosshair_hit(env, version, client_type, client) : std::nullopt;
    if (!hit) {
        return std::nullopt;
    }
    return *hit ? read_crosshair_hit_kind(env, version, *hit) : std::optional<int>{0};
}

}
