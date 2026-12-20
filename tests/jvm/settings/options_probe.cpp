#include "jvm/minecraft.hpp"
#include "jvm/settings/options_inputs.hpp"
#include "jvm/utility/client_mining.hpp"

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

extern "C" JNIEXPORT jintArray JNICALL Java_OptionsFixture_probe(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject client, jobject player,
    jint toggles, jboolean interactable, jboolean physical, jint tracked, jboolean latched) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    struct Buttons {
        bool down;
        jint event = 0;
    } buttons{physical != JNI_FALSE};
    Module28 state(tracked, latched != JNI_FALSE);
    Module28Inputs inputs(env, modern ? GameVersion::modern : GameVersion::legacy, client_type, client, player);
    const auto host = inputs.host({&buttons,
        [](void* context, bool pressed) { static_cast<Buttons*>(context)->event = pressed ? 2 : 1; return true; },
        [](void* context) { return static_cast<Buttons*>(context)->down; },
    });
    state.phase_one(modern ? 54 : 15, interactable != JNI_FALSE,
                    {bool(toggles & 1), bool(toggles & 2), bool(toggles & 4)}, host);
    const std::array<jint, 3> values{state.tracked_slot(), state.right_latched(), buttons.event};
    const auto result = env->NewIntArray(static_cast<jsize>(values.size()));
    if (result) {
        env->SetIntArrayRegion(result, 0, static_cast<jsize>(values.size()), values.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_OptionsFixture_sharedCache(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject client, jobject player) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    const auto player_type = checked_jni(env, env->GetObjectClass(player));
    const auto ticks = player_type ? world_entities::get_field(env, player_type, "remainingUse", "I") : nullptr;
    const auto controller = client_mining::bind(env, version, client_type, client);
    if (!ticks || !controller.field) {
        return nullptr;
    }

    world_entities::EntitySample player_sample(player);
    std::optional<bool> mining;
    Module28Inputs options(env, version, client_type, client, player, &player_sample, &mining);
    InteractionDelayInputs delays(env, version, client_type, client, player, nullptr, &player_sample);
    const auto host = options.host({});
    const auto food_ticks = [&] {
        const auto food = host.read_selected_food(host.context);
        return food && food->food ? food->remaining_use_ticks : -100;
    };
    const auto mining_state = [&] { return read_client_mining(env, version, client_type, client, &mining); };

    const auto original_ticks = env->GetIntField(player, ticks);
    const auto original_mining = env->GetBooleanField(controller.controller, controller.field);
    std::array<jint, 13> values{};
    env->SetIntField(player, ticks, -1);
    values[0] = food_ticks();
    env->SetIntField(player, ticks, 0);
    values[1] = delays.read_item_use_ticks();
    env->SetIntField(player, ticks, -2);
    values[2] = food_ticks();
    player_sample.clear_derived(env);
    values[3] = delays.read_item_use_ticks();
    player_sample = world_entities::EntitySample(player);
    values[4] = food_ticks();
    env->SetIntField(player, ticks, 6);
    values[5] = delays.read_item_use_ticks();
    player_sample = world_entities::EntitySample(player);
    values[6] = delays.read_item_use_ticks();

    env->SetBooleanField(controller.controller, controller.field, JNI_TRUE);
    values[7] = mining_state();
    host.cancel_block_break(host.context);
    values[8] = env->GetBooleanField(controller.controller, controller.field);
    env->SetBooleanField(controller.controller, controller.field, JNI_TRUE);
    values[9] = mining_state();
    mining.reset();
    values[10] = mining_state();
    Module28Inputs missing_client(env, version, client_type, nullptr, player, &player_sample, &mining);
    const auto missing_host = missing_client.host({});
    missing_host.cancel_block_break(missing_host.context);
    values[11] = env->GetBooleanField(controller.controller, controller.field);
    values[12] = mining_state();

    env->SetIntField(player, ticks, original_ticks);
    env->SetBooleanField(controller.controller, controller.field, original_mining);
    const auto result = env->NewIntArray(static_cast<jsize>(values.size()));
    if (result) {
        env->SetIntArrayRegion(result, 0, static_cast<jsize>(values.size()), values.data());
    }
    return result;
}
