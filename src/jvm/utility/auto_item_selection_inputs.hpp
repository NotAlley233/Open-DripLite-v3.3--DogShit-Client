#pragma once

#include "../../modules/utility/auto_item_selection.hpp"
#include "auto_item_inputs.hpp"

namespace opendrip {

// The adapter and any returned inventory reference belong to the caller's JNI local frame.
class BlockingAxeSelectionInputs {
public:
    BlockingAxeSelectionInputs(JNIEnv* env, GameVersion version, jclass client_type,
                               jobject client, jobject world, jobject player,
                               std::optional<bool>* mining_cache = nullptr);

    BlockingAxeSelectionQueries queries();
    std::optional<BlockingAxeInput> inventory();
    BlockingAxeSelectionHit hit();
    bool crouching() const;
    bool mining() const;
    BlockingAxeWeaponBar weapons();
    std::optional<BlockingAxeToolBar> tools();

private:
    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    jobject client_, world_, player_;
    std::optional<bool>* mining_cache_;
    bool inventory_read_ = false;
    std::optional<BlockingAxeInput> inventory_;
};

}
