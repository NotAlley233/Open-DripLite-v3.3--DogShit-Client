#include "jvm/jni_objects.hpp"
#include "jvm/minecraft.hpp"
#include "jvm/utility/right_clicker_inputs.hpp"
#include "modules/utility/right_clicker.hpp"

#include <array>

namespace opendrip {

bool clear_jni_error(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

}

extern "C" JNIEXPORT jintArray JNICALL Java_RightClickerFixture_probe(
    JNIEnv* env, jclass, jboolean modern, jclass client, jobject player, jboolean inventory, jboolean blocks_only) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    Module34Options options;
    options.blocks_only = blocks_only != JNI_FALSE;
    Module34Frame frame;
    frame.player_inventory = inventory != JNI_FALSE;
    read_module34_inputs(env, version, client, player, options, frame);
    if (env->ExceptionCheck()) {
        return nullptr;
    }
    const std::array<jint, 6> items{
        frame.has_selected_stack, frame.throwable, frame.wool, frame.block, frame.hotbar_full, frame.remaining_use_ticks,
    };
    const auto result = env->NewIntArray(static_cast<jsize>(items.size()));
    if (result) {
        env->SetIntArrayRegion(result, 0, static_cast<jsize>(items.size()), items.data());
    }
    return result;
}
