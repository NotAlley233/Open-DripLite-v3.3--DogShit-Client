#pragma once

#include <jni.h>

#include <array>
#include <cstdint>
#include <optional>

namespace opendrip {

enum class GameVersion;
class JniClassLookup;

struct ContainerDisplayFields {
    jfieldID window;
    jfieldID width;
    jfieldID height;
};

struct ContainerSlotPoint {
    int32_t x;
    int32_t y;
};

// Construct and first sample from the caller's JNI local frame.
class ContainerMenu {
public:
    ContainerMenu(JNIEnv* env, GameVersion version, const JniClassLookup& lookup, jobject client,
                  jobject screen, ContainerDisplayFields display) noexcept;
    std::optional<int32_t> size();
    jobject stack(int32_t slot);
    void quick_move(int32_t slot);
    std::optional<ContainerSlotPoint> slot_center(int32_t slot);

private:
    bool valid_slot(int32_t slot);
    std::optional<std::array<int32_t, 4>> dimensions() const;

    JNIEnv* env_;
    bool modern_;
    const JniClassLookup& lookup_;
    jobject client_;
    jobject screen_;
    ContainerDisplayFields display_;
    jobject menu_ = nullptr;
    jclass screen_type_ = nullptr;
    jclass menu_type_ = nullptr;
    jobjectArray stacks_ = nullptr;
    std::optional<int32_t> size_;
    bool sampled_ = false;
};

}
