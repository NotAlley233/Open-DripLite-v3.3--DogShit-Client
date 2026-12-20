#include "../host_names.hpp"
#include "block_in_host.hpp"

#include "../settings/friends_target.hpp"
#include "../visual/bed_plates_world.hpp"
#include "../visual/trajectories_inputs.hpp"
#include "../world_entities.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {
namespace {

using namespace world_entities;

constexpr std::array<TrajectoryPosition, 6> face_normals{{
    {0.0, -1.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, -1.0},
    {0.0, 0.0, 1.0}, {-1.0, 0.0, 0.0}, {1.0, 0.0, 0.0},
}};

template<std::size_t Count>
bool complete(const std::array<jfieldID, Count>& fields, std::size_t required) {
    for (std::size_t index = 0; index < required; ++index) {
        if (!fields[index]) {
            return false;
        }
    }
    return true;
}

}

bool Module39Host::bind(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                        jobject world, jobject player, jobject settings, WorldEntityFrame& entities) {
    if (!env || env->ExceptionCheck() || !client_type || !client || !world || !player || !settings) {
        return false;
    }
    env_ = env;
    client_type_ = client_type;
    client_ = client;
    world_ = world;
    player_ = player;
    settings_ = settings;
    entities_ = &entities;
    modern_ = version == GameVersion::modern;
    const JniClassLookup lookup(env, client_type);
    const auto& profile = entity_profile(version);
    const auto entity = lookup.find(profile.entity_type);
    const auto living = lookup.find(modern_ ? "bvi" : "pr");
    const auto world_type = checked_jni(env, env->GetObjectClass(world));
    const auto result = lookup.find(modern_ ? "faz" : "auh");
    const auto block_hit = block_hit_class_ = modern_ ? lookup.find("fax") : result;
    const auto enum_type = checked_jni(env, host_find_class(env, "java/lang/Enum"));
    const auto state = lookup.find(modern_ ? "dwy" : "alz");
    const auto bounds = lookup.find(modern_ ? "faw" : "aug");
    cell_class_ = lookup.find(modern_ ? "ji" : "cj");
    block_class_ = lookup.find(modern_ ? "djn" : "afh");
    vector_class_ = lookup.find(modern_ ? "fbb" : "aui");
    if (!entity || !living || !world_type || !result || !block_hit || !enum_type || !state ||
        !bounds || !cell_class_ || !block_class_ || !vector_class_) {
        return false;
    }
    crosshair_ = get_field(env, client_type, modern_ ? "w" : "s", modern_ ? "Lfaz;" : "Lauh;");
    on_ground_ = get_field(env, entity, modern_ ? "aD" : "C", "Z");
    health_ = get_method(env, living, modern_ ? "eD" : "bn", "()F");
    eye_height_ = get_method(env, entity, modern_ ? "cS" : "aS", "()F");
    pick_ = get_method(env, entity, "a", modern_ ? "(DFZ)Lfaz;" : "(DF)Lauh;");
    eye_position_ = get_method(env, entity, modern_ ? "m" : "e", modern_ ? "(F)Lfbb;" : "(F)Laui;");
    turn_ = bind_entity_turn(env, version, entity);
    entity_box_ = get_field(env, entity, modern_ ? "aC" : "f", modern_ ? "Lfaw;" : "Laug;");
    ordinal_ = get_method(env, enum_type, "ordinal", "()I");
    cell_constructor_ = get_method(env, cell_class_, "<init>", "(III)V");
    world_state_ = get_method(env, world_type, modern_ ? "a_" : "p", modern_ ? "(Lji;)Ldwy;" : "(Lcj;)Lalz;");
    state_block_ = get_method(env, state, modern_ ? "b" : "c", modern_ ? "()Ldjn;" : "()Lafh;");
    const std::array active_angles = modern_ ? std::array{"aB", "O", "aA", "N"} : std::array{"z", "B", "y", "A"};
    for (std::size_t axis = 0; axis < active_angles.size(); ++axis) {
        angle_fields_[axis] = get_field(env, entity, active_angles[axis], "F");
    }
    dead_ = bind_death_flag(env, version, entity, living);
    if (modern_) {
        block_key_ = get_method(env, block_class_, "v", "()Ljava/lang/String;");
        hit_kind_ = get_method(env, result, "d", "()Lfaz$a;");
        hit_point_ = get_method(env, result, "g", "()Lfbb;");
        hit_face_ = get_method(env, block_hit, "c", "()Ljn;");
        if (!hit_kind_ || !hit_point_ || !hit_face_) {
            return false;
        }
    } else {
        block_key_ = checked_jni(env, host_get_static_method_id(env, block_class_, "a", "(Lafh;)I"));
        hit_kind_field_ = get_field(env, result, "a", "Lauh$a;");
        hit_point_field_ = get_field(env, result, "c", "Laui;");
        hit_face_field_ = get_field(env, result, "b", "Lcq;");
        angle_fields_[4] = get_field(env, living, "aK", "F");
        angle_fields_[5] = get_field(env, living, "aL", "F");
        if (!hit_kind_field_ || !hit_point_field_ || !hit_face_field_) {
            return false;
        }
    }
    return crosshair_ && on_ground_ && dead_ && health_ && eye_height_ && pick_ && eye_position_ && turn_ && entity_box_ &&
           ordinal_ && cell_constructor_ && world_state_ && state_block_ && block_key_ &&
           complete(angle_fields_, modern_ ? 4 : 6) &&
           bind_axes(env, vector_class_, modern_ ? Axes{"d", "e", "f"} : Axes{"a", "b", "c"}, vector_axes_) &&
           bind_axes(env, bounds, {"a", "b", "c"}, minimum_) && bind_axes(env, bounds, {"d", "e", "f"}, maximum_);
}

std::optional<Module39PlayerFrame> Module39Host::player_frame(float partial, double elapsed) const {
    const bool dead = env_->GetBooleanField(player_, dead_) != JNI_FALSE;
    if (clear_jni_error(env_) || dead) {
        return std::nullopt;
    }
    const auto health = env_->CallFloatMethod(player_, health_);
    if (clear_jni_error(env_) || health <= 0.f) {
        return std::nullopt;
    }
    const auto version = modern_ ? GameVersion::modern : GameVersion::legacy;
    const auto current = read_trajectory_interpolated_position(env_, version, player_, 1.f);
    const auto previous = read_trajectory_interpolated_position(env_, version, player_, 0.f);
    if (!current || !previous) {
        return std::nullopt;
    }
    const float eye = env_->CallFloatMethod(player_, eye_height_);
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    const float pitch = env_->GetFloatField(player_, angle_fields_[0]);
    const float yaw = env_->GetFloatField(player_, angle_fields_[2]);
    const bool on_ground = env_->GetBooleanField(player_, on_ground_) != JNI_FALSE;
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    return Module39PlayerFrame{{*previous, *current, {yaw, pitch}, eye, partial, elapsed, modern_}, on_ground};
}

std::optional<float> Module39Host::sensitivity(MouseSensitivityCache& cache) const {
    return cache.read(env_, modern_ ? GameVersion::modern : GameVersion::legacy, settings_);
}

std::optional<std::uint64_t> Module39Host::block_key(Module39Cell coordinates) const {
    const LocalFrame refs(env_, 5);
    if (!refs) {
        return std::nullopt;
    }
    const auto cell = checked_jni(env_, env_->NewObject(cell_class_, cell_constructor_,
                                                       coordinates[0], coordinates[1], coordinates[2]));
    if (!cell) {
        return std::nullopt;
    }
    const auto state = env_->CallObjectMethod(world_, world_state_, cell);
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    const auto block = state ? env_->CallObjectMethod(state, state_block_) : nullptr;
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    if (!block) {
        return std::nullopt;
    }
    if (modern_) {
        return read_block_description_key(env_, block, block_key_);
    }
    const auto id = env_->CallStaticIntMethod(block_class_, block_key_, block);
    return clear_jni_error(env_) ? std::nullopt : std::optional<std::uint64_t>{static_cast<std::uint32_t>(id)};
}

std::optional<int32_t> Module39Host::read_kind(jobject result) const {
    if (!result) {
        return std::nullopt;
    }
    const auto kind = modern_ ? checked_jni(env_, env_->CallObjectMethod(result, hit_kind_))
                              : checked_jni(env_, env_->GetObjectField(result, hit_kind_field_));
    if (!kind) {
        return std::nullopt;
    }
    const auto ordinal = env_->CallIntMethod(kind, ordinal_);
    return clear_jni_error(env_) ? std::nullopt : std::optional{ordinal};
}

std::optional<int32_t> Module39Host::read_face(jobject result) const {
    const LocalFrame refs(env_, 1);
    if (!refs || !result || !env_->IsInstanceOf(result, block_hit_class_)) {
        return std::nullopt;
    }
    const auto face = modern_ ? checked_jni(env_, env_->CallObjectMethod(result, hit_face_))
                              : checked_jni(env_, env_->GetObjectField(result, hit_face_field_));
    if (!face) {
        return std::nullopt;
    }
    const auto side = env_->CallIntMethod(face, ordinal_);
    if (!clear_jni_error(env_) && side >= 0 && static_cast<std::size_t>(side) < face_normals.size()) {
        return side;
    }
    return std::nullopt;
}

std::optional<TrajectoryPosition> Module39Host::read_point(jobject result) const {
    const LocalFrame refs(env_, 1);
    if (!refs || !result) {
        return std::nullopt;
    }
    const auto value = modern_ ? checked_jni(env_, env_->CallObjectMethod(result, hit_point_))
                               : checked_jni(env_, env_->GetObjectField(result, hit_point_field_));
    TrajectoryPosition point{};
    return value && read_axes(env_, value, vector_axes_, point) ? std::optional{point} : std::nullopt;
}

Module39Crosshair Module39Host::crosshair() {
    if (crosshair_result_) {
        env_->DeleteLocalRef(crosshair_result_);
    }
    const auto version = modern_ ? GameVersion::modern : GameVersion::legacy;
    crosshair_result_ = read_crosshair_hit(env_, version, nullptr, client_, crosshair_).value_or(nullptr);
    const auto kind = read_crosshair_hit_kind(env_, version, crosshair_result_);
    if (!kind || *kind < 0 || *kind > 2) {
        return {Module39HitKind::missing, {}};
    }
    const auto hit_kind = static_cast<Module39HitKind>(*kind);
    if (hit_kind != Module39HitKind::block) {
        return {hit_kind, {}};
    }
    const LocalFrame refs(env_, 2);
    if (!refs) {
        return {Module39HitKind::missing, {}};
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto cell = read_crosshair_block_cell(env_, version, lookup, crosshair_result_);
    return cell ? Module39Crosshair{hit_kind, *cell} : Module39Crosshair{Module39HitKind::missing, {}};
}

std::optional<int32_t> Module39Host::crosshair_face() const {
    return read_face(crosshair_result_);
}

std::optional<TrajectoryPosition> Module39Host::crosshair_point() const {
    return read_point(crosshair_result_);
}

std::optional<TrajectoryPosition> Module39Host::eye_position(float partial) const {
    const LocalFrame refs(env_, 2);
    const auto position = refs ? checked_jni(env_, env_->CallObjectMethod(player_, eye_position_, partial)) : nullptr;
    TrajectoryPosition point;
    return position && read_axes(env_, position, vector_axes_, point) ? std::optional{point} : std::nullopt;
}

jobject Module39Host::pick_result(double distance, float partial) const {
    return modern_ ? checked_jni(env_, env_->CallObjectMethod(player_, pick_, distance, partial, JNI_FALSE))
                   : checked_jni(env_, env_->CallObjectMethod(player_, pick_, distance, partial));
}

std::optional<Module39Cell> Module39Host::pick_cell(double distance, float partial) {
    if (pick_result_) {
        env_->DeleteLocalRef(pick_result_);
    }
    pick_result_ = pick_result(distance, partial);
    const LocalFrame refs(env_, 2);
    if (!refs || !pick_result_) {
        return std::nullopt;
    }
    const auto version = modern_ ? GameVersion::modern : GameVersion::legacy;
    const JniClassLookup lookup(env_, client_type_);
    return read_block_hit_cell(env_, version, lookup, pick_result_);
}

std::optional<TrajectoryPosition> Module39Host::pick_point() const {
    return read_point(pick_result_);
}

bool Module39Host::select_probe_angles(const std::array<float, 6>& angles) const {
    const auto count = modern_ ? 4u : 6u;
    bool okay = true;
    for (std::size_t index = 0; index < count; ++index) {
        env_->SetFloatField(player_, angle_fields_[index], angles[index]);
        okay &= !clear_jni_error(env_);
    }
    return okay;
}

std::optional<Module39Cell> Module39Host::aim_ray(Module39Angles angles, double distance, float partial) const {
    const LocalFrame refs(env_, 9);
    if (!refs) {
        return std::nullopt;
    }
    std::array<float, 6> previous{};
    const auto count = modern_ ? 4u : 6u;
    for (std::size_t index = 0; index < count; ++index) {
        previous[index] = env_->GetFloatField(player_, angle_fields_[index]);
        if (clear_jni_error(env_)) {
            return std::nullopt;
        }
    }
    const bool applied = select_probe_angles({angles.pitch, angles.pitch, angles.yaw, angles.yaw, angles.yaw, angles.yaw});
    const auto result = applied ? pick_result(distance, partial) : nullptr;
    std::optional<Module39Cell> cell;
    if (read_kind(result) == static_cast<int32_t>(Module39HitKind::block)) {
        const auto point = read_point(result);
        const auto version = modern_ ? GameVersion::modern : GameVersion::legacy;
        const JniClassLookup lookup(env_, client_type_);
        cell = read_block_hit_cell(env_, version, lookup, result);
        const auto face = cell ? read_face(result) : std::nullopt;
        if (!point || !face) {
            cell.reset();
        }
    }
    return select_probe_angles(previous) ? cell : std::nullopt;
}

int Module39Host::obstruction(const Module39Target& target) const {
    if (!entities_ || target.face < 0 || static_cast<std::size_t>(target.face) >= face_normals.size()) {
        return 1;
    }
    TrajectoryPosition point;
    for (std::size_t axis = 0; axis < point.size(); ++axis) {
        point[axis] = static_cast<double>(target.cell[axis]) + 0.5 + face_normals[target.face][axis] * 0.5;
    }
    int collision = 0;
    const bool complete_scan = entities_->visit(env_, [&](EntitySample& entity) {
        const auto box = entity.bounding_box(env_, entity_box_);
        if (!box) {
            return false;
        }
        if (!*box) {
            return true;
        }
        TrajectoryBounds bounds;
        if (!read_axes(env_, *box, minimum_, bounds.minimum) || !read_axes(env_, *box, maximum_, bounds.maximum)) {
            return false;
        }
        for (std::size_t axis = 0; axis < point.size(); ++axis) {
            if (!(point[axis] >= bounds.minimum[axis] && point[axis] <= bounds.maximum[axis])) {
                return true;
            }
        }
        collision = env_->IsSameObject(entity.entity, player_) ? 2 : 1;
        return false;
    }, EntityGroup::living);
    return collision || complete_scan ? collision : 1;
}

bool Module39Host::turn(float mouse_x, float mouse_y) const {
    if (modern_) {
        return call_entity_turn(env_, GameVersion::modern, player_, turn_, mouse_x, mouse_y);
    }
    const auto head = env_->GetFloatField(player_, angle_fields_[4]);
    if (!call_entity_turn(env_, GameVersion::legacy, player_, turn_, mouse_x, mouse_y)) {
        return false;
    }
    const auto yaw = env_->GetFloatField(player_, angle_fields_[2]);
    env_->SetFloatField(player_, angle_fields_[5], head);
    env_->SetFloatField(player_, angle_fields_[4], yaw);
    return !clear_jni_error(env_);
}

bool Module39InventoryHost::bind(JNIEnv* env, GameVersion version, jclass client_type, jobject player) {
    if (!env || env->ExceptionCheck() || !client_type || !player) {
        return false;
    }
    env_ = env;
    player_ = player;
    modern_ = version == GameVersion::modern;
    const JniClassLookup lookup(env, client_type);
    const auto player_class = lookup.find(modern_ ? "coy" : "wn");
    const auto inventory_class = lookup.find(modern_ ? "cox" : "wm");
    const auto stack = lookup.find(modern_ ? "cwq" : "zx");
    const auto block = lookup.find(modern_ ? "djn" : "afh");
    item_class_ = lookup.find(modern_ ? "cwm" : "zw");
    item_block_ = lookup.find(modern_ ? "cuw" : "yo");
    armor_class_ = lookup.find(modern_ ? "cup" : "yj");
    potion_class_ = lookup.find(modern_ ? "cxk" : "aai");
    if (!player_class || !inventory_class || !stack || !block || !item_class_ || !item_block_ ||
        !armor_class_ || !potion_class_) {
        return false;
    }
    const auto inventory_field = get_field(env, player_class, modern_ ? "g" : "bi", modern_ ? "Lcox;" : "Lwm;");
    if (!inventory_field) {
        return false;
    }
    inventory_ = env->GetObjectField(player_, inventory_field);
    if (clear_jni_error(env)) {
        return false;
    }
    selected_ = get_field(env, inventory_class, modern_ ? "j" : "c", "I");
    slot_ = get_method(env, inventory_class, "a", modern_ ? "(I)Lcwq;" : "(I)Lzx;");
    stack_item_ = get_method(env, stack, modern_ ? "h" : "b", modern_ ? "()Lcwm;" : "()Lzw;");
    item_id_ = checked_jni(env, host_get_static_method_id(env, item_class_, modern_ ? "a" : "b",
                                                       modern_ ? "(Lcwm;)I" : "(Lzw;)I"));
    item_block_value_ = get_method(env, item_block_, "d", modern_ ? "()Ldjn;" : "()Lafh;");
    if (modern_) {
        const auto living = lookup.find("bvi");
        const auto state = lookup.find("dwy");
        const auto registry = lookup.find("kv");
        const auto component_map = lookup.find("kr");
        const auto food = registry ? checked_jni(env, host_get_static_field_id(env, registry, "w", "Lku;")) : nullptr;
        splash_class_ = lookup.find("cyb");
        offhand_ = living ? get_method(env, living, "fa", "()Lcwq;") : nullptr;
        default_state_ = get_method(env, block, "m", "()Ldwy;");
        solid_ = state ? get_method(env, state, "s", "()Z") : nullptr;
        components_ = get_method(env, item_class_, "g", "()Lkr;");
        component_value_ = component_map ? get_method(env, component_map, "a", "(Lku;)Ljava/lang/Object;") : nullptr;
        food_component_ = food ? checked_jni(env, env->GetStaticObjectField(registry, food)) : nullptr;
        if (!offhand_ || !default_state_ || !splash_class_ || !components_ || !component_value_ || !food_component_) {
            return false;
        }
    } else {
        solid_ = get_method(env, block, "d", "()Z");
        food_class_ = lookup.find("zs");
        metadata_ = get_method(env, stack, "i", "()I");
        if (!food_class_ || !metadata_) {
            return false;
        }
    }
    return selected_ && slot_ && stack_item_ && item_id_ && item_block_value_ && solid_;
}

std::optional<int32_t> Module39InventoryHost::selected_slot() const {
    if (!inventory_) {
        return std::nullopt;
    }
    const auto current = env_->GetIntField(inventory_, selected_);
    return clear_jni_error(env_) ? std::nullopt : std::optional<int32_t>{current};
}

bool Module39InventoryHost::select(int32_t requested) const {
    if (!inventory_) {
        return false;
    }
    env_->SetIntField(inventory_, selected_, std::clamp(requested, 0, 8));
    return !clear_jni_error(env_);
}

std::optional<jobject> Module39InventoryHost::slot(int32_t index) const {
    const auto stack = env_->CallObjectMethod(inventory_, slot_, index);
    return clear_jni_error(env_) ? std::nullopt : std::optional<jobject>{stack};
}

std::optional<jobject> Module39InventoryHost::item(jobject stack) const {
    const auto value = stack ? env_->CallObjectMethod(stack, stack_item_) : nullptr;
    return clear_jni_error(env_) ? std::nullopt : std::optional<jobject>{value};
}

std::optional<Module39BlockItem> Module39InventoryHost::block_kind(jobject value) const {
    if (!value || !env_->IsInstanceOf(value, item_block_)) {
        return Module39BlockItem::other;
    }
    const auto block = env_->CallObjectMethod(value, item_block_value_);
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    if (!block) {
        return Module39BlockItem::missing_block;
    }
    const auto state = modern_ ? env_->CallObjectMethod(block, default_state_) : block;
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    const bool solid = state && env_->CallBooleanMethod(state, solid_);
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    return solid ? Module39BlockItem::solid : Module39BlockItem::nonsolid;
}

std::optional<Module39Item> Module39InventoryHost::item_kind(jobject stack) const {
    const auto value = item(stack);
    if (!value) {
        return std::nullopt;
    }
    if (!*value) {
        return Module39Item{};
    }
    const auto id = env_->CallStaticIntMethod(item_class_, item_id_, *value);
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    if (id == 0) {
        return Module39Item{};
    }
    const auto block = block_kind(*value);
    if (!block) {
        return std::nullopt;
    }
    bool excluded = env_->IsInstanceOf(*value, armor_class_) || env_->IsInstanceOf(*value, potion_class_);
    bool splash = false;
    if (modern_) {
        const auto components = env_->CallObjectMethod(*value, components_);
        if (clear_jni_error(env_)) {
            return std::nullopt;
        }
        const auto food = components ? env_->CallObjectMethod(components, component_value_, food_component_) : nullptr;
        if (clear_jni_error(env_)) {
            return std::nullopt;
        }
        excluded |= food != nullptr;
        splash = env_->IsInstanceOf(*value, splash_class_) != JNI_FALSE;
    } else {
        excluded |= env_->IsInstanceOf(*value, food_class_) != JNI_FALSE;
        const auto metadata = env_->CallIntMethod(stack, metadata_);
        if (clear_jni_error(env_)) {
            return std::nullopt;
        }
        splash = (metadata & 0x4000) != 0;
    }
    return Module39Item{id, *block, excluded, splash};
}

std::optional<Module39InventoryFrame> Module39InventoryHost::frame(bool prepare) const {
    Module39InventoryFrame result;
    if (!inventory_) {
        return result;
    }
    const LocalFrame refs(env_, 12);
    const auto selected = refs ? selected_slot() : std::nullopt;
    const auto main = selected ? slot(*selected) : std::nullopt;
    const auto selected_item = main ? item_kind(*main) : std::nullopt;
    if (!selected || !selected_item) {
        return std::nullopt;
    }
    result.available = true;
    result.selected_slot = *selected;
    result.selected = *selected_item;
    const auto version = modern_ ? Module39InventoryVersion::modern : Module39InventoryVersion::legacy;
    if (modern_ && selected_item->block == Module39BlockItem::other && !selected_item->excludes_offhand_by_type &&
        !selected_item->splash_potion && !module39_excludes_offhand_id(version, selected_item->registry_id)) {
        const auto stack = env_->CallObjectMethod(player_, offhand_);
        if (clear_jni_error(env_)) {
            return std::nullopt;
        }
        const auto value = item(stack);
        const auto kind = value ? block_kind(*value) : std::nullopt;
        if (!kind) {
            return std::nullopt;
        }
        result.offhand = *kind;
    }
    if (prepare && !module39_has_usable_block(version, result)) {
        for (std::size_t index = 0; index < result.hotbar.size(); ++index) {
            const LocalFrame entry(env_, 5);
            const auto stack = entry ? slot(static_cast<int32_t>(index)) : std::nullopt;
            const auto value = stack ? item(*stack) : std::nullopt;
            if (!value) {
                return std::nullopt;
            }
            const auto id = *value ? env_->CallStaticIntMethod(item_class_, item_id_, *value) : 0;
            if (clear_jni_error(env_)) {
                return std::nullopt;
            }
            const auto kind = id ? block_kind(*value) : std::optional{Module39BlockItem::other};
            if (!kind) {
                return std::nullopt;
            }
            result.hotbar[index] = *kind;
            if (*kind == Module39BlockItem::solid) {
                break;
            }
        }
    }
    return result;
}

}
