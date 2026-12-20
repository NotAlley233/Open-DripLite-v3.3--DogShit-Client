#include "jvm/utility/auto_item_selection_inputs.hpp"
#include "jvm/jni_objects.hpp"
#include "jvm/minecraft.hpp"
#include "jvm/settings/friends_target.hpp"

namespace opendrip {

bool clear_jni_error(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

}

extern "C" JNIEXPORT jint JNICALL Java_AutoItemSelectionFixture_probe(
    JNIEnv* env, jclass, jboolean modern, jboolean tool, jclass client_type, jobject client, jobject world,
    jobject player) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    const LocalFrame refs(env, 100);
    if (!refs) {
        return 1;
    }
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    BlockingAxeSelectionInputs inputs(env, version, client_type, client, world, player);
    const auto inventory = inputs.inventory();
    if (!inventory || inventory->selected_slot != 7) {
        return 2;
    }
    BlockingAxeSelection selection;
    const auto queries = inputs.queries();
    const BlockingAxeSelectionOptions options{!tool, tool != JNI_FALSE, tool != JNI_FALSE, 2};
    if (tool) {
        if (!inputs.crouching() || !inputs.mining()) {
            return 3;
        }
        const auto bar = inputs.tools();
        if (!bar || !(*bar)[3] || !(*bar)[5] ||
            (*bar)[3]->speed != 4.0f || (*bar)[3]->efficiency != 2 ||
            (*bar)[5]->speed != 8.0f || (*bar)[5]->efficiency != 0) {
            return 4;
        }
        if (selection.step(options, queries).slot >= 0) {
            return 5;
        }
    } else {
        const auto bar = inputs.weapons();
        if (bar[1] || !bar[2] || !bar[4] || !bar[6] || bar[2]->damage != 6.0f || bar[2]->sharpness != 2 ||
            bar[4]->damage != 7.25f || bar[4]->sharpness != 1 || bar[6]->damage != 3.0f) {
            return 6;
        }
        if (selection.step(options, queries).slot >= 0) {
            return 7;
        }
        selection.latch_attack(true);
    }
    const auto decision = selection.step(options, queries);
    if (decision.slot != (tool ? 3 : 2)) {
        return 8;
    }
    if (!tool && selection.step(options, queries).slot >= 0) {
        return 9;
    }
    if (!write_blocking_axe_slot(env, *inventory, decision.slot) || env->ExceptionCheck()) {
        return 10;
    }
    return 0;
}

extern "C" JNIEXPORT jint JNICALL Java_AutoItemSelectionFixture_crosshairCache(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject client, jobject block, jobject entity) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    const auto field = checked_jni(env, env->GetFieldID(client_type, modern ? "w" : "s", modern ? "Lfaz;" : "Lauh;"));
    if (!field) {
        return 1;
    }
    const auto set_hit = [&](jobject hit) {
        env->SetObjectField(client, field, hit);
        return !clear_jni_error(env);
    };
    if (!set_hit(nullptr)) {
        return 2;
    }
    {
        const CrosshairSampleScope sample(env);
        if (radar_crosshair_type(env, version, client_type, client) != 0 || !set_hit(block)) {
            return 3;
        }
        {
            const LocalFrame refs(env, 1);
            const auto hit = refs ? read_crosshair_hit(env, version, client_type, client) : std::nullopt;
            if (!hit || !env->IsSameObject(*hit, block)) {
                return 4;
            }
        }
        if (radar_crosshair_type(env, version, client_type, client) != 1 || !set_hit(entity)) {
            return 5;
        }
        BlockingAxeSelectionInputs inputs(env, version, client_type, client, nullptr, nullptr);
        if (inputs.hit() != BlockingAxeSelectionHit::block) {
            return 6;
        }
        invalidate_crosshair_sample(env);
        if (inputs.hit() != BlockingAxeSelectionHit::entity) {
            return 7;
        }
        if (!set_hit(nullptr) || inputs.hit() != BlockingAxeSelectionHit::entity) {
            return 8;
        }
    }
    return radar_crosshair_type(env, version, client_type, client) == 0 && !env->ExceptionCheck() ? 0 : 9;
}

extern "C" JNIEXPORT jint JNICALL Java_AutoItemSelectionFixture_blockCellCache(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject client, jobject block) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    const auto field = checked_jni(env, env->GetFieldID(client_type, modern ? "w" : "s", modern ? "Lfaz;" : "Lauh;"));
    if (!field) {
        return 1;
    }
    env->SetObjectField(client, field, block);
    if (clear_jni_error(env)) {
        return 2;
    }
    const JniClassLookup lookup(env, client_type);
    const auto read = [&] {
        const LocalFrame refs(env, 1);
        const auto hit = refs ? read_crosshair_hit(env, version, client_type, client, field) : std::nullopt;
        return hit ? read_crosshair_block_cell(env, version, lookup, *hit) : std::nullopt;
    };
    {
        const CrosshairSampleScope outer(env);
        if (read() != BlockHitCell{-1, -1, -1} || read() != BlockHitCell{-1, -1, 4}) {
            return 3;
        }
        if (read_block_hit_cell(env, version, lookup, block) != BlockHitCell{2, 3, 4} ||
            read() != BlockHitCell{-1, -1, 4}) {
            return 4;
        }
        {
            const CrosshairSampleScope inner(env);
            if (read() != BlockHitCell{5, 6, 7}) {
                return 5;
            }
        }
        if (read() != BlockHitCell{-1, -1, 4}) {
            return 6;
        }
        invalidate_crosshair_sample(env);
        if (read() != BlockHitCell{} || read() != BlockHitCell{}) {
            return 7;
        }
    }
    return read() == BlockHitCell{8, 9, 10} && !env->ExceptionCheck() ? 0 : 8;
}
