#include "../minecraft.hpp"

#include "../../modules/utility/refill.hpp"
#include "../container_menu.hpp"
#include "../visual/fireballs_camera.hpp"
#include "block_in_keys.hpp"
#include "auto_soup_inputs.hpp"
#include "../nearest_player.hpp"
#include "../player_inventory.hpp"
#include "../splash_effects.hpp"
#include "../world_entities.hpp"

#include <array>

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;
using world_entities::PlayerInventoryView;
using world_entities::PlayerItemStack;

constexpr int32_t first_hotbar_binding = 0x1000;
constexpr int32_t hotbar_size = 9;
constexpr auto inventory_size = world_entities::player_main_inventory_size;
constexpr auto key_conversion = HotbarKeyConversion::scan_code;

std::optional<int32_t> int_field(JNIEnv* env, jobject object, jfieldID field) {
    if (!object || !field) {
        return std::nullopt;
    }
    const auto value = env->GetIntField(object, field);
    return clear_jni_error(env) ? std::nullopt : std::optional<int32_t>(value);
}

class RefillStackReader {
public:
    void bind(JNIEnv* env, const JniClassLookup& lookup, bool modern, std::string_view effect) {
        const auto stack = lookup.find(modern ? "cwq" : "zx");
        item_type_ = lookup.find(modern ? "cwm" : "zw");
        if (!stack || !item_type_) {
            return;
        }
        item_ = get_method(env, stack, modern ? "h" : "b", modern ? "()Lcwm;" : "()Lzw;");
        count_ = get_field(env, stack, modern ? "n" : "b", "I");
        id_ = checked_jni(env, host_get_static_method_id(env, item_type_, modern ? "a" : "b",
                                                     modern ? "(Lcwm;)I" : "(Lzw;)I"));
        stew_id_ = modern ? 880 : 282;
        merge_id_ = modern ? 830 : 281;
        if (!effect.empty() && splash_.bind(env, lookup, stack, !modern)) {
            effect_ = effect;
        }
    }

    Module33Stack read(JNIEnv* env, jobject stack) const {
        const auto info = item_info(env, stack);
        auto value = describe(info);
        if (!info.item) {
            return value;
        }
        if (value.merge_class) {
            value.count = int_field(env, stack, count_).value_or(0);
        }
        value.first = matches_splash(env, info);
        return value;
    }

    Module33Stack read_phase_two(const PlayerInventoryView& inventory, const PlayerItemStack& stack,
                                 int32_t slot, int32_t mode) const {
        auto value = describe(stack);
        if (slot >= hotbar_size && (mode == 0 || (mode == 2 && !value.second))) {
            value.first = matches_inventory_splash(inventory, slot);
        }
        return value;
    }

    bool occupied(JNIEnv* env, jobject stack, bool modern, bool merge_is_space) const {
        const auto item = item_info(env, stack);
        return stack && (!modern || item.item) && (!merge_is_space || !item.item || item.id != merge_id_);
    }

    bool matches_category(const PlayerInventoryView& inventory, const PlayerItemStack& stack,
                          int32_t slot, bool second_class) const {
        return stack.item && (second_class ? stack.id == stew_id_ : matches_inventory_splash(inventory, slot));
    }

private:
    Module33Stack describe(const PlayerItemStack& stack) const {
        Module33Stack value{};
        value.present = stack.stack != nullptr;
        if (stack.item) {
            value.empty = false;
            value.registry_id = stack.id;
            value.second = stack.id == stew_id_;
            value.merge_class = stack.id == merge_id_;
        }
        return value;
    }

    bool matches_splash(JNIEnv* env, const PlayerItemStack& stack) const {
        return stack.item && !effect_.empty() && splash_.matches(env, stack.stack, stack.item, effect_).value_or(false);
    }

    bool matches_inventory_splash(const PlayerInventoryView& inventory, int32_t slot) const {
        return inventory.main_stack_matches_splash(slot, splash_, effect_).value_or(false);
    }

    PlayerItemStack item_info(JNIEnv* env, jobject stack) const {
        const auto item = stack && item_ ? checked_jni(env, env->CallObjectMethod(stack, item_)) : nullptr;
        if (!item || !id_) {
            return PlayerItemStack{stack};
        }
        const auto id = env->CallStaticIntMethod(item_type_, id_, item);
        return !clear_jni_error(env) && id != 0 ? PlayerItemStack{stack, item, id} : PlayerItemStack{stack};
    }

    jclass item_type_ = nullptr;
    jmethodID item_ = nullptr, id_ = nullptr;
    jfieldID count_ = nullptr;
    int32_t stew_id_ = 0, merge_id_ = 0;
    SplashEffects splash_;
    std::string_view effect_;
};

struct Module33Inputs {
    JNIEnv* env;
    GameVersion version;
    jclass client_type;
    jobject player, world, settings;
    const JniClassLookup& lookup;
    ContainerMenu menu;
    const Module33RefillQueries& outputs;
    void (*click_slot_at)(void*, int32_t, int32_t);
    bool allow_axe;
    int32_t item_mode;
    std::string_view effect;
    world_entities::EntitySample& inventory_sample;

    bool modern() const { return version == GameVersion::modern; }

    int32_t binding_virtual_key(int32_t logical_slot) {
        if (!keys_read_) {
            keys_read_ = true;
            if (keys_.bind(env, version, client_type, settings)) {
                hotbar_keys_ = keys_.hotbar_virtual_keys(key_conversion);
            }
        }
        if (logical_slot >= first_hotbar_binding && logical_slot < first_hotbar_binding + hotbar_size) {
            return hotbar_keys_[static_cast<std::size_t>(logical_slot - first_hotbar_binding)];
        }
        const auto binding = static_cast<Module39Binding>(logical_slot);
        return keys_.converted_key(binding, key_conversion);
    }

    bool inventory_available() {
        if (!shared_inventory_) {
            const auto inventory = PlayerInventoryView::read(env, version, client_type, inventory_sample);
            if (!inventory || !inventory->object()) {
                return false;
            }
            shared_inventory_.emplace(*inventory);
            const auto type = lookup.find(modern() ? "cox" : "wm");
            inventory_at_ = type ? get_method(env, type, "a", modern() ? "(I)Lcwq;" : "(I)Lzx;") : nullptr;
        }
        return inventory_at_ != nullptr;
    }

    bool inventory_slot_occupied(int32_t slot, bool merge_is_space) {
        const auto* reader = modern() || merge_is_space ? &stack_reader() : nullptr;
        const LocalFrame refs(env);
        if (!refs) {
            return false;
        }
        const auto stack = checked_jni(env, env->CallObjectMethod(shared_inventory_->object(), inventory_at_, slot));
        return stack && (!reader || reader->occupied(env, stack, modern(), merge_is_space));
    }

    Module33Stack inventory_stack(int32_t slot) {
        if (slot < 0 || slot >= inventory_size || !inventory_available()) {
            return {};
        }
        const auto stack = shared_inventory_->main_stack(slot);
        auto& reader = stack_reader();
        return stack ? reader.read_phase_two(*shared_inventory_, *stack, slot, item_mode) : Module33Stack{};
    }

    bool inventory_category_matches(int32_t slot, bool second_class) {
        const auto stack = shared_inventory_->main_stack(slot);
        auto& reader = stack_reader();
        return stack && reader.matches_category(*shared_inventory_, *stack, slot, second_class);
    }

    int32_t hotbar_weapon_slot() {
        return inventory_available() ? shared_inventory_->first_weapon_slot(allow_axe).value_or(-1) : -1;
    }

    Module33Stack menu_stack(int32_t slot) {
        if (slot < 0 || slot >= menu.size().value_or(0)) {
            return {};
        }
        auto& reader = stack_reader();
        const LocalFrame refs(env, 10);
        return refs ? reader.read(env, menu.stack(slot)) : Module33Stack{};
    }

    std::optional<float> current_health() const {
        return MushroomStewInputs(env, version, client_type, player).current_health();
    }

    bool nearby_player(float range) const {
        const LocalFrame refs(env);
        return refs && read_nearest_player(env, version, client_type, world, player, nullptr, 0.0f, range);
    }

    void transfer_slot(int32_t slot, bool shift_click) {
        if (!shift_click) {
            menu.quick_move(slot);
        } else if (click_slot_at) {
            if (const auto point = menu.slot_center(slot)) {
                click_slot_at(outputs.context, point->x, point->y);
            }
        }
    }

    Module33RefillQueries queries() {
        Module33RefillQueries result{};
        result.context = this;
        result.binding_virtual_key = [](void* context, int32_t slot) { return from(context).binding_virtual_key(slot); };
        result.inventory_available = [](void* context) { return from(context).inventory_available(); };
        result.inventory_slot_occupied = [](void* context, int32_t slot, bool merge_is_space) {
            return from(context).inventory_slot_occupied(slot, merge_is_space);
        };
        result.inventory_stack = [](void* context, int32_t slot) { return from(context).inventory_stack(slot); };
        result.inventory_category_matches = [](void* context, int32_t slot, bool second_class) {
            return from(context).inventory_category_matches(slot, second_class);
        };
        result.hotbar_weapon_slot = [](void* context) { return from(context).hotbar_weapon_slot(); };
        result.menu_size = [](void* context) { return from(context).menu.size(); };
        result.menu_stack = [](void* context, int32_t slot) { return from(context).menu_stack(slot); };
        result.current_health = [](void* context) { return from(context).current_health(); };
        result.nearby_player = [](void* context, float range) { return from(context).nearby_player(range); };
        result.transfer_slot = [](void* context, int32_t slot, bool shift) { from(context).transfer_slot(slot, shift); };
        if (outputs.set_filter) {
            result.set_filter = [](void* context, int32_t index, int32_t value) {
                const auto& out = from(context).outputs;
                out.set_filter(out.context, index, value);
            };
        }
        if (outputs.send_shift) {
            result.send_shift = [](void* context, bool modern, bool down) {
                const auto& out = from(context).outputs;
                out.send_shift(out.context, modern, down);
            };
        }
        if (outputs.schedule_key) {
            result.schedule_key = [](void* context, Module33KeyRoute route, int32_t key, bool down, uint64_t delay) {
                const auto& out = from(context).outputs;
                out.schedule_key(out.context, route, key, down, delay);
            };
        }
        if (outputs.key_down) {
            result.key_down = [](void* context, int32_t key) {
                const auto& out = from(context).outputs;
                return out.key_down(out.context, key);
            };
        }
        if (outputs.clock_ms) {
            result.clock_ms = [](void* context) {
                const auto& out = from(context).outputs;
                return out.clock_ms(out.context);
            };
        }
        if (outputs.random_unit) {
            result.random_unit = [](void* context) {
                const auto& out = from(context).outputs;
                return out.random_unit(out.context);
            };
        }
        return result;
    }

    Module39Keys keys_{};
    std::array<int32_t, hotbar_size> hotbar_keys_{};
    std::optional<PlayerInventoryView> shared_inventory_{};
    RefillStackReader stacks_{};
    jmethodID inventory_at_ = nullptr;
    bool keys_read_ = false, stacks_bound_ = false;

private:
    static Module33Inputs& from(void* context) { return *static_cast<Module33Inputs*>(context); }

    RefillStackReader& stack_reader() {
        if (!stacks_bound_) {
            stacks_bound_ = true;
            stacks_.bind(env, lookup, modern(), effect);
        }
        return stacks_;
    }

};

}

void Minecraft::sample_module33_refill(JNIEnv* env, GameVersion version, const Module33RefillOptions* options,
                                        Module33Refill& state, bool phase_five, bool input_allowed, bool allow_axe,
                                        uint64_t now_ms, std::string_view effect_substring,
                                        const Module33RefillQueries& outputs,
                                        void (*click_slot_at)(void*, int32_t, int32_t)) {
    Module33RefillFrame frame{};
    frame.modern_input = version == GameVersion::modern;
    frame.version = host_selection();
    frame.now_ms = now_ms;
    if (!options) {
        frame.partial_tick = 1.0f;
        if (env && !env->ExceptionCheck()) {
            const LocalFrame refs(env);
            const auto client = refs && client_class_ && instance_
                ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
            frame.partial_tick = read_render_partial_tick(env, version, client_class_, client, 1.0f).value_or(0.0f);
        }
        state.deactivate(frame, outputs);
        return;
    }
    if (!env || env->ExceptionCheck() || (phase_five && !input_allowed)) {
        return;
    }
    const LocalFrame refs(env, 64);
    if (!refs || !world_frame_available() || !world_view_client_ || !current_screen_) {
        return;
    }
    const auto screen = env->GetObjectField(world_view_client_, current_screen_);
    if (clear_jni_error(env)) {
        return;
    }
    const JniClassLookup lookup(env, client_class_);
    const auto inventory_type = screen ? lookup.find(frame.modern_input ? "fwc" : "azc") : nullptr;
    frame.has_player = frame.has_world = frame.has_settings = true;
    frame.interactable = input_allowed && !screen;
    frame.inventory_open = inventory_type && env->IsInstanceOf(screen, inventory_type);
    const auto effect = options->item_mode == 1 ? std::string_view{} : effect_substring;
    Module33Inputs inputs{env, version, client_class_, world_view_player_, world_view_world_, world_view_settings_, lookup,
                          ContainerMenu(env, version, lookup, world_view_client_, screen,
                                        {display_window_, display_width_, display_height_}),
                          outputs, click_slot_at, allow_axe, options->item_mode, effect, world_view_player_sample_};
    if (phase_five) {
        frame.partial_tick = read_render_partial_tick(env, version, client_class_, world_view_client_, 1.0f).value_or(0.0f);
        state.phase5(*options, frame, inputs.queries());
    } else {
        state.phase2(*options, frame, inputs.queries());
    }
}

}
