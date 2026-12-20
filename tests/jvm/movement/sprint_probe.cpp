#include "jvm/minecraft.hpp"
#include "jvm/movement/sprint_inputs.hpp"

namespace opendrip {

bool clear_jni_error(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

}

extern "C" JNIEXPORT jboolean JNICALL Java_SprintFixture_probe(
    JNIEnv* env, jclass, jboolean modern, jclass client, jobject player, jobject settings, jint action) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    std::optional<bool> frame_sprinting;
    Module35Inputs inputs(env, version, client, player, settings, &frame_sprinting);
    const auto host = inputs.host();
    Module35 module;
    switch (action) {
    case 0:
        module.phase_one(false, host);
        break;
    case 1:
        module.phase_one(true, host);
        break;
    case 2:
        if (!host.sprinting(host.context)) {
            return JNI_FALSE;
        }
        module.pause_for_secondary_attack(host);
        module.phase_one(false, host);
        module.phase_one(true, host);
        if (module.blocked_ticks() != 0) {
            return JNI_FALSE;
        }
        break;
    case 3: {
        const bool sprinting = host.sprinting(host.context);
        Module35Inputs next_consumer(env, version, client, player, settings, &frame_sprinting);
        module.phase_one(true, next_consumer.host());
        if (!frame_sprinting || *frame_sprinting != sprinting) {
            return JNI_FALSE;
        }
        break;
    }
    case 4:
        module.deactivate(host);
        break;
    default:
        return JNI_FALSE;
    }
    return env->ExceptionCheck() ? JNI_FALSE : JNI_TRUE;
}
