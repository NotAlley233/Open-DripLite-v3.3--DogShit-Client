#include "right_clicker_inputs.hpp"

#include "auto_item_bucket_inputs.hpp"
#include "../minecraft.hpp"
#include "../world_entities.hpp"
#include "../../modules/utility/right_clicker.hpp"
#include "../../modules/utility/block_in_inventory.hpp"

namespace opendrip {
namespace {

using world_entities::get_method;
using world_entities::get_static_object;

bool hotbar_full(JNIEnv* env, const JniClassLookup& lookup, bool modern, jobject inventory, jmethodID slot) {
    const auto stack_type = modern ? lookup.find("cwq") : nullptr;
    const auto empty = stack_type ? get_method(env, stack_type, "f", "()Z") : nullptr;
    if (modern && !empty) {
        return false;
    }
    for (jint index = 0; index < 9; ++index) {
        const LocalFrame refs(env, 1);
        const auto stack = refs ? checked_jni(env, env->CallObjectMethod(inventory, slot, index)) : nullptr;
        if (!stack) {
            return false;
        }
        if (modern) {
            const auto vacant = env->CallBooleanMethod(stack, empty);
            if (clear_jni_error(env) || vacant) {
                return false;
            }
        }
    }
    return true;
}

bool excludes_offhand(JNIEnv* env, const JniClassLookup& lookup, jclass item_type, jobject item, int32_t id) {
    if (!item) {
        return false;
    }
    if (module39_excludes_offhand_id(Module39InventoryVersion::modern, id)) {
        return true;
    }
    for (const auto* name : {"cup", "cxk", "cyb"}) {
        const auto type = lookup.find(name);
        if (type && env->IsInstanceOf(item, type)) {
            return true;
        }
    }
    const auto key = get_static_object(env, lookup.find("kv"), "w", "Lku;");
    const auto type = key ? lookup.find("kr") : nullptr;
    const auto component = type ? get_method(env, type, "a", "(Lku;)Ljava/lang/Object;") : nullptr;
    const auto get_components = component ? get_method(env, item_type, "g", "()Lkr;") : nullptr;
    const auto components = get_components ? checked_jni(env, env->CallObjectMethod(item, get_components)) : nullptr;
    return components && checked_jni(env, env->CallObjectMethod(components, component, key));
}

bool offhand_block(JNIEnv* env, const JniClassLookup& lookup, jobject player, jmethodID get_item, jclass block) {
    const auto type = lookup.find("bvi");
    const auto offhand = type ? get_method(env, type, "fa", "()Lcwq;") : nullptr;
    const auto stack = offhand ? checked_jni(env, env->CallObjectMethod(player, offhand)) : nullptr;
    const auto item = stack ? checked_jni(env, env->CallObjectMethod(stack, get_item)) : nullptr;
    return item && env->IsInstanceOf(item, block);
}

}

void read_module34_inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                          const Module34Options& options, Module34Frame& frame,
                          world_entities::EntitySample* player_sample) {
    if (!env || !client_type || !player || env->ExceptionCheck()) {
        return;
    }
    const LocalFrame refs(env, 32);
    if (!refs) {
        return;
    }
    const bool modern = version == GameVersion::modern;
    const auto inventory = read_blocking_axe_bucket_inventory(env, version, client_type, player);
    if (!inventory) {
        return;
    }
    const JniClassLookup lookup(env, client_type);
    const auto inv_type = lookup.find(modern ? "cox" : "wm");
    const auto at = inv_type ? get_method(env, inv_type, "a", modern ? "(I)Lcwq;" : "(I)Lzx;") : nullptr;
    if (!at) {
        return;
    }
    if (frame.player_inventory) {
        frame.hotbar_full = hotbar_full(env, lookup, modern, inventory->inventory, at);
        return;
    }

    const auto stack_type = lookup.find(modern ? "cwq" : "zx");
    const auto item_type = lookup.find(modern ? "cwm" : "zw");
    const auto get_item = stack_type ? get_method(env, stack_type, modern ? "h" : "b",
        modern ? "()Lcwm;" : "()Lzw;") : nullptr;
    if (!get_item || !item_type) {
        return;
    }
    const auto stack = checked_jni(env, env->CallObjectMethod(inventory->inventory, at, inventory->selected_slot));
    frame.has_selected_stack = stack != nullptr;
    const auto item = stack ? checked_jni(env, env->CallObjectMethod(stack, get_item)) : nullptr;
    const auto read_id = item ? checked_jni(env, host_get_static_method_id(env, item_type, modern ? "a" : "b",
        modern ? "(Lcwm;)I" : "(Lzw;)I")) : nullptr;
    const auto value = read_id ? env->CallStaticIntMethod(item_type, read_id, item) : 0;
    const auto id = clear_jni_error(env) ? 0 : value;
    frame.wool = modern ? id >= 202 && id <= 217 : id == 35;
    frame.throwable = modern ? id == 945 || id == 960 : id == 332 || id == 344;

    if (options.blocks_only) {
        const auto block = lookup.find(modern ? "cuw" : "yo");
        frame.block = block && ((item && env->IsInstanceOf(item, block)) ||
            (modern && !excludes_offhand(env, lookup, item_type, item, id) &&
             offhand_block(env, lookup, player, get_item, block)));
        if (frame.block) {
            frame.remaining_use_ticks =
                world_entities::read_remaining_use_ticks(env, version, client_type, player, player_sample).value_or(0);
        }
    }
}

void Minecraft::sample_module34(JNIEnv* env, GameVersion version, const Module34Options& options, Module34& state,
                                bool input_allowed, Module34Frame frame, const Module34Sources& sources) {
    const LocalFrame refs(env, 18);
    if (refs && world_view_client_) {
        if (current_screen_) {
            const auto screen = env->GetObjectField(world_view_client_, current_screen_);
            if (!clear_jni_error(env)) {
                frame.interactable = input_allowed && !screen;
                if (screen && input_allowed && options.shift_inventory && frame.shift_down) {
                    const JniClassLookup lookup(env, client_class_);
                    const auto inventory = lookup.find(version == GameVersion::modern ? "fwc" : "azc");
                    frame.player_inventory = inventory && env->IsInstanceOf(screen, inventory);
                }
            }
        }
        frame.has_local_player = world_view_player_ != nullptr;
        frame.has_world = world_view_world_ != nullptr;
        frame.has_settings = world_view_settings_ != nullptr;
        if (world_frame_available() &&
            (frame.player_inventory || (frame.interactable &&
             (options.blocks_only || options.wool_only || options.throwables_only)))) {
            read_module34_inputs(env, version, client_class_, world_view_player_, options, frame,
                                 &world_view_player_sample_);
        }
    }
    state.phase_five(options, frame, sources);
}

}
