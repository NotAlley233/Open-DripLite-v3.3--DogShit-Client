#include "jvm/jni_objects.hpp"
#include "jvm/minecraft.hpp"
#include "jvm/mouse_controls.hpp"
#include "jvm/player_inventory.hpp"
#include "jvm/combat/aim_assist_inputs.hpp"
#include "jvm/movement/fake_lag_inputs.hpp"
#include "jvm/utility/refill_inventory.hpp"
#include "jvm/visual/fireballs_camera.hpp"
#include "jvm/visual/trajectories_inputs.hpp"
#include "jvm/world_entities.hpp"

namespace {

using namespace opendrip;

struct CapturedEntities {
    JNIEnv* env;
    world_entities::WorldEntityFrame frame{};

    ~CapturedEntities() { frame.clear(env); }
};

bool run_mutation(JNIEnv* env, jobject mutate) {
    const auto type = checked_jni(env, env->FindClass("java/lang/Runnable"));
    const auto run = type ? checked_jni(env, env->GetMethodID(type, "run", "()V")) : nullptr;
    if (!run) {
        return false;
    }
    env->CallVoidMethod(mutate, run);
    return !clear_jni_error(env);
}

opendrip::GameVersion game_version(jboolean modern) {
    return modern ? opendrip::GameVersion::modern : opendrip::GameVersion::legacy;
}

template <std::size_t Size>
jdoubleArray to_array(JNIEnv* env, const jdouble (&values)[Size]) {
    const auto array = env->NewDoubleArray(Size);
    if (array) {
        env->SetDoubleArrayRegion(array, 0, Size, values);
    }
    return array;
}

std::optional<TrackedAssociationTurnInput> sample_target(
    JNIEnv* env, GameVersion version, jclass type, const TrackedAssociationHostSnapshot& host,
    world_entities::WorldEntityFrame& entities, jint mode, jint id, jint point, float partial) {
    const auto target = read_tracked_association_turn_target(env, version, type, entities, mode, id);
    return target ? read_tracked_association_turn_inputs(env, version, type, *host.local_player, *target, point, partial)
                  : std::nullopt;
}

TrackedAssociationFrame association_frame(jobject player, jobject world, jobject settings) {
    TrackedAssociationFrame frame;
    frame.interaction_allowed = true;
    frame.player_available = player != nullptr;
    frame.world_available = world != nullptr;
    frame.settings_available = settings != nullptr;
    return frame;
}

}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_AimAssistTurnProbe_turn(
    JNIEnv* env, jclass, jboolean modern, jobject player, jfloat x, jfloat y, jboolean active_view) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    opendrip::ViewOverride view;
    view.activate({30.0f, -15.0f});
    const bool applied = opendrip::apply_tracked_association_entity_turn(env, game_version(modern), player, x, y,
        active_view ? &view : nullptr);
    const auto physical = view.physical();
    const auto display = view.display();
    return to_array(env, {applied ? 1.0 : 0.0, physical.yaw, physical.pitch, display.yaw, display.pitch});
}

extern "C" JNIEXPORT jfloat JNICALL Java_AimAssistTurnProbe_sensitivity(
    JNIEnv* env, jclass, jboolean modern, jobject settings) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    MouseSensitivityCache sensitivity;
    return sensitivity.read(env, game_version(modern), settings).value_or(-1.0f);
}

extern "C" JNIEXPORT jfloatArray JNICALL Java_AimAssistTurnProbe_sensitivityCache(
    JNIEnv* env, jclass, jboolean modern, jobject settings, jobject mutate) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    MouseSensitivityCache sensitivity;
    const auto version = game_version(modern);
    const auto first = sensitivity.read(env, version, settings);
    if (!first || !run_mutation(env, mutate)) {
        return nullptr;
    }
    const auto second = sensitivity.read(env, version, settings);
    sensitivity.reset();
    const auto after_reset = sensitivity.read(env, version, settings);
    if (!second || !after_reset) {
        return nullptr;
    }
    const jfloat values[]{*first, *second, *after_reset};
    const auto array = env->NewFloatArray(3);
    if (array) {
        env->SetFloatArrayRegion(array, 0, 3, values);
    }
    return array;
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_AimAssistTurnProbe_sample(
    JNIEnv* env, jclass, jboolean modern, jobject client, jobject world, jobject player, jint mode, jint id, jint point) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    LocalFrame locals(env, 40);
    const auto type = locals ? checked_jni(env, env->GetObjectClass(client)) : nullptr;
    world_entities::EntitySample local(player);
    const TrackedAssociationHostSnapshot host{client, player, &local};
    const auto version = game_version(modern);
    CapturedEntities entities{env};
    if (!type || !entities.frame.capture(env, version, world)) {
        return nullptr;
    }
    const auto partial = read_render_partial_tick(env, version, type, client, 1.0f);
    const auto input = partial ? sample_target(env, version, type, host, entities.frame, mode, id, point, *partial)
                               : std::nullopt;
    if (!input || !input->sample) {
        return nullptr;
    }
    const auto& sample = *input->sample;
    return static_cast<jdoubleArray>(locals.keep(to_array(env, {sample.origin[0], sample.origin[1], sample.origin[2],
        sample.target[0], sample.target[1], sample.target[2], sample.yaw, sample.pitch})));
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_AimAssistTurnProbe_snapshotRound(
    JNIEnv* env, jclass, jboolean modern, jobject client, jobject world, jobject player, jobject settings, jint id,
    jobject mutate) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    LocalFrame locals(env, 40);
    const auto type = locals ? checked_jni(env, env->GetObjectClass(client)) : nullptr;
    if (!type) {
        return nullptr;
    }
    const auto version = game_version(modern);
    const auto partial = read_render_partial_tick(env, version, type, client, 1.0f);
    const auto frame = association_frame(player, world, settings);
    world_entities::EntitySample local(player);
    TrackedAssociationHostSnapshot host{client, player, &local};
    TrackedAssociationOptions options;
    options.target_mode = 2;
    options.allow_invisible = true;
    options.range = 20.0f;
    options.angular_limit = 180.0f;
    options.turn = TrackedAssociationTurnOptions{0, true, 4.0f, 2.0f, 1.0f};
    CapturedEntities entities{env};
    if (!partial || !entities.frame.capture(env, version, world)) {
        return nullptr;
    }
    TrackedAssociation association;
    association.seed_turn(1, 2, 3);
    run_tracked_association_phase6(env, version, type, host, entities.frame, options, {}, {}, nullptr, frame,
                                  [] { return false; }, *partial, nullptr, association);
    const auto seed = sample_target(env, version, type, host, entities.frame, options.target_mode, id, 0, *partial);
    if (!seed || !seed->sample) {
        return nullptr;
    }
    // Accumulate the fixture's turn before providing a sensitivity that can quantize it.
    association.turn(*options.turn, seed->sample, 0.25, modern);
    MouseSensitivityCache sensitivity;
    host.settings = settings;
    host.sensitivity = &sensitivity;
    run_tracked_association_phase6(env, version, type, host, entities.frame, options, {}, {}, nullptr, frame,
                                  [] { return false; }, *partial, nullptr, association);

    if (!run_mutation(env, mutate)) {
        return nullptr;
    }
    const auto candidate = association.phase4_candidate_id(options, frame);
    const auto input = candidate ? sample_target(env, version, type, host, entities.frame, options.target_mode,
                                                  *candidate, 0, *partial)
                                 : std::nullopt;
    if (!input) {
        association.clear_phase4();
    }
    const auto delta = association.turn(*options.turn, std::nullopt, 0.0, modern);
    const bool submitted = (delta[0] != 0.0f || delta[1] != 0.0f) &&
        apply_tracked_association_entity_turn(env, version, host.player, delta[0], delta[1]);
    const double target_x = input && input->sample ? input->sample->target[0] : -1.0;
    return static_cast<jdoubleArray>(locals.keep(to_array(env, {static_cast<double>(association.published_id()),
        input ? (input->sample ? 2.0 : 1.0) : 0.0, target_x, submitted ? 1.0 : 0.0})));
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_AimAssistTurnProbe_phase6(
    JNIEnv* env, jclass, jobject client, jobject world, jobject player, jobject settings, jboolean attack_active,
    jboolean require_attack, jboolean require_held, jboolean pause_on_block, jobject between) {
    opendrip::set_host_mapping(opendrip::HostMapping::modern_notch);
    LocalFrame locals(env, 40);
    const auto type = locals ? checked_jni(env, env->GetObjectClass(client)) : nullptr;
    if (!type) {
        return nullptr;
    }
    constexpr auto version = GameVersion::modern;
    const auto frame = association_frame(player, world, settings);
    TrackedAssociationOptions options;
    options.target_mode = 0;
    options.require_attack = require_attack == JNI_TRUE;
    options.require_held_item = require_held == JNI_TRUE;
    options.pause_on_block_hit = pause_on_block == JNI_TRUE;
    options.exclude_teammates = true;
    options.exclude_listed = true;
    options.require_line_of_sight = true;
    options.range = 8.0f;
    options.angular_limit = 45.0f;
    OpenDripJvmHudRadarPolicyV1 policy{};
    policy.match_team_object = true;
    HudRadarRosterState roster;
    roster.members.set("listed", true);
    TrackedAssociation association;
    MouseSensitivityCache sensitivity;
    const auto run = [&] {
        CapturedEntities entities{env};
        if (!entities.frame.capture(env, version, world)) {
            return false;
        }
        world_entities::EntitySample local(player);
        const TrackedAssociationHostSnapshot host{client, player, &local, settings, &sensitivity};
        run_tracked_association_phase6(env, version, type, host, entities.frame, options, policy, roster, nullptr,
                                      frame, [&] { return attack_active == JNI_TRUE; }, 0.25f, nullptr, association);
        return true;
    };
    if (!run()) {
        return nullptr;
    }
    const double initial_id = association.published_id();
    if (!between) {
        return static_cast<jdoubleArray>(locals.keep(to_array(env, {initial_id})));
    }
    if (!run_mutation(env, between) || !run()) {
        return nullptr;
    }
    return static_cast<jdoubleArray>(locals.keep(to_array(env, {initial_id, static_cast<double>(association.published_id())})));
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_AimAssistTurnProbe_geometryCache(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject world, jint id, jobject mutate) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace world_entities;
    LocalFrame locals(env, 24);
    const auto version = game_version(modern);
    CapturedEntities entities{env};
    if (!locals || !entities.frame.capture(env, version, world)) {
        return nullptr;
    }
    const JniClassLookup lookup(env, client_type);
    const auto type = lookup.find(entity_profile(version).entity_type);
    const auto id_field = type ? get_field(env, type, modern ? "p" : "c", "I") : nullptr;
    const auto box_field = type ? get_field(env, type, modern ? "aC" : "f", modern ? "Lfaw;" : "Laug;") : nullptr;
    const auto box_type = lookup.find(modern ? "faw" : "aug");
    const auto min_x = box_type ? get_field(env, box_type, "a", "D") : nullptr;
    auto* target = id_field ? entities.frame.find_by_id(env, id_field, id, EntityGroup::living) : nullptr;
    if (!target || !box_field || !min_x) {
        return nullptr;
    }
    const auto capture = [&](float partial, jdouble* values) {
        const auto bounds = target->bounding_box(env, box_field);
        const auto position = read_trajectory_interpolated_position(env, version, type, *target, partial);
        if (!bounds || !*bounds || !position) {
            return false;
        }
        values[0] = env->GetDoubleField(*bounds, min_x);
        values[1] = (*position)[0];
        return !clear_jni_error(env);
    };
    jdouble samples[6];
    if (!capture(0.25f, samples) || !run_mutation(env, mutate) || !capture(0.75f, samples + 2)) {
        return nullptr;
    }
    entities.frame.clear_derived(env);
    if (entities.frame.find_by_id(env, id_field, id, EntityGroup::living) != target || !capture(0.75f, samples + 4)) {
        return nullptr;
    }
    return static_cast<jdoubleArray>(locals.keep(to_array(env, samples)));
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_AimAssistTurnProbe_vitalityCache(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject world, jint id, jobject mutate) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace world_entities;
    LocalFrame locals(env, 24);
    const auto version = game_version(modern);
    CapturedEntities entities{env};
    if (!locals || !entities.frame.capture(env, version, world)) {
        return nullptr;
    }
    const JniClassLookup lookup(env, client_type);
    const auto base = lookup.find(entity_profile(version).entity_type);
    const auto living = lookup.find(modern ? "bvi" : "pr");
    const auto id_field = base ? get_field(env, base, modern ? "p" : "c", "I") : nullptr;
    EntityVitality vitality;
    if (!id_field || !vitality.bind(env, version, base, living)) {
        return nullptr;
    }
    const auto read = [&](jdouble* values) {
        auto* sample = entities.frame.find_by_id(env, id_field, id, EntityGroup::living);
        if (!sample) {
            return false;
        }
        const auto unavailable = sample->unavailable(env, vitality);
        values[0] = unavailable ? static_cast<double>(*unavailable) : -1.0;
        values[1] = unavailable ? sample->health(env, vitality).value_or(-1.0f) : -1.0;
        return true;
    };
    jdouble samples[6];
    if (!read(samples) || !run_mutation(env, mutate)) {
        return nullptr;
    }
    entities.frame.clear_derived(env);
    if (!read(samples + 2) || !entities.frame.capture(env, version, world) || !read(samples + 4)) {
        return nullptr;
    }
    return static_cast<jdoubleArray>(locals.keep(to_array(env, samples)));
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_AimAssistTurnProbe_endpointCache(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject world, jint id, jobject mutate) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace world_entities;
    LocalFrame locals(env, 24);
    const auto version = game_version(modern);
    const auto& profile = entity_profile(version);
    const JniClassLookup lookup(env, client_type);
    const auto type = locals ? lookup.find(profile.entity_type) : nullptr;
    const auto id_field = type ? get_field(env, type, modern ? "p" : "c", "I") : nullptr;
    Coordinates coordinates;
    CapturedEntities entities{env};
    if (!id_field || !coordinates.bind(env, lookup, type, profile) || !entities.frame.capture(env, version, world)) {
        return nullptr;
    }
    const auto read = [&](jdouble* output) {
        auto* sample = entities.frame.find_by_id(env, id_field, id, EntityGroup::players);
        std::array<double, 3> current, previous;
        if (!sample || !sample->current(env, coordinates, current) || !sample->previous(env, coordinates, previous)) {
            return false;
        }
        for (std::size_t axis = 0; axis < current.size(); ++axis) {
            output[axis] = current[axis];
            output[axis + 3] = previous[axis];
        }
        return true;
    };
    jdouble samples[18];
    if (!read(samples) || !run_mutation(env, mutate)) {
        return nullptr;
    }
    entities.frame.clear_derived(env);
    if (!read(samples + 6) || !entities.frame.capture(env, version, world) || !read(samples + 12)) {
        return nullptr;
    }
    return static_cast<jdoubleArray>(locals.keep(to_array(env, samples)));
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_AimAssistTurnProbe_equipmentCache(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject world, jint id, jobject mutate, jobject replace) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace world_entities;
    LocalFrame locals(env, 24);
    const auto version = game_version(modern);
    const JniClassLookup lookup(env, client_type);
    const auto type = locals ? lookup.find(entity_profile(version).entity_type) : nullptr;
    const auto id_field = type ? get_field(env, type, modern ? "p" : "c", "I") : nullptr;
    CapturedEntities entities{env};
    if (!id_field || !entities.frame.capture(env, version, world)) {
        return nullptr;
    }

    const auto retained = [&](jobject object) {
        return object && env->GetObjectRefType(object) == JNIGlobalRefType;
    };
    const auto stack_code = [&](const auto& stack) -> std::optional<jdouble> {
        if (!stack) {
            return -1.0; // JNI read error.
        }
        if (!stack->stack) {
            return -2.0; // A Java null stack.
        }
        const bool item_valid = stack->id != 0 ? retained(stack->item) : stack->item == nullptr;
        return retained(stack->stack) && item_valid ? std::optional(static_cast<jdouble>(stack->id)) : std::nullopt;
    };
    constexpr jint armor_slots = 4;
    constexpr std::size_t columns = armor_slots + 2;
    const auto read = [&](jdouble* output) {
        const LocalFrame refs(env);
        auto* sample = refs ? entities.frame.find_by_id(env, id_field, id, EntityGroup::players) : nullptr;
        const auto inventory = sample ? PlayerInventoryView::read(env, version, client_type, *sample) : std::nullopt;
        if (!inventory || !retained(inventory->object()) || inventory->armor_stack(-1) ||
            inventory->armor_stack(armor_slots)) {
            return false;
        }

        const auto main = stack_code(inventory->selected_stack());
        if (!main) {
            return false;
        }
        output[0] = *main;
        for (jint slot = 0; slot < armor_slots; ++slot) {
            const auto armor = stack_code(inventory->armor_stack(slot));
            if (!armor) {
                return false;
            }
            output[slot + 1] = *armor;
        }

        // The only previously captured stack was the empty modern stack from the first read.
        const auto before_capture = inventory->offhand_has_item();
        if (!before_capture || *before_capture) {
            return false;
        }
        const auto offhand = inventory->offhand_stack();
        const auto has_offhand = inventory->offhand_has_item();
        if (!offhand || (modern ? !retained(*offhand) : *offhand != nullptr) || !has_offhand ||
            has_offhand != inventory->offhand_has_item()) {
            return false;
        }
        output[armor_slots + 1] = *has_offhand ? 1.0 : 0.0;
        return true;
    };

    jdouble samples[4 * columns];
    if (!read(samples) || !run_mutation(env, mutate) || !read(samples + columns) || !run_mutation(env, replace)) {
        return nullptr;
    }
    entities.frame.clear_derived(env);
    if (!read(samples + 2 * columns) || !entities.frame.capture(env, version, world) || !read(samples + 3 * columns)) {
        return nullptr;
    }
    return static_cast<jdoubleArray>(locals.keep(to_array(env, samples)));
}

extern "C" JNIEXPORT jboolean JNICALL Java_AimAssistTurnProbe_selectedEmptyCache(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject player, jint slot, jobject expected, jobject fill) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace world_entities;
    const LocalFrame refs(env);
    if (!refs) {
        return JNI_FALSE;
    }
    EntitySample sample(player);
    const auto empty = [](const std::optional<PlayerItemStack>& stack) {
        return stack && !stack->stack && !stack->item && stack->id == 0;
    };
    const auto found = [&](const std::optional<PlayerItemStack>& stack) {
        return stack && stack->stack && stack->item && stack->id > 0 && env->IsSameObject(stack->stack, expected) &&
               env->GetObjectRefType(stack->stack) == JNIGlobalRefType &&
               env->GetObjectRefType(stack->item) == JNIGlobalRefType;
    };
    const auto verify = [&] {
        const auto inventory = PlayerInventoryView::read(env, game_version(modern), client_type, sample);
        if (!inventory || !empty(inventory->selected_stack()) || !run_mutation(env, fill) ||
            !found(inventory->main_stack(slot)) || !empty(inventory->selected_stack())) {
            return false;
        }
        sample.clear_derived(env);
        return found(inventory->selected_stack());
    };
    const bool verified = verify();
    sample.clear_references(env);
    return verified ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_AimAssistTurnProbe_firstWeaponCache(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject player, jobject mutate) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace world_entities;
    const LocalFrame locals(env);
    if (!locals) {
        return JNI_FALSE;
    }
    const auto version = game_version(modern);
    EntitySample sample(player);
    const auto find = [&](bool allow_axe) -> std::optional<jint> {
        const LocalFrame refs(env);
        const auto inventory = refs ? PlayerInventoryView::read(env, version, client_type, sample) : std::nullopt;
        return inventory ? inventory->first_weapon_slot(allow_axe) : std::nullopt;
    };
    const bool shared = find(false) == -1 && run_mutation(env, mutate) &&
                        find(true) == 2 && find(false) == -1 && find(true) == 2;
    sample.clear_derived(env);
    const bool refreshed = shared && find(true) == 0 && find(false) == 0;
    sample.clear_references(env);
    return refreshed ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jintArray JNICALL Java_AimAssistTurnProbe_inventoryHintCounts(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject player, jobject restore) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    LocalFrame refs(env);
    if (!refs || !restore) {
        return nullptr;
    }
    world_entities::EntitySample sample(player);
    const auto version = game_version(modern);
    const HudInventoryHintCounts previous{3, 5, 7, 11};
    const auto missing = read_hud_inventory(env, version, client_type, sample, {}, previous);
    const auto recovered = missing && run_mutation(env, restore)
        ? read_hud_inventory(env, version, client_type, sample, {}, missing) : std::nullopt;
    sample.clear_references(env);
    if (!missing || !recovered) {
        return nullptr;
    }

    constexpr jsize result_size = 8;
    const jint counts[result_size]{
        missing->hotbar_first, missing->hotbar_second, missing->inventory_first, missing->inventory_second,
        recovered->hotbar_first, recovered->hotbar_second, recovered->inventory_first, recovered->inventory_second,
    };
    const auto output = env->NewIntArray(result_size);
    if (output) {
        env->SetIntArrayRegion(output, 0, result_size, counts);
    }
    return static_cast<jintArray>(refs.keep(output));
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_AimAssistTurnProbe_trailPlayerCache(
    JNIEnv* env, jclass, jboolean modern, jclass client_type, jobject player, jobject mutate) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    LocalFrame locals(env, 24);
    if (!locals) {
        return nullptr;
    }
    const auto version = game_version(modern);
    const auto read = [&](world_entities::EntitySample& sample, jdouble* output) {
        const auto frame = position_trail_inputs(env, version, client_type, sample, false);
        const auto position = frame.ready ? frame.position() : std::nullopt;
        const auto trajectory = position ? read_trajectory_pose(env, version, sample) : std::nullopt;
        if (!trajectory || trajectory->position != *position) {
            return false;
        }
        constexpr std::array counters{PositionTrailCounter::player_age, PositionTrailCounter::last_attacker_age,
                                      PositionTrailCounter::hurt_time};
        for (std::size_t axis = 0; axis < counters.size(); ++axis) {
            const auto counter = frame.counter(counters[axis]);
            if (!counter) {
                return false;
            }
            output[axis] = (*position)[axis];
            output[axis + 3] = *counter;
        }
        return true;
    };
    world_entities::EntitySample retained(player), renewed(player);
    jdouble samples[18];
    if (!read(retained, samples) || !run_mutation(env, mutate) ||
        !read(retained, samples + 6) || !read(renewed, samples + 12)) {
        return nullptr;
    }
    return static_cast<jdoubleArray>(locals.keep(to_array(env, samples)));
}
