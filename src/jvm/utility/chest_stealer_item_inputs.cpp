#include "../host_names.hpp"
#include "chest_stealer_item_inputs.hpp"

#include "../../modules/utility/chest_stealer_transfer.hpp"
#include "../world_entities.hpp"

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;
using world_entities::get_static_object;

constexpr int32_t ordinary_stack_limit = 64;
constexpr int32_t first_tool_group = 4;
constexpr int32_t axe_group = 5;
constexpr int32_t weapon_group = 6;
constexpr int32_t bow_group = 7;
constexpr int32_t arrow_group = 8;
constexpr int32_t snowball_group = 9;
constexpr int32_t egg_group = 10;
constexpr int32_t block_group = 11;
constexpr int32_t other_group = 12;

jobject read_object(JNIEnv* env, jobject owner, jfieldID field) {
    return owner && field ? checked_jni(env, env->GetObjectField(owner, field)) : nullptr;
}

int32_t read_int(JNIEnv* env, jobject owner, jfieldID field) {
    if (!owner || !field) {
        return 0;
    }
    const auto value = env->GetIntField(owner, field);
    return clear_jni_error(env) ? 0 : value;
}

float read_float(JNIEnv* env, jobject owner, jfieldID field) {
    if (!owner || !field) {
        return 0.0f;
    }
    const auto value = env->GetFloatField(owner, field);
    return clear_jni_error(env) ? 0.0f : value;
}

int32_t adjusted_armor_material(int32_t material, int32_t group, double rating) {
    if (material != 1 && material != 2) {
        return material;
    }
    if (group == 0) {
        return 2;
    }
    if (!(rating >= 1.0 && rating < 7.0)) {
        return material;
    }
    const auto points = static_cast<int32_t>(rating);
    if (points == 1 || ((group == 1 || group == 2) && points == 4) || (group == 1 && points == 5)) {
        return 1;
    }
    if (points == 2 || (group == 1 && points == 6) || (group == 2 && points == 5)) {
        return 2;
    }
    return material;
}

}

Module15ItemInputs::Module15ItemInputs(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
                                      bool allow_axe)
    : env_(env), world_(world), modern_(version == GameVersion::modern), allow_axe_(allow_axe),
      protection_(modern_, Enchantment::protection), efficiency_(modern_, Enchantment::efficiency),
      sharpness_(modern_, Enchantment::sharpness), fire_aspect_(modern_, Enchantment::fire_aspect),
      power_(modern_, Enchantment::power), flame_(modern_, Enchantment::flame) {
    if (env && client_type && !env->ExceptionCheck()) {
        lookup_.emplace(env, client_type);
    }
}

bool Module15ItemInputs::bind(bool classification) {
    if (!bind_stack()) {
        return false;
    }
    if (classification) {
        bind_classification();
    }
    return true;
}

bool Module15ItemInputs::bind_stack() {
    if (!lookup_ || env_->ExceptionCheck()) {
        return false;
    }
    if (!stack_bound_) {
        stack_bound_ = true;
        stack_class_ = lookup_->find(modern_ ? "cwq" : "zx");
        item_class_ = lookup_->find(modern_ ? "cwm" : "zw");
        if (!stack_class_ || !item_class_) {
            return false;
        }
        get_item_ = get_method(env_, stack_class_, modern_ ? "h" : "b", modern_ ? "()Lcwm;" : "()Lzw;");
        stack_count_ = get_field(env_, stack_class_, modern_ ? "n" : "b", "I");
        get_maximum_count_ = get_method(env_, stack_class_, modern_ ? "k" : "c", "()I");
        get_item_id_ = checked_jni(env_, host_get_static_method_id(env_, item_class_, modern_ ? "a" : "b",
                                                                 modern_ ? "(Lcwm;)I" : "(Lzw;)I"));
        sword_ = lookup_->find(modern_ ? "cye" : "aay");
        axe_ = lookup_->find(modern_ ? "cus" : "yl");
        if (modern_) {
            trident_ = lookup_->find("cyj");
            mace_ = lookup_->find("cxc");
        }
    }
    return get_item_ && get_item_id_;
}

void Module15ItemInputs::bind_classification() {
    if (classification_bound_) {
        return;
    }
    classification_bound_ = true;
    armor_ = lookup_->find(modern_ ? "cup" : "yj");
    tool_ = lookup_->find(modern_ ? "cvj" : "za");
    bow_ = lookup_->find(modern_ ? "cva" : "yt");
    block_item_ = lookup_->find(modern_ ? "cuw" : "yo");
    const auto enum_type = checked_jni(env_, host_find_class(env_, "java/lang/Enum"));
    ordinal_ = enum_type ? get_method(env_, enum_type, "ordinal", "()I") : nullptr;
    if (modern_) {
        bind_modern_scores();
    } else {
        armor_slot_ = armor_ ? get_field(env_, armor_, "b", "I") : nullptr;
        legacy_material_ = armor_ ? get_field(env_, armor_, "m", "Lyj$a;") : nullptr;
        legacy_efficiency_ = tool_ ? get_field(env_, tool_, "a", "F") : nullptr;
        legacy_damage_ = sword_ ? get_field(env_, sword_, "a", "F") : nullptr;
    }
    for (auto* enchantment : {&protection_, &efficiency_, &sharpness_, &fire_aspect_, &power_, &flame_}) {
        enchantment->prepare(env_, *lookup_, world_);
    }
}

void Module15ItemInputs::bind_modern_scores() {
    const auto keys = lookup_->find("kv");
    const auto components = lookup_->find("kr");
    if (!keys || !components) {
        return;
    }
    get_components_ = get_method(env_, item_class_, "g", "()Lkr;");
    get_component_ = get_method(env_, components, "a", "(Lku;)Ljava/lang/Object;");
    equip_key_ = get_static_object(env_, keys, "D", "Lku;");
    repair_key_ = get_static_object(env_, keys, "E", "Lku;");
    tool_key_ = get_static_object(env_, keys, "B", "Lku;");
    modifiers_key_ = get_static_object(env_, keys, "o", "Lku;");

    const auto equippable = lookup_->find("dev");
    const auto repairable = lookup_->find("ddi");
    const auto holders = lookup_->find("jv");
    const auto holder = lookup_->find("jr");
    armor_slot_ = equippable ? get_field(env_, equippable, "c", "Lbuu;") : nullptr;
    repair_items_ = repairable ? get_field(env_, repairable, "c", "Ljv;") : nullptr;
    holder_count_ = holders ? get_method(env_, holders, "b", "()I") : nullptr;
    holder_at_ = holders ? get_method(env_, holders, "a", "(I)Ljr;") : nullptr;
    holder_value_ = holder ? get_method(env_, holder, "a", "()Ljava/lang/Object;") : nullptr;

    const auto tool = lookup_->find("czs");
    const auto rule = lookup_->find("czs$a");
    const auto optional = checked_jni(env_, host_find_class(env_, "java/util/Optional"));
    const auto number = checked_jni(env_, host_find_class(env_, "java/lang/Float"));
    const auto list = checked_jni(env_, host_find_class(env_, "java/util/List"));
    tool_rules_ = tool ? get_field(env_, tool, "c", "Ljava/util/List;") : nullptr;
    rule_speed_ = rule ? get_field(env_, rule, "d", "Ljava/util/Optional;") : nullptr;
    optional_value_ = optional ? get_field(env_, optional, "value", "Ljava/lang/Object;") : nullptr;
    float_value_ = number ? get_field(env_, number, "value", "F") : nullptr;
    list_size_ = list ? get_method(env_, list, "size", "()I") : nullptr;
    list_get_ = list ? get_method(env_, list, "get", "(I)Ljava/lang/Object;") : nullptr;

    const auto attributes = lookup_->find("bwq");
    const auto modifiers = lookup_->find("czh");
    const auto entry = lookup_->find("czh$b");
    const auto modifier = lookup_->find("bwo");
    modifier_list_ = lookup_->find("com.google.common.collect.RegularImmutableList");
    armor_attribute_ = get_static_object(env_, attributes, "a", "Ljr;");
    attack_attribute_ = get_static_object(env_, attributes, "c", "Ljr;");
    modifiers_ = modifiers ? get_field(env_, modifiers, "e", "Ljava/util/List;") : nullptr;
    entries_ = modifier_list_ ? get_field(env_, modifier_list_, "array", "[Ljava/lang/Object;") : nullptr;
    attribute_ = entry ? get_field(env_, entry, "c", "Ljr;") : nullptr;
    modifier_ = entry ? get_field(env_, entry, "d", "Lbwo;") : nullptr;
    amount_ = modifier ? get_field(env_, modifier, "e", "D") : nullptr;
}

bool Module15ItemInputs::is_a(jobject item, jclass type) const {
    return item && type && env_->IsInstanceOf(item, type) != JNI_FALSE;
}

bool Module15ItemInputs::strict_weapon(jobject item) const {
    return is_a(item, sword_) || is_a(item, trident_) || is_a(item, mace_);
}

int32_t Module15ItemInputs::item_id(jobject item) const {
    if (!item) {
        return 0;
    }
    const auto id = env_->CallStaticIntMethod(item_class_, get_item_id_, item);
    return clear_jni_error(env_) ? 0 : id;
}

int32_t Module15ItemInputs::stack_count(jobject stack) const {
    return read_int(env_, stack, stack_count_);
}

int32_t Module15ItemInputs::maximum_count(jobject stack) const {
    if (!get_maximum_count_) {
        return ordinary_stack_limit;
    }
    const auto maximum = env_->CallIntMethod(stack, get_maximum_count_);
    return clear_jni_error(env_) ? 0 : maximum;
}

jobject Module15ItemInputs::component(jobject components, jobject key) const {
    return components && key && get_component_
        ? checked_jni(env_, env_->CallObjectMethod(components, get_component_, key)) : nullptr;
}

int32_t Module15ItemInputs::armor_slot(jobject item, jobject components) const {
    if (!modern_) {
        return read_int(env_, item, armor_slot_);
    }
    const auto equip = component(components, equip_key_);
    if (!equip) {
        return -1;
    }
    const auto slot = read_object(env_, equip, armor_slot_);
    const auto ordinal = slot && ordinal_ ? env_->CallIntMethod(slot, ordinal_) : 0;
    return clear_jni_error(env_) ? 0 : ordinal;
}

int32_t Module15ItemInputs::group(const StackItem& stack, jobject components) const {
    if (is_a(stack.item, armor_)) {
        const auto slot = armor_slot(stack.item, components);
        return modern_ ? 5 - slot : slot;
    }
    if (strict_weapon(stack.item)) {
        return weapon_group;
    }
    if (is_a(stack.item, tool_)) {
        return is_a(stack.item, axe_) ? axe_group : first_tool_group;
    }
    if (is_a(stack.item, bow_)) {
        return bow_group;
    }
    if (is_a(stack.item, block_item_)) {
        return block_group;
    }
    if (stack.id == (modern_ ? 960 : 344)) {
        return egg_group;
    }
    if (stack.id == (modern_ ? 945 : 332)) {
        return snowball_group;
    }
    return stack.id == (modern_ ? 833 : 262) ? arrow_group : other_group;
}

int32_t Module15ItemInputs::repair_material(jobject components) const {
    const auto items = read_object(env_, component(components, repair_key_), repair_items_);
    if (!items || !holder_count_ || !holder_at_ || !holder_value_) {
        return 0;
    }
    const auto count = env_->CallIntMethod(items, holder_count_);
    if (clear_jni_error(env_) || count == 0) {
        return 0;
    }
    const auto holder = checked_jni(env_, env_->CallObjectMethod(items, holder_at_, jint{0}));
    const auto item = holder ? checked_jni(env_, env_->CallObjectMethod(holder, holder_value_)) : nullptr;
    switch (is_a(item, item_class_) ? item_id(item) : 0) {
    case 847: return 6;
    case 836: return 4;
    case 846: return 3;
    case 842: return 2;
    default: return 0;
    }
}

int32_t Module15ItemInputs::armor_material(jobject item, jobject components, int32_t group) const {
    if (!modern_) {
        const auto material = read_object(env_, item, legacy_material_);
        const auto ordinal = material && ordinal_ ? env_->CallIntMethod(material, ordinal_) : 0;
        return clear_jni_error(env_) ? 0 : ordinal;
    }
    const auto material = repair_material(components);
    if (material != 1 && material != 2) {
        return material;
    }
    return adjusted_armor_material(material, group, group == 0 ? 0.0 : attribute_amount(components, armor_attribute_));
}

float Module15ItemInputs::tool_speed(jobject item, jobject components) const {
    if (!modern_) {
        return is_a(item, tool_) ? read_float(env_, item, legacy_efficiency_) : 0.0f;
    }
    const auto rules = read_object(env_, component(components, tool_key_), tool_rules_);
    if (!rules || !list_size_ || !list_get_) {
        return 0.0f;
    }
    const auto count = env_->CallIntMethod(rules, list_size_);
    if (clear_jni_error(env_)) {
        return 0.0f;
    }
    for (jint index = 0; index < count; ++index) {
        const LocalFrame refs(env_, 3);
        if (!refs) {
            return 0.0f;
        }
        const auto rule = checked_jni(env_, env_->CallObjectMethod(rules, list_get_, index));
        const auto speed = read_object(env_, rule, rule_speed_);
        if (const auto value = read_object(env_, speed, optional_value_)) {
            return read_float(env_, value, float_value_);
        }
    }
    return 0.0f;
}

double Module15ItemInputs::attribute_amount(jobject components, jobject attribute) const {
    if (!attribute || !attribute_ || !modifier_ || !amount_) {
        return 0.0;
    }
    const auto modifiers = component(components, modifiers_key_);
    const auto list = read_object(env_, modifiers, modifiers_);
    const auto entries = is_a(list, modifier_list_) ? static_cast<jobjectArray>(read_object(env_, list, entries_)) : nullptr;
    if (!entries) {
        return 0.0;
    }
    const auto count = env_->GetArrayLength(entries);
    if (clear_jni_error(env_)) {
        return 0.0;
    }
    for (jsize index = 0; index < count; ++index) {
        const LocalFrame refs(env_, 3);
        if (!refs) {
            return 0.0;
        }
        const auto entry = checked_jni(env_, env_->GetObjectArrayElement(entries, index));
        const auto holder = read_object(env_, entry, attribute_);
        if (!holder || !env_->IsSameObject(holder, attribute)) {
            continue;
        }
        if (const auto modifier = read_object(env_, entry, modifier_)) {
            const auto amount = env_->GetDoubleField(modifier, amount_);
            return clear_jni_error(env_) ? 0.0 : amount;
        }
    }
    return 0.0;
}

float Module15ItemInputs::weapon_damage(jobject item, jobject components) const {
    if (!modern_) {
        return is_a(item, sword_) ? read_float(env_, item, legacy_damage_) : 0.0f;
    }
    return static_cast<float>(attribute_amount(components, attack_attribute_));
}

std::optional<Module15Item> Module15ItemInputs::read(jobject stack, int32_t slot) {
    if (!classification_bound_ || env_->ExceptionCheck() || !is_a(stack, stack_class_)) {
        return std::nullopt;
    }
    const LocalFrame refs(env_, 20);
    if (!refs) {
        return std::nullopt;
    }
    const auto item = checked_jni(env_, env_->CallObjectMethod(stack, get_item_));
    return classify(stack, {item, item_id(item), stack_count(stack)}, slot);
}

std::optional<Module15Item> Module15ItemInputs::read(const world_entities::PlayerItemStack& stack, int32_t slot,
                                                     int32_t count) {
    if (!stack.item || !classification_bound_ || env_->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame refs(env_, 20);
    return refs ? classify(stack.stack, {stack.item, stack.id, count}, slot) : std::nullopt;
}

std::optional<Module15Item> Module15ItemInputs::classify(jobject stack, const StackItem& sampled, int32_t slot) {
    if (!sampled.id) {
        return std::nullopt;
    }
    const auto components = modern_ && get_components_
        ? checked_jni(env_, env_->CallObjectMethod(sampled.item, get_components_)) : nullptr;
    Module15Item item{slot, group(sampled, components), sampled.id, sampled.count};
    if (item.group < 0 || item.group > other_group) {
        return std::nullopt;
    }
    if (item.group < first_tool_group) {
        item.primary_rank = armor_material(sampled.item, components, item.group);
        item.secondary_rank = protection_.read(env_, *lookup_, world_, stack);
    } else if (item.group <= axe_group) {
        const auto speed = tool_speed(sampled.item, components);
        item.rating = item.group == first_tool_group && speed == 12.0f ? 2.0f : speed;
        item.primary_rank = efficiency_.read(env_, *lookup_, world_, stack);
    } else if (item.group == weapon_group) {
        item.rating = weapon_damage(sampled.item, components);
        item.primary_rank = sharpness_.read(env_, *lookup_, world_, stack);
        item.secondary_rank = fire_aspect_.read(env_, *lookup_, world_, stack);
    } else if (item.group == bow_group) {
        item.primary_rank = power_.read(env_, *lookup_, world_, stack);
        item.secondary_rank = flame_.read(env_, *lookup_, world_, stack);
    }
    return item;
}

Module15TransferStack Module15ItemInputs::transfer_stack(jobject stack) {
    Module15TransferStack result{};
    result.present = stack != nullptr;
    if (!get_item_ || !get_item_id_ || env_->ExceptionCheck() || !is_a(stack, stack_class_)) {
        return result;
    }
    const LocalFrame refs(env_, 2);
    const auto item = refs ? checked_jni(env_, env_->CallObjectMethod(stack, get_item_)) : nullptr;
    const auto id = item_id(item);
    if (id != 0) {
        result.empty = false;
        result.registry_id = id;
    }
    return result;
}

}
