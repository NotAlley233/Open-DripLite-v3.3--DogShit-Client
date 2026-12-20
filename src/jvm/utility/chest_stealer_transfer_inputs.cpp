#include "../minecraft.hpp"

#include "../container_menu.hpp"
#include "../visual/fireballs_camera.hpp"
#include "chest_stealer_item_inputs.hpp"
#include "block_in_keys.hpp"
#include "../player_inventory.hpp"
#include "../world_entities.hpp"
#include "../../modules/utility/chest_stealer_transfer.hpp"

#include <memory>

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

constexpr int32_t first_hotbar_binding = 0x1000;
constexpr int32_t inventory_slots = 36;
constexpr int32_t armor_slots = 4;

class Module15Inputs {
public:
    Module15Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject client, jobject world,
                   jobject settings, jobject screen, const JniClassLookup& lookup, ContainerDisplayFields display,
                   bool allow_axe, const std::array<std::string_view, 2>& titles, const Module15TransferQueries& outputs,
                   void (*click_slot_at)(void*, int32_t, int32_t), world_entities::EntitySample& player_sample)
        : env_(env), version_(version), client_type_(client_type), settings_(settings), screen_(screen),
          lookup_(lookup), menu_(env, version, lookup, client, screen, display),
          items_(env, version, client_type, world, allow_axe), titles_(titles), outputs_(outputs),
          click_slot_at_(click_slot_at), player_sample_(player_sample), allow_axe_(allow_axe) {}

    Module15TransferQueries queries() {
        return {
            this,
            [](void* context, int32_t slot) { return from(context).binding_virtual_key(slot); },
            [](void* context) { return from(context).inventory_available(); },
            [](void* context, int32_t slot) { return from(context).inventory_item(slot); },
            [](void* context) { return from(context).supported_container(); },
            [](void* context) { return from(context).matches_title(); },
            [](void* context, std::vector<Module15Item>& container, std::vector<Module15Item>& inventory) {
                return from(context).read_plan(container, inventory);
            },
            [](void* context) { return from(context).menu_.size().has_value(); },
            [](void* context, int32_t slot) { return from(context).menu_item(slot); },
            [](void* context, int32_t slot, bool shift) { from(context).transfer(slot, shift); },
            [](void* context, int32_t index, int32_t value) {
                const auto& out = from(context).outputs_;
                if (out.set_filter) {
                    out.set_filter(out.context, index, value);
                }
            },
            [](void* context, bool modern, bool pressed) {
                const auto& out = from(context).outputs_;
                if (out.send_shift) {
                    out.send_shift(out.context, modern, pressed);
                }
            },
            [](void* context, ContainerKeyRoute route, int32_t key, bool pressed, uint64_t delay) {
                const auto& out = from(context).outputs_;
                if (out.schedule_key) {
                    out.schedule_key(out.context, route, key, pressed, delay);
                }
            },
            [](void* context, int32_t key) {
                const auto& out = from(context).outputs_;
                return out.key_down && out.key_down(out.context, key);
            },
            [](void* context) {
                const auto& out = from(context).outputs_;
                return out.clock_ms ? out.clock_ms(out.context) : 0;
            },
            [](void* context) {
                const auto& out = from(context).outputs_;
                return out.random_unit ? out.random_unit(out.context) : 0.0;
            },
            [](void* context) { return from(context).hotbar_weapon_slot(); },
            [](void* context, int32_t slot) { return from(context).inventory_has_space(slot); },
        };
    }

private:
    static Module15Inputs& from(void* context) { return *static_cast<Module15Inputs*>(context); }
    bool modern() const { return version_ == GameVersion::modern; }

    int32_t binding_virtual_key(int32_t slot) {
        const auto conversion = modern() ? HotbarKeyConversion::input_filter : HotbarKeyConversion::scan_code;
        if (!keys_sampled_) {
            keys_sampled_ = true;
            if (keys_.bind(env_, version_, client_type_, settings_)) {
                hotbar_ = keys_.hotbar_virtual_keys(conversion);
            }
        }
        if (slot >= first_hotbar_binding && slot < first_hotbar_binding + static_cast<int32_t>(hotbar_.size())) {
            return hotbar_[static_cast<std::size_t>(slot - first_hotbar_binding)];
        }
        return keys_.converted_key(static_cast<Module39Binding>(slot), conversion);
    }

    bool inventory_available() {
        if (!inventory_) {
            const auto view = world_entities::PlayerInventoryView::read(env_, version_, client_type_, player_sample_);
            if (!view || !view->object()) {
                return false;
            }
            inventory_.emplace(*view);
        }
        return true;
    }

    Module15TransferStack inventory_item(int32_t slot) const {
        const auto stack = inventory_->main_stack(slot);
        return stack && stack->item ? Module15TransferStack{true, false, false, 0, 0, stack->id}
                                    : Module15TransferStack{};
    }

    int32_t inventory_count(int32_t slot, jobject stack) {
        auto& count = stack_limits_[slot].count;
        if (count == -1) {
            count = items_.stack_count(stack);
        }
        return count;
    }

    bool inventory_has_space(int32_t slot) {
        const auto stack = inventory_->main_stack(slot);
        if (!stack || !stack->item || !items_.bind()) {
            return false;
        }
        const auto count = inventory_count(slot, stack->stack);
        auto& maximum = stack_limits_[slot].maximum;
        if (maximum == -1) {
            maximum = items_.maximum_count(stack->stack);
        }
        return count < maximum;
    }

    int32_t hotbar_weapon_slot() {
        return inventory_available() ? inventory_->first_weapon_slot(allow_axe_).value_or(-1) : -1;
    }

    bool supported_container() const {
        if (modern()) {
            return true;
        }
        const auto chest = lookup_.find("ayr");
        return !chest || env_->IsInstanceOf(screen_, chest);
    }

    jstring read_title() const {
        jobject component = nullptr;
        if (modern()) {
            const auto screen_type = lookup_.find("fum");
            const auto get_title = screen_type ? get_method(env_, screen_type, "n", "()Lwp;") : nullptr;
            component = get_title ? checked_jni(env_, env_->CallObjectMethod(screen_, get_title)) : nullptr;
        } else {
            const auto chest = lookup_.find("ayr");
            if (!chest || !env_->IsInstanceOf(screen_, chest)) {
                return nullptr;
            }
            const auto lower = get_field(env_, chest, "w", "Log;");
            const auto chest_storage = lower ? checked_jni(env_, env_->GetObjectField(screen_, lower)) : nullptr;
            const auto inventory_type = chest_storage ? lookup_.find("og") : nullptr;
            const auto get_title = inventory_type ? get_method(env_, inventory_type, "f_", "()Leu;") : nullptr;
            component = get_title ? checked_jni(env_, env_->CallObjectMethod(chest_storage, get_title)) : nullptr;
        }
        const auto type = component ? lookup_.find(modern() ? "wp" : "eu") : nullptr;
        const auto text = type ? get_method(env_, type, modern() ? "getString" : "c", "()Ljava/lang/String;") : nullptr;
        return text ? static_cast<jstring>(checked_jni(env_, env_->CallObjectMethod(component, text))) : nullptr;
    }

    std::optional<bool> matches_title() const {
        const LocalFrame refs(env_, 12);
        const auto title = refs ? read_title() : nullptr;
        if (!title) {
            return std::nullopt;
        }
        const auto release = [this, title](const char* chars) { env_->ReleaseStringUTFChars(title, chars); };
        const std::unique_ptr<const char, decltype(release)> chars(env_->GetStringUTFChars(title, nullptr), release);
        if (clear_jni_error(env_) || !chars) {
            return std::nullopt;
        }
        const std::string_view text(chars.get());
        return (!titles_[0].empty() && text.find(titles_[0]) != std::string_view::npos) ||
               (!titles_[1].empty() && text.find(titles_[1]) != std::string_view::npos);
    }

    bool read_plan(std::vector<Module15Item>& container, std::vector<Module15Item>& inventory) {
        const auto menu_size = menu_.size();
        if (!menu_size || !inventory_available() || !items_.bind(true)) {
            return false;
        }
        for (int32_t slot = 0; slot < *menu_size - inventory_slots; ++slot) {
            const LocalFrame refs(env_, 12);
            if (!refs) {
                return false;
            }
            if (const auto item = items_.read(menu_.stack(slot), slot)) {
                container.push_back(*item);
            }
        }
        for (int32_t slot = 0; slot < inventory_slots + armor_slots; ++slot) {
            const auto stack = slot < inventory_slots ? inventory_->main_stack(slot)
                                                      : inventory_->armor_stack(slot - inventory_slots);
            if (!stack || !stack->item) {
                continue;
            }
            const auto count = inventory_count(slot, stack->stack);
            if (const auto item = items_.read(*stack, slot, count)) {
                inventory.push_back(*item);
            }
        }
        return true;
    }

    Module15TransferStack menu_item(int32_t slot) {
        if (slot < 0 || slot >= menu_.size().value_or(0) || !items_.bind()) {
            return {};
        }
        const LocalFrame refs(env_, 8);
        return refs ? items_.transfer_stack(menu_.stack(slot)) : Module15TransferStack{};
    }

    void transfer(int32_t slot, bool shift) {
        if (!shift) {
            menu_.quick_move(slot);
        } else if (click_slot_at_) {
            if (const auto point = menu_.slot_center(slot)) {
                click_slot_at_(outputs_.context, point->x, point->y);
            }
        }
    }

    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    jobject settings_, screen_;
    const JniClassLookup& lookup_;
    ContainerMenu menu_;
    Module15ItemInputs items_;
    const std::array<std::string_view, 2>& titles_;
    const Module15TransferQueries& outputs_;
    void (*click_slot_at_)(void*, int32_t, int32_t);
    world_entities::EntitySample& player_sample_;
    bool allow_axe_;
    Module39Keys keys_;
    std::array<int32_t, 9> hotbar_{};
    std::optional<world_entities::PlayerInventoryView> inventory_;
    struct StackLimits {
        int32_t count = -1;
        int32_t maximum = -1;
    };
    std::array<StackLimits, inventory_slots + armor_slots> stack_limits_{};
    bool keys_sampled_ = false;
};

}

void Minecraft::sample_module15_transfer(JNIEnv* env, GameVersion version, const Module15TransferOptions* options,
                                         Module15Transfer& state, bool phase_five, bool input_allowed, bool allow_axe,
                                         const std::array<std::string_view, 2>& titles,
                                         const Module15TransferQueries& outputs,
                                         void (*click_slot_at)(void*, int32_t, int32_t)) {
    Module15TransferFrame frame{};
    frame.modern_input = version == GameVersion::modern;
    frame.version = host_selection();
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
    const LocalFrame refs(env, 96);
    if (!refs || !world_frame_available() || !world_view_client_ || !current_screen_) {
        return;
    }
    const auto screen = env->GetObjectField(world_view_client_, current_screen_);
    if (clear_jni_error(env)) {
        return;
    }
    const JniClassLookup lookup(env, client_class_);
    const auto inventory_type = screen ? lookup.find(frame.modern_input ? "fwc" : "azc") : nullptr;
    const auto container_type = screen ? lookup.find(frame.modern_input ? "fvb" : "ayl") : nullptr;
    frame.has_player = frame.has_world = frame.has_settings = true;
    frame.inventory_open = inventory_type && env->IsInstanceOf(screen, inventory_type);
    frame.container_open = container_type && env->IsInstanceOf(screen, container_type);
    Module15Inputs inputs(env, version, client_class_, world_view_client_, world_view_world_, world_view_settings_,
                          screen, lookup, {display_window_, display_width_, display_height_}, allow_axe, titles,
                          outputs, click_slot_at, world_view_player_sample_);
    if (phase_five) {
        frame.partial_tick = read_render_partial_tick(env, version, client_class_, world_view_client_, 1.0f).value_or(0.0f);
        state.phase5(*options, frame, inputs.queries());
    } else {
        state.phase2(*options, frame, inputs.queries());
    }
}

}
