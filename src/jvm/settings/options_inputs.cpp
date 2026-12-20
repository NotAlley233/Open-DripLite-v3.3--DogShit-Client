#include "options_inputs.hpp"

#include "../utility/auto_item_bucket_inputs.hpp"
#include "../utility/client_mining.hpp"
#include "../minecraft.hpp"
#include "../world_entities.hpp"

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;
using world_entities::get_static_object;

bool food_or_potion(JNIEnv* env, const JniClassLookup& lookup, GameVersion version, jclass item_type, jobject item) {
    if (!item) {
        return false;
    }
    const bool modern = version == GameVersion::modern;
    if (!modern) {
        const auto food = lookup.find("zs");
        if (food && env->IsInstanceOf(item, food)) {
            return true;
        }
    }
    const auto potion = lookup.find(modern ? "cxk" : "aai");
    if (potion && env->IsInstanceOf(item, potion)) {
        return true;
    }
    if (!modern) {
        return false;
    }
    const auto read_defaults = get_method(env, item_type, "g", "()Lkr;");
    const auto defaults = read_defaults ? checked_jni(env, env->CallObjectMethod(item, read_defaults)) : nullptr;
    const auto component_map = defaults ? lookup.find("kr") : nullptr;
    const auto read_component = component_map ? get_method(env, component_map, "a", "(Lku;)Ljava/lang/Object;") : nullptr;
    const auto registry = read_component ? lookup.find("kv") : nullptr;
    const auto food = registry ? get_static_object(env, registry, "w", "Lku;") : nullptr;
    return food && checked_jni(env, env->CallObjectMethod(defaults, read_component, food));
}

}

Module28Inputs::Module28Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject client, jobject player,
                               world_entities::EntitySample* player_sample, std::optional<bool>* mining_cache)
    : env_(env), version_(version), client_type_(client_type), client_(client), player_(player),
      delays_(env, version, client_type, client, player, nullptr, player_sample), mining_cache_(mining_cache) {}

Module28Host Module28Inputs::host(Module28Buttons buttons) {
    return {
        this, buttons,
        [](void* context) { return static_cast<Module28Inputs*>(context)->read_selected_food(); },
        [](void* context) { static_cast<Module28Inputs*>(context)->clear_jump_delay(); },
        [](void* context) { static_cast<Module28Inputs*>(context)->clear_miss_time(); },
        [](void* context) {
            const auto& inputs = *static_cast<Module28Inputs*>(context);
            cancel_client_mining(inputs.env_, inputs.version_, inputs.client_type_, inputs.client_, inputs.mining_cache_);
        },
    };
}

std::optional<Module28Food> Module28Inputs::read_selected_food() const {
    const LocalFrame refs(env_, 16);
    const auto inventory = refs ? read_blocking_axe_bucket_inventory(env_, version_, client_type_, player_) : std::nullopt;
    if (!inventory) {
        return std::nullopt;
    }
    const bool modern = version_ == GameVersion::modern;
    const JniClassLookup lookup(env_, client_type_);
    const auto inventory_type = lookup.find(modern ? "cox" : "wm");
    const auto slot = inventory_type ? get_method(env_, inventory_type, "a", modern ? "(I)Lcwq;" : "(I)Lzx;") : nullptr;
    const auto stack = slot ? checked_jni(env_, env_->CallObjectMethod(inventory->inventory, slot,
                                                                      inventory->selected_slot)) : nullptr;
    const auto stack_type = stack ? lookup.find(modern ? "cwq" : "zx") : nullptr;
    const auto read_item = stack_type ? get_method(env_, stack_type, modern ? "h" : "b", modern ? "()Lcwm;" : "()Lzw;")
                                      : nullptr;
    const auto item = read_item ? checked_jni(env_, env_->CallObjectMethod(stack, read_item)) : nullptr;
    const auto item_type = item ? lookup.find(modern ? "cwm" : "zw") : nullptr;
    const bool food = item_type && food_or_potion(env_, lookup, version_, item_type, item);
    return Module28Food{inventory->selected_slot, food, food ? delays_.read_item_use_ticks() : 0};
}

void Module28Inputs::clear_jump_delay() const {
    const bool modern = version_ == GameVersion::modern;
    const JniClassLookup lookup(env_, client_type_);
    const auto living_type = lookup.find(modern ? "bvi" : "pr");
    const auto delay = living_type ? get_field(env_, living_type, modern ? "ce" : "bn", "I") : nullptr;
    if (delay) {
        env_->SetIntField(player_, delay, 0);
        clear_jni_error(env_);
    }
}

void Module28Inputs::clear_miss_time() const {
    const auto delay = get_field(env_, client_type_, version_ == GameVersion::modern ? "x" : "ag", "I");
    if (delay) {
        env_->SetIntField(client_, delay, 0);
        clear_jni_error(env_);
    }
}

}
