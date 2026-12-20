#include "../host_names.hpp"
#include "fast_break_fast_place_inputs.hpp"

#include "../settings/friends_target.hpp"
#include "../visual/bed_plates_world.hpp"
#include "auto_item_bucket_inputs.hpp"
#include "../world_entities.hpp"

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

}

InteractionDelayInputs::InteractionDelayInputs(JNIEnv* env, GameVersion version, jclass client_type,
                                               jobject client, jobject player, jobject world,
                                               world_entities::EntitySample* player_sample)
    : env_(env), client_type_(client_type), client_(client), player_(player), world_(world), version_(version),
      player_sample_(player_sample) {}

InteractionDelayHost InteractionDelayInputs::host() const {
    InteractionDelayHost result;
    result.read_break_delay = [this] { return read_break_delay(); };
    result.write_break_delay = [this](std::int32_t value) { write_break_delay(value); };
    result.read_break_progress = [this] { return read_break_progress(); };
    result.write_break_progress = [this](float value) { write_break_progress(value); };
    result.holds_break_tool = [this] { return holds_break_tool(); };
    result.targets_bed = [this] { return targets_bed(); };
    result.read_item_use_ticks = [this] { return read_item_use_ticks(); };
    result.read_place_item = [this](bool offhand) { return read_place_item(offhand); };
    result.read_use_delay = [this] { return read_use_delay(); };
    result.write_use_delay = [this](std::int32_t value) { write_use_delay(value); };
    return result;
}

bool InteractionDelayInputs::available() const {
    return env_ && client_type_ && !env_->ExceptionCheck();
}

InteractionDelayInputs::ControllerField InteractionDelayInputs::controller_field(const char* name,
                                                                                 const char* descriptor) const {
    const bool modern = version_ == GameVersion::modern;
    const auto field = get_field(env_, client_type_, modern ? "r" : "c", modern ? "Lggk;" : "Lbda;");
    const auto controller = field ? checked_jni(env_, env_->GetObjectField(client_, field)) : nullptr;
    const JniClassLookup lookup(env_, client_type_);
    const auto controller_type = controller ? lookup.find(modern ? "ggk" : "bda") : nullptr;
    return {controller, controller_type ? get_field(env_, controller_type, name, descriptor) : nullptr};
}

std::int32_t InteractionDelayInputs::read_break_delay() const {
    if (!available() || !client_) {
        return 0;
    }
    const LocalFrame refs(env_);
    const auto binding = refs ? controller_field(version_ == GameVersion::modern ? "h" : "g", "I") : ControllerField{};
    const auto value = binding.field ? env_->GetIntField(binding.controller, binding.field) : 0;
    return clear_jni_error(env_) ? 0 : value;
}

void InteractionDelayInputs::write_break_delay(std::int32_t value) const {
    if (!available() || !client_) {
        return;
    }
    const LocalFrame refs(env_);
    const auto binding = refs ? controller_field(version_ == GameVersion::modern ? "h" : "g", "I") : ControllerField{};
    if (binding.field) {
        env_->SetIntField(binding.controller, binding.field, value);
        clear_jni_error(env_);
    }
}

float InteractionDelayInputs::read_break_progress() const {
    if (!available() || !client_) {
        return 0.0f;
    }
    const LocalFrame refs(env_);
    const auto binding = refs ? controller_field(version_ == GameVersion::modern ? "f" : "e", "F") : ControllerField{};
    const auto value = binding.field ? env_->GetFloatField(binding.controller, binding.field) : 0.0f;
    return clear_jni_error(env_) ? 0.0f : value;
}

void InteractionDelayInputs::write_break_progress(float value) const {
    if (!available() || !client_) {
        return;
    }
    const LocalFrame refs(env_);
    const auto binding = refs ? controller_field(version_ == GameVersion::modern ? "f" : "e", "F") : ControllerField{};
    if (binding.field) {
        env_->SetFloatField(binding.controller, binding.field, value);
        clear_jni_error(env_);
    }
}

jobject InteractionDelayInputs::held_item(const JniClassLookup& lookup, bool offhand) const {
    const bool modern = version_ == GameVersion::modern;
    jobject stack = nullptr;
    if (offhand) {
        // The vanilla shortcut reads the same equipment slot as getItemInHand(OFF_HAND).
        const auto player_type = lookup.find("bvi");
        const auto read = player_type ? get_method(env_, player_type, "fa", "()Lcwq;") : nullptr;
        stack = read ? checked_jni(env_, env_->CallObjectMethod(player_, read)) : nullptr;
    } else {
        const auto inventory = read_blocking_axe_bucket_inventory(env_, version_, client_type_, player_);
        const auto inventory_type = inventory ? lookup.find(modern ? "cox" : "wm") : nullptr;
        const auto read = inventory_type ? get_method(env_, inventory_type, "a", modern ? "(I)Lcwq;" : "(I)Lzx;")
                                         : nullptr;
        stack = read ? checked_jni(env_, env_->CallObjectMethod(inventory->inventory, read, inventory->selected_slot))
                     : nullptr;
    }
    const auto stack_type = stack ? lookup.find(modern ? "cwq" : "zx") : nullptr;
    const auto read_item = stack_type ? get_method(env_, stack_type, modern ? "h" : "b",
                                                  modern ? "()Lcwm;" : "()Lzw;") : nullptr;
    return read_item ? checked_jni(env_, env_->CallObjectMethod(stack, read_item)) : nullptr;
}

std::optional<std::int32_t> InteractionDelayInputs::item_id(const JniClassLookup& lookup, jobject item) const {
    const bool modern = version_ == GameVersion::modern;
    const auto type = lookup.find(modern ? "cwm" : "zw");
    const auto read = type ? checked_jni(env_, host_get_static_method_id(env_, type, modern ? "a" : "b",
                                                                      modern ? "(Lcwm;)I" : "(Lzw;)I")) : nullptr;
    if (!read) {
        return std::nullopt;
    }
    const auto value = env_->CallStaticIntMethod(type, read, item);
    return clear_jni_error(env_) ? std::nullopt : std::optional<std::int32_t>{value};
}

bool InteractionDelayInputs::holds_break_tool() const {
    if (!available() || !player_) {
        return false;
    }
    const LocalFrame refs(env_, 24);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto item = held_item(lookup, false);
    if (!item || item_id(lookup, item).value_or(0) == 0) {
        return false;
    }
    const auto tool = lookup.find(version_ == GameVersion::modern ? "cvj" : "za");
    return tool && env_->IsInstanceOf(item, tool);
}

bool InteractionDelayInputs::targets_bed() const {
    if (!available() || !client_ || !world_) {
        return false;
    }
    const LocalFrame refs(env_, 20);
    if (!refs) {
        return false;
    }
    const bool modern = version_ == GameVersion::modern;
    const auto hit = read_crosshair_hit(env_, version_, client_type_, client_).value_or(nullptr);
    if (read_crosshair_hit_kind(env_, version_, hit) != 1) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto cell = read_crosshair_block_cell(env_, version_, lookup, hit);
    const auto position = cell ? make_block_position(env_, version_, lookup, *cell) : nullptr;
    if (!position) {
        return false;
    }
    const auto world_type = checked_jni(env_, env_->GetObjectClass(world_));
    const auto read_state = world_type ? get_method(env_, world_type, modern ? "a_" : "p",
                                                    modern ? "(Lji;)Ldwy;" : "(Lcj;)Lalz;") : nullptr;
    const auto state = read_state ? checked_jni(env_, env_->CallObjectMethod(world_, read_state, position)) : nullptr;
    const auto state_type = state ? lookup.find(modern ? "dwy" : "alz") : nullptr;
    const auto get_block = state_type ? get_method(env_, state_type, modern ? "b" : "c",
                                                   modern ? "()Ldjn;" : "()Lafh;") : nullptr;
    const auto block = get_block ? checked_jni(env_, env_->CallObjectMethod(state, get_block)) : nullptr;
    const auto block_type = block ? lookup.find(modern ? "djn" : "afh") : nullptr;
    if (!block_type) {
        return false;
    }
    if (modern) {
        const auto description = get_method(env_, block_type, "v", "()Ljava/lang/String;");
        return description && classify_block_description(read_block_description_key(env_, block, description)) == 26;
    }
    const auto get_id = checked_jni(env_, host_get_static_method_id(env_, block_type, "a", "(Lafh;)I"));
    const auto id = get_id ? env_->CallStaticIntMethod(block_type, get_id, block) : 0;
    return !clear_jni_error(env_) && id == 26;
}

std::int32_t InteractionDelayInputs::read_item_use_ticks() const {
    return world_entities::read_remaining_use_ticks(env_, version_, client_type_, player_, player_sample_).value_or(0);
}

FastPlaceItem InteractionDelayInputs::read_place_item(bool offhand) const {
    const bool modern = version_ == GameVersion::modern;
    if (!available() || !player_ || (offhand && !modern)) {
        return {};
    }
    const LocalFrame refs(env_, 24);
    if (!refs) {
        return {};
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto item = held_item(lookup, offhand);
    if (!item) {
        return {};
    }
    const auto main_id = offhand ? std::nullopt : item_id(lookup, item);
    if (!offhand && main_id.value_or(0) == 0) {
        return {};
    }
    const auto type = lookup.find(modern ? "cuw" : "yo");
    if (type && env_->IsInstanceOf(item, type)) {
        return {true, std::nullopt};
    }
    return {false, offhand ? item_id(lookup, item) : main_id};
}

std::int32_t InteractionDelayInputs::read_use_delay() const {
    if (!available() || !client_) {
        return 0;
    }
    const auto field = get_field(env_, client_type_, version_ == GameVersion::modern ? "aV" : "ap", "I");
    const auto value = field ? env_->GetIntField(client_, field) : 0;
    return clear_jni_error(env_) ? 0 : value;
}

void InteractionDelayInputs::write_use_delay(std::int32_t value) const {
    if (!available() || !client_) {
        return;
    }
    const auto field = get_field(env_, client_type_, version_ == GameVersion::modern ? "aV" : "ap", "I");
    if (field) {
        env_->SetIntField(client_, field, value);
        clear_jni_error(env_);
    }
}

}
