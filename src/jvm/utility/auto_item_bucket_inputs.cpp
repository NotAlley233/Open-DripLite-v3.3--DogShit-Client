#include "../host_names.hpp"
#include "auto_item_bucket_inputs.hpp"

#include "../settings/friends_target.hpp"
#include "../world_entities.hpp"

namespace opendrip {
namespace {

using namespace world_entities;

struct InventoryProfile {
    const char* player;
    const char* inventory;
    const char* inventory_field;
    const char* inventory_descriptor;
    const char* selected;
    const char* slot_descriptor;
    const char* stack;
    const char* stack_item;
    const char* item_descriptor;
    const char* item;
    const char* item_id;
    const char* item_id_descriptor;
};

constexpr InventoryProfile legacy_inventory{
    "wn", "wm", "bi", "Lwm;", "c", "(I)Lzx;", "zx", "b", "()Lzw;", "zw", "b", "(Lzw;)I",
};
constexpr InventoryProfile modern_inventory{
    "coy", "cox", "g", "Lcox;", "j", "(I)Lcwq;", "cwq", "h", "()Lcwm;", "cwm", "a", "(Lcwm;)I",
};

const InventoryProfile& inventory_profile(GameVersion version) {
    return version == GameVersion::modern ? modern_inventory : legacy_inventory;
}

jobject inventory_object(JNIEnv* env, const InventoryProfile& profile, jclass player_type, jobject player) {
    if (!player_type || !env->IsInstanceOf(player, player_type)) {
        return nullptr;
    }
    const auto field = get_field(env, player_type, profile.inventory_field, profile.inventory_descriptor);
    return field ? checked_jni(env, env->GetObjectField(player, field)) : nullptr;
}

std::optional<BlockingAxeInput> selected_slot(JNIEnv* env, const InventoryProfile& profile,
                                             jclass inventory_type, jobject inventory) {
    const auto field = inventory_type ? get_field(env, inventory_type, profile.selected, "I") : nullptr;
    if (!inventory || !field) {
        return std::nullopt;
    }
    const auto slot = env->GetIntField(inventory, field);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    return BlockingAxeInput{inventory, field, slot};
}

class BoundsReader {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, bool modern, jclass entity) {
        const auto bounds = lookup.find(modern ? "faw" : "aug");
        field_ = get_field(env, entity, modern ? "aC" : "f", modern ? "Lfaw;" : "Laug;");
        return bounds && field_ && bind_axes(env, bounds, {"a", "b", "c"}, minimum_) &&
               bind_axes(env, bounds, {"d", "e", "f"}, maximum_);
    }

    bool read(JNIEnv* env, jobject entity, TrajectoryBounds& bounds) const {
        const auto box = checked_jni(env, env->GetObjectField(entity, field_));
        return read_box(env, box, bounds);
    }

    bool read(JNIEnv* env, EntitySample& sample, TrajectoryBounds& bounds) const {
        const auto box = sample.bounding_box(env, field_);
        return box && read_box(env, *box, bounds);
    }

private:
    bool read_box(JNIEnv* env, jobject box, TrajectoryBounds& bounds) const {
        return box && read_axes(env, box, minimum_, bounds.minimum) && read_axes(env, box, maximum_, bounds.maximum);
    }

    jfieldID field_ = nullptr;
    CoordinateFields minimum_{}, maximum_{};
};

std::optional<int32_t> hit_face(JNIEnv* env, const JniClassLookup& lookup, bool modern, jobject result) {
    const auto block = lookup.find(modern ? "fax" : "auh");
    if (!block) {
        return std::nullopt;
    }
    if (!env->IsInstanceOf(result, block)) {
        return 0;
    }
    jobject value;
    if (modern) {
        const auto method = get_method(env, block, "c", "()Ljn;");
        if (!method) {
            return std::nullopt;
        }
        value = env->CallObjectMethod(result, method);
    } else {
        const auto field = get_field(env, block, "b", "Lcq;");
        if (!field) {
            return std::nullopt;
        }
        value = env->GetObjectField(result, field);
    }
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!value) {
        return 0;
    }
    const auto enumeration = checked_jni(env, host_find_class(env, "java/lang/Enum"));
    const auto ordinal = enumeration ? get_method(env, enumeration, "ordinal", "()I") : nullptr;
    if (!ordinal) {
        return std::nullopt;
    }
    const jint face = env->CallIntMethod(value, ordinal);
    return clear_jni_error(env) ? std::nullopt : std::optional<int32_t>{face};
}

}

std::optional<BlockingAxeInput> read_blocking_axe_bucket_inventory(
    JNIEnv* env, GameVersion version, jclass client_type, jobject player) {
    if (!env || !client_type || !player || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const auto& profile = inventory_profile(version);
    const JniClassLookup lookup(env, client_type);
    const auto inventory = inventory_object(env, profile, lookup.find(profile.player), player);
    return selected_slot(env, profile, lookup.find(profile.inventory), inventory);
}

BlockingAxeBucketInputs::BlockingAxeBucketInputs(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                                                 jobject player, WorldEntityFrame& entities, jobject frame_player)
    : env_(env), version_(version), client_type_(client_type), client_(client), player_(player),
      entities_(entities), frame_player_(frame_player), lookup_(env, client_type) {}

bool BlockingAxeBucketInputs::observe_motion(BlockingAxeBuckets& buckets) {
    entity_type_ = lookup_.find(entity_profile(version_).entity_type);
    const auto ground = entity_type_ ? get_field(env_, entity_type_, version_ == GameVersion::modern ? "aD" : "C", "Z")
                                     : nullptr;
    if (!ground) {
        return false;
    }
    const bool on_ground = env_->GetBooleanField(player_, ground) != JNI_FALSE;
    if (clear_jni_error(env_)) {
        return false;
    }
    const auto y = read_axis(1);
    if (!y) {
        return false;
    }
    player_y_ = *y;
    buckets.observe_motion(on_ground, *y);
    return true;
}

std::optional<double> BlockingAxeBucketInputs::read_axis(std::size_t axis) {
    const LocalFrame refs(env_, 3);
    if (!refs) {
        return std::nullopt;
    }
    const auto& profile = entity_profile(version_);
    auto owner = player_;
    auto type = entity_type_;
    if (profile.position_type) {
        const auto position = get_field(env_, entity_type_, profile.position_field, profile.position_descriptor);
        owner = position ? checked_jni(env_, env_->GetObjectField(player_, position)) : nullptr;
        type = lookup_.find(profile.position_type);
    }
    const auto field = owner && type ? get_field(env_, type, profile.current[axis], "D") : nullptr;
    if (!field) {
        return std::nullopt;
    }
    const double coordinate = env_->GetDoubleField(owner, field);
    return clear_jni_error(env_) ? std::nullopt : std::optional{coordinate};
}

std::optional<int32_t> BlockingAxeBucketInputs::prepare() {
    const auto& profile = inventory_profile(version_);
    const auto inventory = inventory_object(env_, profile, lookup_.find(profile.player), player_);
    if (!inventory) {
        return std::nullopt;
    }
    hit_ = read_crosshair_hit(env_, version_, client_type_, client_).value_or(nullptr);
    inventory_type_ = lookup_.find(profile.inventory);
    inventory_ = selected_slot(env_, profile, inventory_type_, inventory);
    return inventory_ ? std::optional{inventory_->selected_slot} : std::nullopt;
}

std::optional<int32_t> BlockingAxeBucketInputs::age() {
    if (player_age_ == -1) {
        const auto field = get_field(env_, entity_type_, version_ == GameVersion::modern ? "af" : "W", "I");
        if (!field) {
            return std::nullopt;
        }
        const auto age = env_->GetIntField(player_, field);
        if (clear_jni_error(env_)) {
            return std::nullopt;
        }
        player_age_ = age;
    }
    return player_age_;
}

BlockingAxeBucketHitKind BlockingAxeBucketInputs::hit_kind() {
    if (!kind_ && hit_) {
        const auto kind = read_crosshair_hit_kind(env_, version_, hit_, 0);
        if (kind && *kind >= 0 && *kind <= 2) {
            kind_ = static_cast<BlockingAxeBucketHitKind>(*kind);
        }
    }
    return kind_.value_or(BlockingAxeBucketHitKind::miss);
}

bool BlockingAxeBucketInputs::burning() {
    const auto fire = get_method(env_, entity_type_, version_ == GameVersion::modern ? "bY" : "at", "()Z");
    const bool burning = fire && env_->CallBooleanMethod(player_, fire) != JNI_FALSE;
    return !clear_jni_error(env_) && burning;
}

std::optional<BlockingAxeBucketCell> BlockingAxeBucketInputs::block_cell() {
    return read_crosshair_block_cell(env_, version_, lookup_, hit_);
}

std::optional<TrajectoryBounds> BlockingAxeBucketInputs::local_bounds() {
    const LocalFrame refs(env_, 3);
    BoundsReader bounds;
    TrajectoryBounds value;
    if (!refs || !bounds.bind(env_, lookup_, version_ == GameVersion::modern, entity_type_) ||
        !bounds.read(env_, player_, value)) {
        return std::nullopt;
    }
    return value;
}

std::optional<double> BlockingAxeBucketInputs::water_y() {
    // The position helper fills X and Z around the Y value already sampled for falling.
    if (!read_axis(0)) {
        return std::nullopt;
    }
    const auto y = player_y_ == std::numeric_limits<double>::max() ? read_axis(1) : std::optional{player_y_};
    return y && read_axis(2) ? y : std::nullopt;
}

bool BlockingAxeBucketInputs::bind_items() {
    if (slot_ && item_ && id_) {
        return true;
    }
    const auto& profile = inventory_profile(version_);
    const auto stack = lookup_.find(profile.stack);
    item_type_ = lookup_.find(profile.item);
    if (!stack || !item_type_) {
        return false;
    }
    slot_ = get_method(env_, inventory_type_, "a", profile.slot_descriptor);
    item_ = get_method(env_, stack, profile.stack_item, profile.item_descriptor);
    id_ = checked_jni(env_, host_get_static_method_id(env_, item_type_, profile.item_id, profile.item_id_descriptor));
    return slot_ && item_ && id_;
}

std::optional<int32_t> BlockingAxeBucketInputs::read_item_id(int32_t slot) {
    if (!bind_items()) {
        return std::nullopt;
    }
    const LocalFrame refs(env_, 2);
    const auto stack = refs ? checked_jni(env_, env_->CallObjectMethod(inventory_->inventory, slot_, slot)) : nullptr;
    const auto item = stack ? checked_jni(env_, env_->CallObjectMethod(stack, item_)) : nullptr;
    if (!item) {
        return std::nullopt;
    }
    const jint id = env_->CallStaticIntMethod(item_type_, id_, item);
    return clear_jni_error(env_) ? std::nullopt : std::optional{id};
}

std::optional<int32_t> BlockingAxeBucketInputs::item_id(int32_t slot) {
    if (slot < 0 || static_cast<std::size_t>(slot) >= item_ids_.size()) {
        return read_item_id(slot);
    }
    auto& id = item_ids_[slot];
    if (!id) {
        id = read_item_id(slot);
    }
    return id;
}

std::optional<BlockingAxeBucketHit> BlockingAxeBucketInputs::lava_pick() {
    const LocalFrame refs(env_, 6);
    if (!refs) {
        return std::nullopt;
    }
    const bool modern = version_ == GameVersion::modern;
    const auto pick = get_method(env_, entity_type_, "a", modern ? "(DFZ)Lfaz;" : "(DF)Lauh;");
    if (!pick) {
        return std::nullopt;
    }
    const auto ray = modern ? env_->CallObjectMethod(player_, pick, 4.5, 1.0f, JNI_FALSE)
                            : env_->CallObjectMethod(player_, pick, 4.5, 1.0f);
    if (clear_jni_error(env_) || !ray) {
        return std::nullopt;
    }
    const auto cell = read_block_hit_cell(env_, version_, lookup_, ray);
    const auto face = cell ? hit_face(env_, lookup_, modern, ray) : std::nullopt;
    return face ? std::optional{BlockingAxeBucketHit{*cell, *face}} : std::nullopt;
}

bool BlockingAxeBucketInputs::lava_player_at(const BlockingAxeBucketCell& cell) {
    const LocalFrame refs(env_, 8);
    if (!refs) {
        return false;
    }
    const bool modern = version_ == GameVersion::modern;
    const auto living = lookup_.find(modern ? "bvi" : "pr");
    EntityVitality vitality;
    BoundsReader bounds;
    if (!vitality.bind(env_, version_, entity_type_, living) || !bounds.bind(env_, lookup_, modern, entity_type_)) {
        return false;
    }
    bool occupied = false;
    entities_.visit(env_, [&](EntitySample& candidate) {
        const auto unavailable = candidate.unavailable(env_, vitality);
        if (!unavailable) {
            return false;
        }
        if (*unavailable || env_->IsSameObject(candidate.entity, frame_player_)) {
            return true;
        }
        TrajectoryBounds box;
        if (!bounds.read(env_, candidate, box)) {
            return false;
        }
        occupied = blocking_axe_bucket_covers(box, cell);
        return !occupied;
    }, EntityGroup::players);
    return occupied;
}

}
