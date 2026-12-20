#pragma once

#include "../../modules/utility/auto_item_buckets.hpp"
#include "../jni_objects.hpp"
#include "auto_item_inputs.hpp"

namespace opendrip {

namespace world_entities {
class WorldEntityFrame;
}

// Use within the caller's active JNI local frame.
class BlockingAxeBucketInputs final : public BlockingAxeBucketQueries {
public:
    BlockingAxeBucketInputs(JNIEnv* env, GameVersion version, jclass client_type, jobject client, jobject player,
                            world_entities::WorldEntityFrame& entities, jobject frame_player);

    bool observe_motion(BlockingAxeBuckets& buckets);
    const std::optional<BlockingAxeInput>& inventory() const { return inventory_; }

    std::optional<int32_t> prepare() override;
    std::optional<int32_t> age() override;
    BlockingAxeBucketHitKind hit_kind() override;
    bool burning() override;
    std::optional<BlockingAxeBucketCell> block_cell() override;
    std::optional<TrajectoryBounds> local_bounds() override;
    std::optional<double> water_y() override;
    std::optional<int32_t> item_id(int32_t slot) override;
    std::optional<BlockingAxeBucketHit> lava_pick() override;
    bool lava_player_at(const BlockingAxeBucketCell& cell) override;

private:
    std::optional<double> read_axis(std::size_t axis);
    std::optional<int32_t> read_item_id(int32_t slot);
    bool bind_items();

    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    jobject client_;
    jobject player_;
    world_entities::WorldEntityFrame& entities_;
    jobject frame_player_;
    JniClassLookup lookup_;
    jclass entity_type_ = nullptr;
    jobject hit_ = nullptr;
    std::optional<BlockingAxeBucketHitKind> kind_;
    std::optional<BlockingAxeInput> inventory_;
    jclass inventory_type_ = nullptr;
    double player_y_ = std::numeric_limits<double>::max();
    int32_t player_age_ = -1;
    jclass item_type_ = nullptr;
    jmethodID slot_ = nullptr;
    jmethodID item_ = nullptr;
    jmethodID id_ = nullptr;
    std::array<std::optional<int32_t>, 9> item_ids_{};
};

// A delayed slot restore needs only the inventory. Use write_blocking_axe_slot for both writes.
std::optional<BlockingAxeInput> read_blocking_axe_bucket_inventory(
    JNIEnv* env, GameVersion version, jclass client_type, jobject player);

}
