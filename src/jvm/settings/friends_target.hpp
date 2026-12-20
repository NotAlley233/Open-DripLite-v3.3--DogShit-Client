#pragma once

#include <jni.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace opendrip {

enum class GameVersion;
class JniClassLookup;

using BlockHitCell = std::array<std::int32_t, 3>;

class CrosshairSampleScope {
public:
    explicit CrosshairSampleScope(JNIEnv* env);
    ~CrosshairSampleScope();

    CrosshairSampleScope(const CrosshairSampleScope&) = delete;
    CrosshairSampleScope& operator=(const CrosshairSampleScope&) = delete;

    void reset();

private:
    friend void invalidate_crosshair_sample(JNIEnv* env);
    friend std::optional<jobject> read_crosshair_hit(JNIEnv*, GameVersion, jclass, jobject, jfieldID);
    friend std::optional<int> read_crosshair_hit_kind(JNIEnv*, GameVersion, jobject, std::optional<int>);
    friend std::optional<BlockHitCell> read_crosshair_block_cell(JNIEnv*, GameVersion, const JniClassLookup&, jobject);

    JNIEnv* env_;
    CrosshairSampleScope* previous_;
    jobject client_ = nullptr;
    jobject hit_ = nullptr;
    std::optional<int> kind_;
    std::optional<BlockHitCell> block_cell_;
};

void invalidate_crosshair_sample(JNIEnv* env);

// An engaged null reports a missing host hit. A non-null reference belongs to the caller's JNI frame.
std::optional<jobject> read_crosshair_hit(JNIEnv* env, GameVersion version, jclass client_type,
                                         jobject client, jfieldID field = nullptr);
std::optional<int> read_crosshair_hit_kind(JNIEnv* env, GameVersion version, jobject hit,
                                          std::optional<int> empty_kind = std::nullopt);
std::optional<BlockHitCell> read_block_hit_cell(JNIEnv* env, GameVersion version, const JniClassLookup& lookup,
                                               jobject hit);
std::optional<BlockHitCell> read_crosshair_block_cell(JNIEnv* env, GameVersion version, const JniClassLookup& lookup,
                                                     jobject hit);
// Rebuilds the world-query position from the wrapper's coordinates. The caller owns the JNI reference.
jobject make_block_position(JNIEnv* env, GameVersion version, const JniClassLookup& lookup, BlockHitCell cell);

// The result is a local reference owned by the caller's JNI frame.
jobject radar_target_player(JNIEnv* env, GameVersion version, jclass client_type, jobject client);
std::optional<std::string> radar_player_name(JNIEnv* env, GameVersion version, jobject player);
std::optional<int> radar_crosshair_type(JNIEnv* env, GameVersion version, jclass client_type, jobject client);
// The result is a local reference owned by the caller's JNI frame.
jobject read_crosshair_entity(JNIEnv* env, GameVersion version, jclass client_type, jobject client);

}
