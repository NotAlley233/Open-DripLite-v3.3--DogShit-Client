#include "jvm/jni_objects.hpp"
#include "jvm/minecraft.hpp"
#include "jvm/utility/block_in_host.hpp"
#include "jvm/utility/block_in_keys.hpp"
#include "jvm/utility/block_in_runtime.hpp"
#include "jvm/world_entities.hpp"
#include "modules/utility/block_in.hpp"

#include <array>
#include <chrono>
#include <limits>
#include <thread>

namespace opendrip {

bool clear_jni_error(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

namespace {

struct CapturedEntities {
    JNIEnv* env;
    world_entities::WorldEntityFrame frame{};
    ~CapturedEntities() { frame.clear(env); }
};

struct Probe {
    static constexpr Module39Cell target{1, 66, 0};
    Module39Host host;
    Module39InventoryHost inventory;
    Module39Keys keys;
    bool modern;
    bool turn_succeeded = false;
    bool binding_succeeded = true;
    int restore_count = 0;
    int override_count = 0;
    int release_count = 0;
    uint32_t release_delay = 0;
};

Probe& probe(void* context) {
    return *static_cast<Probe*>(context);
}

}

}

extern "C" JNIEXPORT jintArray JNICALL Java_BlockInFixture_hotbarKeys(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject settings, jboolean input_filter) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    LocalFrame refs(env, 16);
    Module39Keys keys;
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    if (!refs || !keys.bind(env, version, client_type, settings)) {
        return nullptr;
    }
    const auto mode = input_filter ? HotbarKeyConversion::input_filter : HotbarKeyConversion::scan_code;
    const auto values = keys.hotbar_virtual_keys(mode);
    const auto count = static_cast<jsize>(values.size());
    const auto result = checked_jni(env, env->NewIntArray(count));
    if (!result) {
        return nullptr;
    }
    env->SetIntArrayRegion(result, 0, count, values.data());
    return clear_jni_error(env) ? nullptr : static_cast<jintArray>(refs.keep(result));
}

extern "C" JNIEXPORT jint JNICALL Java_BlockInFixture_exercise(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject client, jobject world, jobject player,
    jobject settings) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    const LocalFrame refs(env, 100);
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    CapturedEntities entities{env};
    Probe test{};
    test.modern = modern != JNI_FALSE;
    if (!refs || !entities.frame.capture(env, version, world) ||
        !test.host.bind(env, version, client_type, client, world, player, settings, entities.frame) ||
        !test.inventory.bind(env, version, client_type, player) ||
        !test.keys.bind(env, version, client_type, settings)) {
        return 1;
    }
    MouseSensitivityCache sensitivity;
    const auto frame = test.host.player_frame(0.25f, 0.1);
    if (!frame || !frame->on_ground || frame->view.angles.yaw != 10.0f || frame->view.angles.pitch != 5.0f ||
        frame->view.previous_position != TrajectoryPosition{0.25, 63.75, 0.25} ||
        frame->view.position != TrajectoryPosition{0.5, 64.0, 0.5} || test.host.sensitivity(sensitivity) != 0.5f ||
        test.host.eye_position(1.0f).value_or(TrajectoryPosition{})[1] != 64.0 + frame->view.eye_height) {
        return 2;
    }
    if (test.host.aim_ray({20.0f, 30.0f}, 4.5, -0.5f) || env->ExceptionCheck()) {
        return 3;
    }

    const Module39BlockQueries blocks{
        &test,
        [](void* context, Module39Cell cell) {
            const auto& fixture = probe(context);
            const auto key = fixture.host.block_key(cell);
            return key && module39_empty_block(fixture.modern, *key);
        },
        [](void* context, Module39Cell cell) {
            const auto& fixture = probe(context);
            const auto key = fixture.host.block_key(cell);
            return key && module39_bed_block(fixture.modern, *key);
        },
    };
    const Module39PhaseOneQueries targets{
        &test,
        [](void* context) { return probe(context).host.crosshair(); },
        [](void* context) { return probe(context).host.crosshair_face(); },
        [](void* context) { return probe(context).host.crosshair_point(); },
        [](void* context, double distance) { return probe(context).host.pick_cell(distance, 0.25f); },
        [](void* context) { return probe(context).host.pick_point(); },
        [](void* context) { return probe(context).host.eye_position(1.0f); },
        [](void* context, const Module39Target& target) { return probe(context).host.obstruction(target); },
    };
    const Module39InventoryAccess inventory{
        &test,
        [](void* context, bool prepare) { return probe(context).inventory.frame(prepare); },
        [](void* context) { return probe(context).inventory.selected_slot(); },
        [](void* context, int32_t slot) { return probe(context).inventory.select(slot); },
    };
    const Module39ActionHost actions{
        &test,
        [](void* context, Module39Angles angles, double distance, float partial) {
            return probe(context).host.aim_ray(angles, distance, partial);
        },
        [](void* context, float x, float y) {
            auto& fixture = probe(context);
            fixture.turn_succeeded = fixture.host.turn(x, y);
        },
        [](void* context, Module39Binding binding) { return probe(context).keys.binding_down(binding); },
        [](void* context, Module39Binding binding, bool down) {
            auto& fixture = probe(context);
            fixture.binding_succeeded &= fixture.keys.set_binding(binding, down);
        },
        [](void* context, Module39Binding binding) {
            auto& fixture = probe(context);
            ++fixture.restore_count;
            fixture.binding_succeeded &= fixture.keys.reconcile(binding);
        },
        [](void* context, Module39Binding, bool suppress) { probe(context).override_count += suppress ? 1 : -1; },
        [](void* context, uint32_t delay) {
            ++probe(context).release_count;
            probe(context).release_delay = delay;
        },
    };

    const auto hit = test.host.crosshair();
    if (hit.kind != Module39HitKind::block || hit.cell != Probe::target || test.host.crosshair_face() != 4 ||
        test.inventory.selected_slot() != 1) {
        return 4;
    }
    Module39 module{117};
    constexpr Module39Options options{0x77, false, true, true, 5.0f, 0, 0};
    module.sample_sensitivity(*test.host.sensitivity(sensitivity));
    if (module.key(options, options.activation_key, false, true) || module.blocks_axe_switch()) {
        return 5;
    }
    module.phase_one(options, frame->view, frame->on_ground, blocks, targets, inventory, actions);
    if (!module.blocks_axe_switch() || test.inventory.selected_slot() != 2 ||
        !module.key(options, 1, false, true) || test.restore_count != 5) {
        return 6;
    }
    module.phase_one(options, frame->view, frame->on_ground, blocks, targets, inventory, actions);
    module.phase_four(options, frame->view, actions);
    if (!test.turn_succeeded || test.override_count != 5 || test.release_count != 0) {
        return 7;
    }
    module.phase_one(options, frame->view, frame->on_ground, blocks, targets, inventory, actions);
    if (!test.keys.binding_down(Module39Binding::use) || test.release_count != 1 || test.release_delay != 50) {
        return 8;
    }
    module.reset(actions);
    if (module.blocks_axe_switch() || !test.keys.binding_down(Module39Binding::use) ||
        test.override_count != 0 || test.restore_count != 5 || !test.binding_succeeded) {
        return 9;
    }
    if (!test.keys.set_binding(Module39Binding::use, false) || test.keys.binding_down(Module39Binding::use)) {
        return 10;
    }
    const auto miss = test.host.pick_cell(4.5, 0.75f);
    if (miss != Module39Cell{-1, -1, -1} || test.host.pick_point() != TrajectoryPosition{} ||
        test.host.aim_ray({20.0f, 30.0f}, 4.5, 0.75f)) {
        return 11;
    }
    return 0;
}

extern "C" JNIEXPORT jint JNICALL Java_BlockInFixture_exerciseObstruction(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject client, jobject world,
    jobject player, jobject settings, jobject mutate) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    const LocalFrame refs(env, 64);
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    CapturedEntities entities{env};
    Module39Host host;
    if (!refs || !entities.frame.capture(env, version, world) ||
        !host.bind(env, version, client_type, client, world, player, settings, entities.frame)) {
        return 1;
    }
    constexpr Module39Target target{Probe::target, 4, {}};
    if (host.obstruction(target) != 1) {
        return 2;
    }
    const auto runnable = checked_jni(env, env->FindClass("java/lang/Runnable"));
    const auto run = runnable ? world_entities::get_method(env, runnable, "run", "()V") : nullptr;
    if (!run) {
        return 3;
    }
    env->CallVoidMethod(mutate, run);
    if (clear_jni_error(env) || host.obstruction(target) != 1) {
        return 4;
    }
    entities.frame.clear_derived(env);
    if (host.obstruction(target) != 2) {
        return 5;
    }
    return entities.frame.capture(env, version, world) && host.obstruction(target) == 0 ? 0 : 6;
}

extern "C" JNIEXPORT jint JNICALL Java_BlockInFixture_exerciseRuntime(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject client, jobject world, jobject player,
    jobject settings) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    const LocalFrame refs(env, 100);
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    CapturedEntities entities{env};
    Module39Keys keys;
    if (!refs || !entities.frame.capture(env, version, world) || !keys.bind(env, version, client_type, settings)) {
        return 1;
    }
    MouseSensitivityCache sensitivity;
    const auto sample = [&](Module39Runtime& runtime, bool allowed, Module39Stage stage, int32_t tick) {
        const LocalFrame frame_refs(env, 100);
        if (frame_refs) {
            runtime.sample(env, version, client_type, client, world, player, settings, sensitivity, entities.frame,
                           allowed, stage, tick, 0.1, nullptr, false, Module39InputContext{1, false});
        }
    };
    constexpr int32_t hotkey = 0x77;
    Module39Runtime runtime;
    runtime.configure(Module39Options{hotkey, false, false, true, 5.0f, 0, 0});
    if (runtime.key(hotkey, true, true) || runtime.blocks_axe_switch()) {
        return 2;
    }
    sample(runtime, true, Module39Stage::one, 1);
    if (runtime.blocks_axe_switch() || runtime.key(hotkey, false, true)) {
        return 3;
    }
    sample(runtime, false, Module39Stage::one, 2);
    sample(runtime, true, Module39Stage::one, 3);
    if (runtime.blocks_axe_switch() || runtime.key(hotkey, false, true)) {
        return 4;
    }
    sample(runtime, true, Module39Stage::one, 4);
    sample(runtime, true, Module39Stage::one, 5);
    if (!runtime.blocks_axe_switch() || !runtime.key('W', false, true) || runtime.key('W', true, false)) {
        return 5;
    }
    sample(runtime, true, Module39Stage::four, 5);
    sample(runtime, true, Module39Stage::one, 5);
    if (keys.binding_down(Module39Binding::use)) {
        return 6;
    }
    sample(runtime, true, Module39Stage::one, 6);
    if (!keys.binding_down(Module39Binding::use)) {
        return 7;
    }
    runtime.configure(std::nullopt);
    std::this_thread::sleep_for(std::chrono::milliseconds(65));
    sample(runtime, true, Module39Stage::four, 6);
    if (keys.binding_down(Module39Binding::use) || runtime.needs_service() || runtime.blocks_axe_switch() ||
        runtime.key('W', false, true) || env->ExceptionCheck()) {
        return 8;
    }
    return 0;
}

extern "C" JNIEXPORT jint JNICALL Java_BlockInFixture_exerciseInventoryRelease(
    JNIEnv* env, jclass, jclass client_type, jobject client, jobject world, jobject player, jobject settings,
    jobject key) {
    opendrip::set_host_mapping(opendrip::HostMapping::modern_notch);
    using namespace opendrip;
    constexpr auto version = GameVersion::modern;
    constexpr auto inventory = Module39Binding::inventory;
    constexpr auto slot = static_cast<int32_t>(inventory);
    constexpr auto future = std::numeric_limits<uint64_t>::max();
    const LocalFrame refs(env, 32);
    const auto key_type = refs ? checked_jni(env, env->GetObjectClass(key)) : nullptr;
    const auto click_count = key_type ? checked_jni(env, env->GetFieldID(key_type, "q", "I")) : nullptr;
    world_entities::WorldEntityFrame entities;
    Module39Keys keys;
    if (!click_count || !keys.bind(env, version, client_type, settings)) {
        return 1;
    }
    const auto clicks_are = [&](jint expected) {
        const auto clicks = env->GetIntField(key, click_count);
        return !clear_jni_error(env) && clicks == expected;
    };
    MouseSensitivityCache sensitivity;
    const auto sample = [&](Module39Runtime& runtime, bool allowed, bool stopping) {
        const LocalFrame frame_refs(env, 64);
        if (frame_refs) {
            runtime.sample(env, version, client_type, client, world, player, settings, sensitivity, entities, allowed,
                           Module39Stage::four, std::nullopt, 0.0, nullptr, stopping,
                           Module39InputContext{stopping ? 0U : 1U, false}, false);
        }
    };
    for (jint round = 1; round <= 2; ++round) {
        Module39Runtime runtime;
        if (!runtime.scheduled_bindings().enqueue({0, slot, true}) ||
            !runtime.scheduled_bindings().enqueue({future, slot, false})) {
            return 2;
        }
        sample(runtime, true, false);
        if (!keys.binding_down(inventory) || !clicks_are(round) || !runtime.has_pending_input()) {
            return 3;
        }
        sample(runtime, false, round == 2);
        if (keys.binding_down(inventory) || !clicks_are(round) || runtime.has_pending_input()) {
            return round == 1 ? 4 : 5;
        }
    }
    return 0;
}
