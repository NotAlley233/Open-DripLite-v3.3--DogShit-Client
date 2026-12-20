#include "../host_names.hpp"
#include "item_esp_inputs.hpp"

#include "../world_entities.hpp"

#include <algorithm>

namespace opendrip {
namespace {

using namespace world_entities;

struct DroppedItemProfile {
    const char* entity_type;
    const char* stack_type;
    const char* stack_descriptor;
    const char* count;
    const char* age;
    const char* phase;
    const char* item_type;
    const char* item_method;
    const char* item_descriptor;
    const char* item_id;
    const char* item_id_descriptor;
    const char* bounds_type;
    const char* bounds;
    const char* bounds_descriptor;
    const char* bow_type;
    const char* axe_type;
    std::array<const char*, 3> weapon_types;
};

constexpr DroppedItemProfile legacy_profile{
    "uz", "zx", "()Lzx;", "b", "c", "a", "zw", "b", "()Lzw;", "b", "(Lzw;)I",
    "aug", "f", "Laug;", "yt", "yl", {"aay", nullptr, nullptr}};
constexpr DroppedItemProfile modern_profile{
    "cld", "cwq", "()Lcwq;", "n", "h", "b", "cwm", "h", "()Lcwm;", "a", "(Lcwm;)I",
    "faw", "aC", "Lfaw;", "cva", "cus", {"cye", "cyj", "cxc"}};

struct DroppedItemFields {
    jclass dropped_type = nullptr;
    jclass item_type = nullptr;
    jclass bow_type = nullptr;
    std::array<jclass, 4> weapon_types{};
    jmethodID stack = nullptr;
    jmethodID item = nullptr;
    jmethodID id = nullptr;
    jfieldID count = nullptr;
    jfieldID phase = nullptr;
    jfieldID age = nullptr;
    jfieldID bounds = nullptr;
    CoordinateFields bounds_min{}, bounds_max{};

    bool bind(JNIEnv* env, const JniClassLookup& lookup, const DroppedItemProfile& profile,
              jclass entity_type, bool allow_axe) {
        dropped_type = lookup.find(profile.entity_type);
        const auto stack_type = lookup.find(profile.stack_type);
        const auto bounds_type = lookup.find(profile.bounds_type);
        if (!dropped_type || !stack_type || !bounds_type) {
            return false;
        }
        stack = get_method(env, dropped_type, "l", profile.stack_descriptor);
        bounds = get_field(env, entity_type, profile.bounds, profile.bounds_descriptor);
        if (!stack || !bounds || !bind_axes(env, bounds_type, {"a", "b", "c"}, bounds_min) ||
            !bind_axes(env, bounds_type, {"d", "e", "f"}, bounds_max)) {
            return false;
        }

        count = get_field(env, stack_type, profile.count, "I");
        phase = get_field(env, dropped_type, profile.phase, "F");
        age = get_field(env, dropped_type, profile.age, "I");
        item_type = lookup.find(profile.item_type);
        if (item_type) {
            item = get_method(env, stack_type, profile.item_method, profile.item_descriptor);
            id = checked_jni(env, host_get_static_method_id(env, item_type, profile.item_id, profile.item_id_descriptor));
            bow_type = lookup.find(profile.bow_type);
            for (std::size_t index = 0; index < profile.weapon_types.size(); ++index) {
                if (profile.weapon_types[index]) {
                    weapon_types[index] = lookup.find(profile.weapon_types[index]);
                }
            }
            if (allow_axe) {
                weapon_types.back() = lookup.find(profile.axe_type);
            }
        }
        return true;
    }

    bool read_amount(JNIEnv* env, DroppedItemStack& object, DroppedItemSample& sample) const {
        if (count) {
            if (object.amount == -1) {
                const auto amount = env->GetIntField(object.stack, count);
                if (clear_jni_error(env)) {
                    return false;
                }
                object.amount = amount;
            }
            sample.amount = object.amount;
        }
        return true;
    }

    bool read_id(JNIEnv* env, DroppedItemStack& object, DroppedItemSample& sample) const {
        if (id && object.item && object.id == -1) {
            const auto item_id = env->CallStaticIntMethod(item_type, id, object.item);
            if (clear_jni_error(env)) {
                return false;
            }
            object.id = item_id;
        }
        sample.item_id = object.id;
        return true;
    }

    bool read_material_category(JNIEnv* env, DroppedItemStack& object, DroppedItemSample& sample,
                                const DroppedItemClassifier& classifier) const {
        constexpr auto material_count = static_cast<std::size_t>(DroppedItemCategory::weapons);
        for (std::size_t index = 0; index < material_count; ++index) {
            if (!read_id(env, object, sample)) {
                return false;
            }
            if (sample.item_id == -1) {
                continue;
            }
            // Earlier material checks may already have seen the retry sentinel.
            const auto material = classifier.material(sample.item_id);
            if (material && static_cast<std::size_t>(*material) >= index) {
                sample.selected_category = *material;
            }
            break;
        }
        return true;
    }

    bool read_classification(JNIEnv* env, DroppedItemStack& object, DroppedItemSample& sample,
                             const DroppedItemClassifier* classifier) const {
        if (!item) {
            return true;
        }
        const auto prototype = read_cached_reference(env, object.item, [&] {
            return env->CallObjectMethod(object.stack, item);
        });
        if (!prototype) {
            return false;
        }
        if (*prototype) {
            if (classifier ? !read_material_category(env, object, sample, *classifier)
                           : !read_id(env, object, sample)) {
                return false;
            }
            if (sample.selected_category) {
                return true;
            }
            if (!object.weapon) {
                object.weapon = std::any_of(weapon_types.begin(), weapon_types.end(), [&](jclass type) {
                    return type && env->IsInstanceOf(*prototype, type);
                });
            }
            sample.weapon = *object.weapon;
            if (classifier && sample.weapon) {
                return true;
            }
            if (!object.bow) {
                object.bow = bow_type && env->IsInstanceOf(*prototype, bow_type);
            }
            sample.bow = *object.bow;
        }
        return true;
    }

    bool read_bounds(JNIEnv* env, EntitySample& entity, jobject box, DroppedItemSample& sample) const {
        return entity.dropped_box_corner(env, box, bounds_min, false, sample.bounds_min) &&
               entity.dropped_box_corner(env, box, bounds_max, true, sample.bounds_max);
    }

    bool read_motion(JNIEnv* env, EntitySample& entity, DroppedItemSample& sample) const {
        if (age) {
            const auto value = entity.counter(EntityCounter::dropped_age, [&] {
                const auto result = env->GetIntField(entity.entity, age);
                return clear_jni_error(env) ? std::nullopt : std::optional(result);
            });
            if (!value) {
                return false;
            }
            sample.age = *value;
        }
        if (phase) {
            sample.phase = env->GetFloatField(entity.entity, phase);
            if (clear_jni_error(env)) {
                return false;
            }
        }
        return true;
    }
};

}

bool read_dropped_item_inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
                              bool allow_axe, std::vector<DroppedItemSample>& items, WorldEntityFrame* entities,
                              const DroppedItemRange& range, const DroppedItemCategories* categories) {
    items.clear();
    if (!env || !client_type || !world || env->ExceptionCheck()) {
        return false;
    }
    const LocalFrame frame(env, 24);
    if (!frame) {
        return false;
    }
    const auto& profile = version == GameVersion::legacy ? legacy_profile : modern_profile;
    const auto& entity = entity_profile(version);
    const JniClassLookup lookup(env, client_type);
    const auto entity_type = lookup.find(entity.entity_type);
    DroppedItemFields fields;
    Coordinates coordinates;
    if (!entity_type || !fields.bind(env, lookup, profile, entity_type, allow_axe) ||
        !coordinates.bind(env, lookup, entity_type, entity)) {
        return false;
    }
    const DroppedItemClassifier classifier(host_selection());
    const auto append = [&](EntitySample& host) {
        const auto dropped = host.flag(EntityFlag::dropped_item, [&] {
            return env->IsInstanceOf(host.entity, fields.dropped_type) == JNI_TRUE;
        });
        if (!dropped.value_or(false)) {
            return true;
        }
        const auto stack = host.dropped_stack(env, fields.stack);
        if (!stack) {
            return false;
        }
        if (!*stack) {
            return true;
        }
        DroppedItemSample sample;
        if (!host.current(env, coordinates, sample.position)) {
            return false;
        }
        if (range.excludes(sample.position)) {
            return true;
        }
        if (categories) {
            if (!fields.read_classification(env, **stack, sample, &classifier)) {
                return false;
            }
            if (!sample.selected_category) {
                sample.selected_category = sample.weapon || sample.bow ? DroppedItemCategory::weapons
                                                                       : DroppedItemCategory::other;
            }
            const auto category = static_cast<std::size_t>(*sample.selected_category);
            if (!(*categories)[category].enabled) {
                return true;
            }
        }
        const auto bounds = host.bounding_box(env, fields.bounds);
        if (!bounds) {
            return false;
        }
        if (!*bounds) {
            return true;
        }
        if (!fields.read_bounds(env, host, *bounds, sample) ||
            !fields.read_amount(env, **stack, sample) ||
            (!categories && !fields.read_classification(env, **stack, sample, nullptr)) ||
            !fields.read_motion(env, host, sample) ||
            !host.previous(env, coordinates, sample.previous_position) ||
            (categories && !fields.read_id(env, **stack, sample))) {
            return false;
        }
        items.push_back(sample);
        return true;
    };
    const auto append_transient = [&](EntitySample& host) {
        struct References {
            JNIEnv* env;
            EntitySample& sample;
            ~References() { sample.clear_derived(env); }
        } references{env, host};
        return append(host);
    };
    const bool sampled = entities ? entities->visit(env, append, EntityGroup::other)
                                  : visit_world_entities(env, version, world, nullptr, append_transient);
    if (!sampled) {
        items.clear();
    }
    return sampled;
}

}
