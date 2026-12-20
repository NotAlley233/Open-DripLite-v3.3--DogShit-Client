#pragma once

#include "../../modules/visual/bed_plates.hpp"

#include <jni.h>

namespace opendrip {

enum class GameVersion;

namespace world_entities {
class Coordinates;
class EntitySample;
}

using BlockDescriptionPalette = std::array<std::uint64_t, 256>;
using BedLabelPalette = BlockDescriptionPalette;

std::int32_t classify_block_description(std::uint64_t key);
std::uint64_t read_block_description_key(JNIEnv* env, jobject block, jmethodID description_method);

// Java references are local to the caller's frame.
class ChunkSectionReader {
public:
    using LegacyEntries = std::array<jchar, 4096>;

    struct Sections {
        jobjectArray array{};
        jint count{};
    };

    struct PackedEntries {
        jint bits{};
        std::vector<std::uint64_t> words;
    };

    struct PackedStorage {
        jlongArray array{};
        jint word_count{};
        jint bits{};
    };

    bool bind(JNIEnv* env, GameVersion version, jclass client_type, jobject world);
    std::optional<std::int32_t> minimum_y() const;
    Sections get_chunk(std::int32_t x, std::int32_t z) const;
    jobject get_section(Sections sections, std::int32_t y) const;
    bool legacy_entries(jobject section, LegacyEntries& entries) const;
    jobject modern_data(jobject section) const;
    bool read_palette(jobject data, BlockDescriptionPalette& keys, bool accept_air = false) const;
    PackedStorage packed_storage(jobject data) const;
    bool read_packed_words(PackedStorage storage, std::vector<jlong>& words) const;
    bool packed_entries(jobject data, PackedEntries& entries) const;
    jstring description(jobject block) const;
    std::uint64_t direct_description_key(jobject block) const;

private:
    JNIEnv* env_ = nullptr;
    jobject world_ = nullptr;
    bool modern_ = false;

    jmethodID minimum_y_ = nullptr;
    jmethodID get_chunk_ = nullptr;
    jmethodID get_block_ = nullptr;
    jmethodID description_ = nullptr;
    jfieldID sections_ = nullptr;
    jfieldID section_data_ = nullptr;
    jfieldID section_nonempty_ = nullptr;
    jfieldID container_data_ = nullptr;
    jfieldID data_palette_ = nullptr;
    jfieldID data_storage_ = nullptr;
    jmethodID palette_size_ = nullptr;
    jmethodID palette_value_ = nullptr;
    jmethodID storage_bits_ = nullptr;
    jmethodID storage_raw_ = nullptr;
    jmethodID storage_size_ = nullptr;
};

// All JVM references are local to the caller's tick frame.
class BedLabelWorldReader {
public:
    BedLabelWorldReader(world_entities::EntitySample& player, const world_entities::Coordinates& coordinates)
        : player_(player), coordinates_(coordinates) {}
    bool bind(JNIEnv* env, GameVersion version, jclass client_type, jobject world, BedLabelPalette& palette);
    BedLabelWorld world();

private:
    bool scan_chunk(std::int32_t chunk_x, std::int32_t chunk_z, std::int32_t sections,
                    std::int32_t minimum_y, std::vector<BedBlockPos>& append) const;
    void scan_legacy_section(jobject section, BedBlockPos base, std::vector<BedBlockPos>& append) const;
    void scan_modern_section(jobject section, BedBlockPos base, std::vector<BedBlockPos>& append) const;
    std::optional<std::array<double, 3>> player_position(BedLabelPositionRead read) const;
    std::optional<BedBlock> block(BedBlockPos position, BedBlockRead read) const;
    std::optional<std::int32_t> classify_shell(jobject block) const;
    bool solid(jobject block) const;
    std::optional<std::uint32_t> fallback_color(jobject block, bool read_color) const;

    JNIEnv* env_ = nullptr;
    jobject world_ = nullptr;
    BedLabelPalette* palette_ = nullptr;
    bool modern_ = false;
    ChunkSectionReader chunk_sections_;
    world_entities::EntitySample& player_;
    const world_entities::Coordinates& coordinates_;

    jclass position_type_ = nullptr;
    jclass block_type_ = nullptr;
    jmethodID position_constructor_ = nullptr;
    jmethodID get_state_ = nullptr;
    jmethodID get_block_ = nullptr;
    jmethodID block_id_ = nullptr;
    jmethodID default_state_ = nullptr;
    jmethodID solid_ = nullptr;
    jmethodID map_color_ = nullptr;
    jfieldID color_value_ = nullptr;
};

}
