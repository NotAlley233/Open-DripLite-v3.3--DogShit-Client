#include "jvm/utility/auto_item_hold_inputs.hpp"
#include "jvm/jni_objects.hpp"
#include "jvm/minecraft.hpp"

namespace opendrip {

bool clear_jni_error(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

}

extern "C" JNIEXPORT jint JNICALL Java_AutoItemHoldFixture_probe(
    JNIEnv* env, jclass, jboolean modern, jboolean held, jfloat yaw, jclass client_type, jobject player) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    using Action = BlockingAxeHoldAction;
    const LocalFrame refs(env, 32);
    if (!refs) {
        return 1;
    }
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    BlockingAxeHoldInputs inputs(env, version, client_type, player);
    if (!inputs.inventory_available() || inputs.eligible() != (held != JNI_FALSE)) {
        return 2;
    }
    const auto ages = inputs.ages();
    if (!ages || ages->current != 42 || ages->last_attack != 41) {
        return 3;
    }
    const auto aim = inputs.aim();
    if (!aim || aim->player_x != 0.5 || aim->player_z != 0.5 || aim->target_x != 2.5 ||
        aim->target_z != 0.5 || aim->target_yaw != yaw) {
        return 4;
    }
    BlockingAxeHold hold;
    const auto queries = inputs.queries();
    const bool should_press = held && yaw >= 15.0f;
    if (hold.step(150, queries) != (should_press ? Action::down : Action::none)) {
        return 5;
    }
    if (!should_press) {
        return env->ExceptionCheck() ? 6 : 0;
    }
    const auto player_type = checked_jni(env, env->GetObjectClass(player));
    const auto age = player_type ? checked_jni(env, env->GetFieldID(player_type, modern ? "af" : "W", "I")) : nullptr;
    if (!age) {
        return 7;
    }
    for (jint current = 43; current <= 45; ++current) {
        env->SetIntField(player, age, current);
        if (env->ExceptionCheck() || hold.step(150, queries) != (current == 45 ? Action::up : Action::none)) {
            return 8;
        }
    }
    return hold.step(150, queries) == Action::none && !env->ExceptionCheck() ? 0 : 9;
}
