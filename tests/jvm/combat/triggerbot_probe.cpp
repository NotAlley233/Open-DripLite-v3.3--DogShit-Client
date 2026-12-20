#include "jvm/minecraft.hpp"
#include "jvm/combat/triggerbot_inputs.hpp"
#include "jvm/world_entities.hpp"

namespace opendrip {

// Supply the standard JNI exception check without linking the runtime adapter.
bool clear_jni_error(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

}

extern "C" JNIEXPORT jint JNICALL Java_TriggerbotFixture_sampleCaptured(
    JNIEnv* env, jclass, jboolean modern, jclass client, jobject world, jobject player, jint flags, jobject mutate) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    SecondaryAssociationSelectionOptions options;
    options.living_entities = (flags & 1) != 0;
    options.exclude_listed = (flags & 2) != 0;
    HudRadarRosterState roster;
    roster.members.set("Listed", true);
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    world_entities::WorldEntityFrame entities;
    if (!entities.capture(env, version, world)) {
        return -2;
    }
    if (mutate) {
        const auto type = env->GetObjectClass(mutate);
        const auto run = type ? env->GetMethodID(type, "run", "()V") : nullptr;
        if (run) {
            env->CallVoidMethod(mutate, run);
        }
        if (clear_jni_error(env) || !run) {
            entities.clear(env);
            return -2;
        }
    }
    const auto result = read_secondary_association_selection(env, version, client, entities, player, options, {},
                                                            roster, nullptr);
    entities.clear(env);
    return result ? result->candidate_id.value_or(-1) : -2;
}
