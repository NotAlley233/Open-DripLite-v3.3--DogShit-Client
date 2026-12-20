#include "jvm/visual/item_esp_inputs.hpp"
#include "jvm/world_entities.hpp"

#include <limits>

namespace opendrip {

bool clear_jni_error(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

}

namespace {

using namespace opendrip;

jdoubleArray pack(JNIEnv* env, const std::vector<DroppedItemSample>& items) {
    std::vector<jdouble> values;
    values.reserve(items.size() * 18);
    for (const auto& item : items) {
        for (const auto& axes : {item.bounds_min, item.bounds_max, item.position, item.previous_position}) {
            values.insert(values.end(), axes.begin(), axes.end());
        }
        values.insert(values.end(), {static_cast<jdouble>(item.item_id), static_cast<jdouble>(item.amount),
                                     static_cast<jdouble>(item.age), item.phase, item.weapon ? 1.0 : 0.0,
                                     item.bow ? 1.0 : 0.0});
    }
    const auto size = static_cast<jsize>(values.size());
    const auto result = env->NewDoubleArray(size);
    if (result && size != 0) {
        env->SetDoubleArrayRegion(result, 0, size, values.data());
    }
    return result;
}

}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_ItemEspInputsFixture_sample(
    JNIEnv* env, jclass, jboolean modern, jclass client, jobject world, jboolean allow_axes) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    std::vector<DroppedItemSample> items(1);
    if (!read_dropped_item_inputs(env, version, client, world, allow_axes, items)) {
        return items.empty() ? nullptr : env->NewDoubleArray(0);
    }
    return pack(env, items);
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_ItemEspInputsFixture_sampleInRange(
    JNIEnv* env, jclass, jboolean modern, jclass client, jobject world, jint range, jdouble x, jdouble y, jdouble z) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    world_entities::WorldEntityFrame frame;
    if (!frame.capture(env, version, world)) {
        return nullptr;
    }
    std::vector<DroppedItemSample> items;
    const bool sampled = read_dropped_item_inputs(env, version, client, world, false, items, &frame, {range, {x, y, z}});
    frame.clear(env);
    return sampled ? pack(env, items) : nullptr;
}

extern "C" JNIEXPORT jintArray JNICALL Java_ItemEspInputsFixture_sampleGrouping(
    JNIEnv* env, jclass, jboolean modern, jclass client, jobject world, jint category_mask) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    DroppedItemConfig config;
    for (std::size_t index = 0; index < config.categories.size(); ++index) {
        config.categories[index].enabled = (static_cast<unsigned>(category_mask) & (1u << index)) != 0;
    }
    config.categories[static_cast<std::size_t>(DroppedItemCategory::emerald)].rgb = {0, 1, 0};
    config.categories[static_cast<std::size_t>(DroppedItemCategory::other)].rgb = {1.25f, -0.25f, 0.75f};
    std::vector<DroppedItemSample> items;
    if (!read_dropped_item_inputs(env, version, client, world, false, items, nullptr, {}, &config.categories)) {
        return nullptr;
    }
    DroppedItems dropped;
    dropped.update(1, modern ? 54 : 15, {}, items, config);
    std::vector<jint> values;
    values.reserve(dropped.records().size() * 2);
    for (const auto& record : dropped.records()) {
        values.push_back(record.grouping_id);
        values.push_back(static_cast<jint>(record.label_color));
    }
    const auto count = static_cast<jsize>(values.size());
    const auto result = env->NewIntArray(count);
    if (result && count != 0) {
        env->SetIntArrayRegion(result, 0, count, values.data());
    }
    return result;
}

extern "C" JNIEXPORT jobjectArray JNICALL Java_ItemEspInputsFixture_sampleCached(
    JNIEnv* env, jclass, jboolean modern, jclass client, jobject world, jobject change, jint disabled_category) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    const auto consumer = checked_jni(env, env->GetObjectClass(change));
    const auto accept = consumer ? world_entities::get_method(env, consumer, "accept", "(I)V") : nullptr;
    const auto row_type = checked_jni(env, env->FindClass("[D"));
    constexpr jint samples = 4;
    auto result = row_type ? checked_jni(env, env->NewObjectArray(samples, row_type, nullptr)) : nullptr;
    if (!accept || !result) {
        return nullptr;
    }

    world_entities::WorldEntityFrame frame;
    std::vector<DroppedItemSample> items;
    DroppedItemCategories categories;
    for (auto& category : categories) {
        category.enabled = true;
    }
    const bool filters_categories = disabled_category >= 0 &&
                                    static_cast<std::size_t>(disabled_category) < categories.size();
    for (jint step = 0; step < samples; ++step) {
        env->CallVoidMethod(change, accept, step);
        if (env->ExceptionCheck() ||
            ((step == 0 || step == 3) && !frame.capture(env, version, world))) {
            result = nullptr;
            break;
        }
        if (step == 2) {
            frame.clear_derived(env);
        }
        if (filters_categories) {
            categories[disabled_category].enabled = step != 0;
        }
        if (!read_dropped_item_inputs(env, version, client, world, false, items, &frame, {},
                                      filters_categories ? &categories : nullptr)) {
            result = nullptr;
            break;
        }
        const auto row = checked_jni(env, pack(env, items));
        if (!row) {
            result = nullptr;
            break;
        }
        env->SetObjectArrayElement(result, step, row);
        env->DeleteLocalRef(row);
        if (env->ExceptionCheck()) {
            result = nullptr;
            break;
        }
    }
    frame.clear(env);
    return result;
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_ItemEspInputsFixture_sampleVelocity(
    JNIEnv* env, jclass, jboolean modern, jclass client, jobject entity, jobject change) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace world_entities;

    const auto& profile = entity_profile(modern ? GameVersion::modern : GameVersion::legacy);
    const auto consumer = checked_jni(env, env->GetObjectClass(change));
    const auto accept = consumer ? get_method(env, consumer, "accept", "(I)V") : nullptr;
    const JniClassLookup lookup(env, client);
    const auto entity_type = lookup.find(profile.entity_type);
    Velocities velocities;
    if (!accept || !entity_type || !velocities.bind(env, lookup, entity_type, profile)) {
        return nullptr;
    }

    EntitySample sample(entity);
    std::array<jdouble, 9> values;
    for (jint step = 0; step < 3; ++step) {
        env->CallVoidMethod(change, accept, step);
        if (env->ExceptionCheck()) {
            return nullptr;
        }
        if (step == 1) {
            sample.clear_derived(env);
        } else if (step == 2) {
            sample = EntitySample(entity);
        }
        std::array<double, 3> velocity;
        if (!sample.velocity(env, velocities, velocity)) {
            return nullptr;
        }
        for (std::size_t axis = 0; axis < velocity.size(); ++axis) {
            values[static_cast<std::size_t>(step) * velocity.size() + axis] = velocity[axis];
        }
    }

    const auto result = checked_jni(env, env->NewDoubleArray(static_cast<jsize>(values.size())));
    if (result) {
        env->SetDoubleArrayRegion(result, 0, static_cast<jsize>(values.size()), values.data());
    }
    return result;
}

extern "C" JNIEXPORT jfloat JNICALL Java_ItemEspInputsFixture_sampleHeight(
    JNIEnv* env, jclass, jboolean modern, jclass client, jobject entity) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    const JniClassLookup lookup(env, client);
    const auto type = checked_jni(env, env->GetObjectClass(entity));
    if (!type) {
        return std::numeric_limits<jfloat>::quiet_NaN();
    }
    return world_entities::BodyHeight(env, lookup, type, modern == JNI_FALSE).read(env, entity)
        .value_or(std::numeric_limits<jfloat>::quiet_NaN());
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_ItemEspInputsFixture_sampleLabelCaches(
    JNIEnv* env, jclass, jboolean modern, jclass client, jobject player, jobject change) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace world_entities;

    const auto consumer = checked_jni(env, env->GetObjectClass(change));
    const auto accept = consumer ? get_method(env, consumer, "accept", "(I)V") : nullptr;
    const auto type = checked_jni(env, env->GetObjectClass(player));
    if (!accept || !type) {
        return nullptr;
    }
    const JniClassLookup lookup(env, client);
    const bool legacy = modern == JNI_FALSE;
    const BodyHeight height(env, lookup, type, legacy);
    EntitySample sample(player);
    constexpr jint steps = 6;
    std::array<jdouble, steps * 2> values{};
    bool success = true;
    for (jint step = 0; step < steps; ++step) {
        env->CallVoidMethod(change, accept, step);
        if (env->ExceptionCheck()) {
            success = false;
            break;
        }
        if (step == 3) {
            sample.clear_derived(env);
        } else if (step == 5) {
            sample.clear_references(env);
            sample = EntitySample(player);
        }
        const auto body = sample.body_height([&] { return height.read(env, player); });
        const auto score = sample.below_name_score(env, lookup, type, legacy);
        if (!body || !score) {
            success = false;
            break;
        }
        values[static_cast<std::size_t>(step) * 2] = *body;
        values[static_cast<std::size_t>(step) * 2 + 1] = *score ? 1.0 : 0.0;
    }
    sample.clear_references(env);
    if (!success) {
        return nullptr;
    }
    const auto result = checked_jni(env, env->NewDoubleArray(static_cast<jsize>(values.size())));
    if (result) {
        env->SetDoubleArrayRegion(result, 0, static_cast<jsize>(values.size()), values.data());
    }
    return result;
}

extern "C" JNIEXPORT jobjectArray JNICALL Java_ItemEspInputsFixture_sampleProfileNames(
    JNIEnv* env, jclass, jboolean modern, jobject player, jobject change) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace world_entities;

    const auto consumer = checked_jni(env, env->GetObjectClass(change));
    const auto accept = consumer ? get_method(env, consumer, "accept", "(I)V") : nullptr;
    const auto type = checked_jni(env, env->GetObjectClass(player));
    const auto method = type ? get_method(env, type, modern ? "cI" : "e_", "()Ljava/lang/String;") : nullptr;
    const auto string = checked_jni(env, env->FindClass("java/lang/String"));
    if (!accept || !method || !string) {
        return nullptr;
    }
    constexpr jint steps = 6;
    const auto result = checked_jni(env, env->NewObjectArray(steps, string, nullptr));
    if (!result) {
        return nullptr;
    }
    EntitySample sample(player);
    for (jint step = 0; step < steps; ++step) {
        env->CallVoidMethod(change, accept, step);
        if (env->ExceptionCheck()) {
            return nullptr;
        }
        if (step == 3) {
            sample.clear_derived(env);
        } else if (step == 4) {
            sample = EntitySample(player);
        }
        const std::string* name = nullptr;
        if (!sample.profile_name(env, method, name)) {
            return nullptr;
        }
        if (name) {
            const auto value = checked_jni(env, env->NewStringUTF(name->c_str()));
            if (!value) {
                return nullptr;
            }
            env->SetObjectArrayElement(result, step, value);
            if (env->ExceptionCheck()) {
                return nullptr;
            }
        }
    }
    return result;
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_ItemEspInputsFixture_sampleHealthCaches(
    JNIEnv* env, jclass, jboolean modern, jobject player, jobject change) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace world_entities;

    const auto consumer = checked_jni(env, env->GetObjectClass(change));
    const auto accept = consumer ? get_method(env, consumer, "accept", "(I)V") : nullptr;
    const auto type = checked_jni(env, env->GetObjectClass(player));
    if (!accept || !type) {
        return nullptr;
    }
    const auto max_health = get_method(env, type, modern ? "eS" : "bu", "()F");
    const auto absorption = get_method(env, type, modern ? "fw" : "bN", "()F");
    EntityVitality vitality;
    if (!max_health || !absorption || !vitality.bind(env, modern ? GameVersion::modern : GameVersion::legacy, type, type)) {
        return nullptr;
    }
    constexpr jint steps = 7;
    std::array<jdouble, steps * 3> values{};
    EntitySample sample(player);
    for (jint step = 0; step < steps; ++step) {
        env->CallVoidMethod(change, accept, step);
        if (env->ExceptionCheck()) {
            return nullptr;
        }
        if (step == 2) {
            sample.clear_derived(env);
        } else if (step == 3 || step == 4 || step == 6) {
            sample = EntitySample(player);
        }
        const auto extra = sample.absorption(env, step == 6 ? nullptr : absorption);
        const auto current = sample.health(env, vitality);
        const auto maximum = sample.maximum_health(env, step == 6 ? nullptr : max_health);
        if (!extra || !current || !maximum) {
            return nullptr;
        }
        const auto index = static_cast<std::size_t>(step) * 3;
        values[index] = *current;
        values[index + 1] = *maximum;
        values[index + 2] = *extra;
    }
    const auto size = static_cast<jsize>(values.size());
    const auto result = checked_jni(env, env->NewDoubleArray(size));
    if (result) {
        env->SetDoubleArrayRegion(result, 0, size, values.data());
    }
    return result;
}
