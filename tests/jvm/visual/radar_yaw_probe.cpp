#include "jvm/visual/fireballs_camera.hpp"
#include "jvm/visual/radar.hpp"
#include "jvm/visual/radar_colors.hpp"
#include "jvm/visual/trajectories_inputs.hpp"
#include "jvm/world_entities.hpp"

#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace opendrip {

bool clear_jni_error(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

}

extern "C" JNIEXPORT jfloat JNICALL Java_RadarYawFixture_sample(
    JNIEnv* env, jclass client, jboolean modern, jobject player) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;

    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    world_entities::EntitySample entity(player);
    HudRadarReader reader;
    const auto view = reader.view(env, version, client, entity, 0.25f);
    return view ? view->yaw : std::numeric_limits<float>::quiet_NaN();
}

extern "C" JNIEXPORT jfloatArray JNICALL Java_RadarYawFixture_sampleRadar(
    JNIEnv* env, jclass client, jboolean modern, jobject player, jobject world, jboolean show_fireballs) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;

    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    world_entities::WorldEntityFrame frame;
    if (!frame.capture(env, version, world)) {
        return nullptr;
    }
    world_entities::EntitySample local(player);
    const OpenDripJvmHudRadarV1 settings{sizeof(settings), 1, 1.0f, 32, 2, show_fireballs,
                                         0.25f, 0.5f, 0.75f, 1.0f, 0.5f, 0.0f, 1.0f, 0.0f, 0.0f};
    HudRadarReader reader;
    std::vector<HudRadarPoint> points;
    const bool sampled = reader.sample(env, version, client, local, 0.5f, settings, {}, {}, nullptr, points, frame);
    frame.clear(env);
    if (!sampled || points.size() != 2) {
        return nullptr;
    }
    const auto& player_point = points[0];
    const auto& living_point = points[1];
    const std::array<jfloat, 10> values{
        static_cast<jfloat>(player_point.current.x), static_cast<jfloat>(player_point.previous.x),
        player_point.red, player_point.green, player_point.blue,
        static_cast<jfloat>(living_point.current.x), static_cast<jfloat>(living_point.previous.x),
        living_point.red, living_point.green, living_point.blue,
    };
    const auto size = static_cast<jsize>(values.size());
    const auto output = checked_jni(env, env->NewFloatArray(size));
    if (output) {
        env->SetFloatArrayRegion(output, 0, size, values.data());
    }
    return output;
}

extern "C" JNIEXPORT jfloatArray JNICALL Java_RadarYawFixture_samplePose(
    JNIEnv* env, jclass client, jboolean modern, jobject player, jobject change) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;

    const auto consumer = checked_jni(env, env->GetObjectClass(change));
    const auto step = consumer ? world_entities::get_method(env, consumer, "accept", "(I)V") : nullptr;
    if (!step) {
        return nullptr;
    }
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    world_entities::EntitySample entity(player);
    HudRadarReader reader;
    constexpr std::array partials{0.0f, 0.75f, 0.5f, 0.5f, 0.25f, 0.5f};
    std::array<jfloat, partials.size() * 4> results{};
    for (std::size_t i = 0; i < partials.size(); ++i) {
        env->CallVoidMethod(change, step, static_cast<jint>(i));
        if (env->ExceptionCheck()) {
            return nullptr;
        }
        if (i == 3 || i == 4) {
            entity.clear_derived(env);
        } else if (i == 5) {
            entity = world_entities::EntitySample(player);
        }
        if ((i == 1 || i == 4) && !reader.view(env, version, client, entity, i == 1 ? 0.25f : 0.75f)) {
            return nullptr;
        }
        const auto pose = i == 0 ? read_trajectory_pose(env, version, entity)
                                 : read_trajectory_draw_pose(env, version, entity, partials[i]);
        if (!pose) {
            return nullptr;
        }
        if (i == 3) {
            const auto view = reader.view(env, version, client, entity, 0.25f);
            if (!view || view->yaw != pose->yaw || view->position.x != pose->position[0]) {
                return nullptr;
            }
        }
        const auto offset = i * 4;
        results[offset] = pose->yaw;
        results[offset + 1] = pose->pitch;
        results[offset + 2] = pose->eye_height;
        results[offset + 3] = static_cast<float>(pose->position[0]);
    }
    const auto size = static_cast<jsize>(results.size());
    const auto output = checked_jni(env, env->NewFloatArray(size));
    if (output) {
        env->SetFloatArrayRegion(output, 0, size, results.data());
    }
    return output;
}

extern "C" JNIEXPORT jfloatArray JNICALL Java_RadarYawFixture_sampleCamera(
    JNIEnv* env, jclass client_type, jobject client, jobject options, jobject view_entity, jobject change) {
    opendrip::set_host_mapping(opendrip::HostMapping::modern_notch);
    using namespace opendrip;

    const auto consumer = checked_jni(env, env->GetObjectClass(change));
    const auto step = consumer ? world_entities::get_method(env, consumer, "accept", "(I)V") : nullptr;
    if (!step) {
        return nullptr;
    }
    const WorldViewEndpoints endpoints{};
    const WorldEyeHistory eye{1.5f, 1.5f};
    const FireballWarningMatrix projection{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, -1, 0, 0, -0.25, 0};
    world_entities::EntitySample camera(view_entity);
    std::optional<float> fallback_eye;
    std::array<jfloat, 20> results{};
    for (std::size_t i = 0; i < results.size() / 4; ++i) {
        env->CallVoidMethod(change, step, static_cast<jint>(i));
        if (env->ExceptionCheck()) {
            return nullptr;
        }
        if (i == 2 || i == 3) {
            camera.clear_derived(env);
        } else if (i == 4) {
            camera = world_entities::EntitySample(view_entity);
        }
        WorldViewHistory history;
        const auto view = read_fireball_warning_camera(env, GameVersion::modern, client_type, client, camera, options,
                                                       &projection, endpoints, eye, fallback_eye, &history);
        if (!view || !history.yaw_pitch) {
            return nullptr;
        }
        constexpr double degrees_per_radian = 57.29577951308232;
        const auto& matrix = view->model_view;
        const auto offset = i * 4;
        results[offset] = static_cast<float>(std::round(std::atan2(matrix[8], matrix[0]) * degrees_per_radian + 180.0));
        results[offset + 1] = static_cast<float>(std::round(std::atan2(matrix[6], matrix[5]) * degrees_per_radian));
        results[offset + 2] = (*history.yaw_pitch)[0];
        results[offset + 3] = (*history.yaw_pitch)[1];
    }
    const auto size = static_cast<jsize>(results.size());
    const auto output = checked_jni(env, env->NewFloatArray(size));
    if (output) {
        env->SetFloatArrayRegion(output, 0, size, results.data());
    }
    return output;
}

extern "C" JNIEXPORT jintArray JNICALL Java_RadarYawFixture_sampleTeam(
    JNIEnv* env, jclass client, jboolean modern, jobject local, jobject other, jobject change) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;

    const auto consumer = checked_jni(env, env->GetObjectClass(change));
    const auto step = consumer ? world_entities::get_method(env, consumer, "accept", "(I)V") : nullptr;
    const auto type = checked_jni(env, env->GetObjectClass(local));
    const JniClassLookup lookup(env, client);
    HudRadarColors colors;
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    if (!step || !type || !colors.bind(env, lookup, version, type, false, true, true, false, false)) {
        return nullptr;
    }
    constexpr std::array<int, 7> masks{3, 0, 0, 0, 3, 3, 2};
    std::array<jint, masks.size()> results{};
    world_entities::EntitySample sample(other);
    for (std::size_t i = 0; i < masks.size(); ++i) {
        env->CallVoidMethod(change, step, static_cast<jint>(i));
        if (env->ExceptionCheck()) {
            return nullptr;
        }
        if (i == 2) {
            sample.clear_derived(env);
        } else if (i == 3 || i == 5 || i == 6) {
            sample = world_entities::EntitySample(other);
        }
        const auto teammate = colors.same_team(env, local, sample, (masks[i] & 1) != 0, (masks[i] & 2) != 0);
        if (!teammate) {
            return nullptr;
        }
        results[i] = *teammate;
    }
    const auto size = static_cast<jsize>(results.size());
    const auto output = checked_jni(env, env->NewIntArray(size));
    if (output) {
        env->SetIntArrayRegion(output, 0, size, results.data());
    }
    return output;
}
