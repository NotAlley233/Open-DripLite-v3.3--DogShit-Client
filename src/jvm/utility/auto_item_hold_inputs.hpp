#pragma once

#include "../../modules/utility/auto_item_hold.hpp"
#include "auto_item_inputs.hpp"

namespace opendrip {

// Used within the caller's active JNI local frame.
class BlockingAxeHoldInputs {
public:
    BlockingAxeHoldInputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player);

    bool inventory_available() const;
    BlockingAxeHoldQueries queries();
    bool eligible() const;
    std::optional<BlockingAxeHoldAges> ages() const;
    std::optional<BlockingAxeHoldAim> aim() const;

private:
    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    jobject player_;
    mutable bool inventory_read_ = false;
    mutable std::optional<BlockingAxeInput> inventory_;
};

}
