#include "container_menu.hpp"

#include "minecraft.hpp"
#include "world_entities.hpp"

#include <cmath>
#include <cstring>
#include <limits>

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

jobject read_object(JNIEnv* env, jobject object, jclass type, const char* name, const char* signature) {
    const auto field = object && type ? get_field(env, type, name, signature) : nullptr;
    return field ? checked_jni(env, env->GetObjectField(object, field)) : nullptr;
}

std::optional<int32_t> read_int(JNIEnv* env, jobject object, jfieldID field) {
    if (!object || !field) {
        return std::nullopt;
    }
    const auto value = env->GetIntField(object, field);
    return clear_jni_error(env) ? std::nullopt : std::optional<int32_t>(value);
}

std::optional<int32_t> logical_dimension(double value) {
    const auto result = std::ceil(value);
    if (!(result >= 1.0 && result <= (std::numeric_limits<int32_t>::max)())) {
        return std::nullopt;
    }
    return static_cast<int32_t>(result);
}

int32_t slot_axis(int32_t origin, int32_t slot, uint32_t inset, int32_t physical, int32_t logical) {
    const auto position = static_cast<uint32_t>(origin) + static_cast<uint32_t>(slot) + inset;
    const auto product = position * static_cast<uint32_t>(physical);
    int32_t signed_product;
    std::memcpy(&signed_product, &product, sizeof(signed_product));
    return signed_product / logical;
}

}

ContainerMenu::ContainerMenu(JNIEnv* env, GameVersion version, const JniClassLookup& lookup, jobject client,
                             jobject screen, ContainerDisplayFields display) noexcept
    : env_(env), modern_(version == GameVersion::modern), lookup_(lookup), client_(client), screen_(screen),
      display_(display) {}

std::optional<int32_t> ContainerMenu::size() {
    if (sampled_) {
        return size_;
    }
    sampled_ = true;
    screen_type_ = screen_ ? lookup_.find(modern_ ? "fvb" : "ayl") : nullptr;
    if (!screen_type_ || !env_->IsInstanceOf(screen_, screen_type_)) {
        return std::nullopt;
    }
    menu_ = read_object(env_, screen_, screen_type_, modern_ ? "z" : "h", modern_ ? "Lcsd;" : "Lxi;");
    menu_type_ = menu_ ? lookup_.find(modern_ ? "csd" : "xi") : nullptr;
    const auto read_items = menu_type_ ? get_method(env_, menu_type_, modern_ ? "c" : "a",
        modern_ ? "()Lka;" : "()Ljava/util/List;") : nullptr;
    const auto items = read_items ? checked_jni(env_, env_->CallObjectMethod(menu_, read_items)) : nullptr;
    const auto wrapper = modern_ && items ? lookup_.find("ka") : nullptr;
    const auto list = modern_ ? read_object(env_, items, wrapper, "a", "Ljava/util/List;") : items;
    const auto type = list ? checked_jni(env_, host_find_class(env_, "java/util/List")) : nullptr;
    const auto to_array = type ? get_method(env_, type, "toArray", "()[Ljava/lang/Object;") : nullptr;
    stacks_ = to_array ? static_cast<jobjectArray>(checked_jni(env_, env_->CallObjectMethod(list, to_array))) : nullptr;
    if (stacks_) {
        const auto length = env_->GetArrayLength(stacks_);
        if (!clear_jni_error(env_)) {
            size_ = length;
        }
    }
    return size_;
}

bool ContainerMenu::valid_slot(int32_t slot) {
    return slot >= 0 && slot < size().value_or(0);
}

jobject ContainerMenu::stack(int32_t slot) {
    return valid_slot(slot) ? checked_jni(env_, env_->GetObjectArrayElement(stacks_, slot)) : nullptr;
}

void ContainerMenu::quick_move(int32_t slot) {
    if (!valid_slot(slot)) {
        return;
    }
    const LocalFrame refs(env_);
    const auto click = refs ? get_method(env_, screen_type_, "a", modern_ ? "(Lcua;IILcso;)V" : "(Lyg;III)V") : nullptr;
    if (!click) {
        return;
    }
    if (modern_) {
        const auto mode = world_entities::get_static_object(env_, lookup_.find("cso"), "b", "Lcso;");
        if (!mode) {
            return;
        }
        env_->CallVoidMethod(screen_, click, static_cast<jobject>(nullptr), static_cast<jint>(slot), jint{0}, mode);
    } else {
        env_->CallVoidMethod(screen_, click, static_cast<jobject>(nullptr), static_cast<jint>(slot), jint{0}, jint{1});
    }
    clear_jni_error(env_);
}

std::optional<std::array<int32_t, 4>> ContainerMenu::dimensions() const {
    if (modern_ && !display_.window) {
        return std::nullopt;
    }
    const auto window = modern_ ? checked_jni(env_, env_->GetObjectField(client_, display_.window)) : client_;
    const auto width = read_int(env_, window, display_.width);
    const auto height = read_int(env_, window, display_.height);
    if (!width || !height || *width <= 0 || *height <= 0) {
        return std::nullopt;
    }
    std::optional<int32_t> logical_width, logical_height;
    if (modern_) {
        const auto type = lookup_.find("fey");
        if (type) {
            logical_width = read_int(env_, window, get_field(env_, type, "u", "I"));
            logical_height = read_int(env_, window, get_field(env_, type, "v", "I"));
        }
    } else {
        const auto type = lookup_.find("avr");
        const auto constructor = type ? get_method(env_, type, "<init>", "(Lave;)V") : nullptr;
        const auto resolution = constructor ? checked_jni(env_, env_->NewObject(type, constructor, client_)) : nullptr;
        const auto read_width = resolution ? get_method(env_, type, "c", "()D") : nullptr;
        const auto read_height = resolution ? get_method(env_, type, "d", "()D") : nullptr;
        if (read_width && read_height) {
            const auto x = env_->CallDoubleMethod(resolution, read_width);
            if (!clear_jni_error(env_)) {
                const auto y = env_->CallDoubleMethod(resolution, read_height);
                if (!clear_jni_error(env_)) {
                    logical_width = logical_dimension(x);
                    logical_height = logical_dimension(y);
                }
            }
        }
    }
    if (!logical_width || !logical_height || *logical_width <= 0 || *logical_height <= 0) {
        return std::nullopt;
    }
    return std::array<int32_t, 4>{*width, *height, *logical_width, *logical_height};
}

std::optional<ContainerSlotPoint> ContainerMenu::slot_center(int32_t slot) {
    if (!valid_slot(slot)) {
        return std::nullopt;
    }
    const LocalFrame refs(env_, 12);
    const auto sizes = refs ? dimensions() : std::nullopt;
    if (!sizes) {
        return std::nullopt;
    }
    const auto& [width, height, logical_width, logical_height] = *sizes;
    const auto left = read_int(env_, screen_, get_field(env_, screen_type_, modern_ ? "C" : "i", "I"));
    const auto top = read_int(env_, screen_, get_field(env_, screen_type_, modern_ ? "D" : "r", "I"));
    const auto at = get_method(env_, menu_type_, modern_ ? "b" : "a", modern_ ? "(I)Lcua;" : "(I)Lyg;");
    const auto target = at ? checked_jni(env_, env_->CallObjectMethod(menu_, at, slot)) : nullptr;
    const auto type = target ? lookup_.find(modern_ ? "cua" : "yg") : nullptr;
    if (!type || !left || !top) {
        return std::nullopt;
    }
    const auto x = read_int(env_, target, get_field(env_, type, modern_ ? "e" : "f", "I"));
    const auto y = read_int(env_, target, get_field(env_, type, modern_ ? "f" : "g", "I"));
    if (!x || !y) {
        return std::nullopt;
    }
    return ContainerSlotPoint{slot_axis(*left, *x, 8, width, logical_width),
                              slot_axis(*top, *y, 7, height, logical_height)};
}

}
