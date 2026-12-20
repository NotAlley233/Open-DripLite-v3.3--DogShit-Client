#include "block_esp_world.hpp"

#include "../../modules/visual/block_esp_section.hpp"
#include "../jni_objects.hpp"
#include "../minecraft.hpp"

#include <algorithm>
#include <limits>

namespace opendrip {
namespace {

using BlockPosition = decltype(BlockHighlightRecord::position);

constexpr std::array<BlockPosition, 6> neighbors{{
    {0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0},
}};
constexpr auto invalid_section = std::numeric_limits<std::int32_t>::min();

std::int32_t add_coordinate(std::int32_t base, std::int32_t offset) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(base) + static_cast<std::uint32_t>(offset));
}

std::int32_t section_base(std::int32_t section, std::int32_t offset = 0) {
    return add_coordinate(static_cast<std::int32_t>(static_cast<std::uint32_t>(section) * 16u), offset);
}

BlockPosition neighbor_position(const BlockPosition& base, const BlockPosition& offset) {
    return {add_coordinate(base[0], offset[0]), add_coordinate(base[1], offset[1]),
            add_coordinate(base[2], offset[2])};
}

std::size_t section_index(const BlockPosition& position) {
    return static_cast<std::size_t>((position[1] & 15) * 256 + (position[2] & 15) * 16 + (position[0] & 15));
}

class ValidationColumn {
public:
    ValidationColumn(JNIEnv* env, const ChunkSectionReader& reader) : env_(env), reader_(reader) {}

    bool select(const BlockPosition& position, bool start_record) {
        const auto x = position[0] >> 4;
        const auto z = position[2] >> 4;
        if (x == x_ && z == z_ && (sections_.array || !start_record)) {
            return false;
        }
        if (sections_.array) {
            env_->DeleteLocalRef(sections_.array);
        }
        sections_ = reader_.get_chunk(x, z);
        if (start_record) {
            x_ = x;
            z_ = z;
        } else {
            // Both workers retain Z and copy the neighbor's Z into the cached X on a column change.
            x_ = z;
        }
        return true;
    }

    bool available() const { return sections_.array != nullptr; }

    jobject section(std::int32_t y) const { return reader_.get_section(sections_, y); }

private:
    JNIEnv* env_;
    const ChunkSectionReader& reader_;
    ChunkSectionReader::Sections sections_{};
    std::int32_t x_{}, z_{};
};

class LegacyValidationSection {
public:
    LegacyValidationSection(JNIEnv* env, const ChunkSectionReader& reader)
        : env_(env), reader_(reader), column_(env, reader) {}

    bool select(const BlockPosition& position, bool start_record) {
        if (column_.select(position, start_record)) {
            y_ = invalid_section;
        }
        if (!column_.available()) {
            // The outer worker can keep its preceding section as the read gate after a failed chunk lookup.
            return start_record && valid_;
        }
        const auto y = position[1] >> 4;
        if (y_ != y) {
            const LocalFrame locals(env_);
            valid_ = locals && reader_.legacy_entries(column_.section(y), entries_);
            populated_ = valid_ && std::any_of(entries_.begin(), entries_.begin() + entries_.size() / 2,
                                              [](jchar state) { return state != 0; });
            y_ = y;
        }
        return start_record ? valid_ : populated_;
    }

    jchar state(const BlockPosition& position) const { return entries_[section_index(position)]; }

private:
    JNIEnv* env_;
    const ChunkSectionReader& reader_;
    ValidationColumn column_;
    ChunkSectionReader::LegacyEntries entries_;
    std::int32_t y_{};
    bool valid_{}, populated_{};
};

class ModernValidationSection {
public:
    ModernValidationSection(JNIEnv* env, const ChunkSectionReader& reader, BlockDescriptionPalette& keys,
                            std::int32_t minimum_y)
        : env_(env), reader_(reader), column_(env, reader), keys_(keys), minimum_section_(minimum_y >> 4) {}

    bool select(const BlockPosition& position, bool start_record) {
        if (column_.select(position, start_record)) {
            y_ = invalid_section;
        }
        if (!column_.available()) {
            return false;
        }
        const auto y = (position[1] >> 4) - minimum_section_;
        if (y_ != y) {
            LocalFrame locals(env_);
            const auto data = locals ? reader_.modern_data(column_.section(y)) : nullptr;
            has_data_ = data != nullptr;
            const bool classified = has_data_ && reader_.read_palette(data, keys_, true);
            if (classified) {
                // A successful palette read selects a new storage object even when its data cannot be read.
                if (storage_.array) {
                    env_->DeleteLocalRef(storage_.array);
                }
                storage_ = reader_.packed_storage(data);
                if (storage_.array) {
                    storage_.array = static_cast<jlongArray>(locals.keep(storage_.array));
                }
            }
            active_ = has_data_ && (start_record || classified) && reader_.read_packed_words(storage_, words_);
            y_ = y;
        } else if (start_record) {
            // Candidate records share the backing array while each reads its current words.
            active_ = has_data_ && reader_.read_packed_words(storage_, words_);
        }
        return active_;
    }

    bool is_air(const BlockPosition& position) const {
        const auto index = section_index(position);
        const auto per_word = static_cast<std::size_t>(64 / storage_.bits);
        const auto word = index / per_word;
        if (word >= words_.size()) {
            return false;
        }
        const auto shift = (index % per_word) * static_cast<std::size_t>(storage_.bits);
        const auto mask = (std::uint64_t{1} << storage_.bits) - 1;
        const auto slot = (static_cast<std::uint64_t>(words_[word]) >> shift) & mask;
        return slot < keys_.size() && keys_[slot] == 0;
    }

private:
    JNIEnv* env_;
    const ChunkSectionReader& reader_;
    ValidationColumn column_;
    BlockDescriptionPalette& keys_;
    ChunkSectionReader::PackedStorage storage_;
    std::vector<jlong> words_;
    std::int32_t minimum_section_{};
    std::int32_t y_{};
    bool has_data_{}, active_{};
};

}

bool BlockHighlightWorldReader::bind(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
                                     const BlockHighlightPalette& palette, std::int32_t mode,
                                     BlockDescriptionPalette& descriptions) {
    if (!sections_.bind(env, version, client_type, world)) {
        return false;
    }
    env_ = env;
    palette_ = &palette;
    descriptions_ = &descriptions;
    mode_ = mode;
    modern_ = version == GameVersion::modern;
    return true;
}

std::optional<std::int32_t> BlockHighlightWorldReader::minimum_y() const {
    return sections_.minimum_y();
}

BlockHighlightScanWorld BlockHighlightWorldReader::world() {
    return {this,
        [](void* context, std::int32_t x, std::int32_t z, std::int32_t count, std::int32_t world_min_y,
           std::vector<BlockHighlightRecord>& append) {
            static_cast<BlockHighlightWorldReader*>(context)->scan_chunk(x, z, count, world_min_y, append);
        },
        [](void* context, BlockHighlightRecord* first, std::size_t count, std::int32_t world_min_y) {
            static_cast<BlockHighlightWorldReader*>(context)->validate_range(first, count, world_min_y);
        }};
}

void BlockHighlightWorldReader::scan_chunk(std::int32_t x, std::int32_t z, std::int32_t sections,
                                           std::int32_t world_min_y, std::vector<BlockHighlightRecord>& append) const {
    const LocalFrame chunk_locals(env_);
    if (!chunk_locals) {
        return;
    }
    const auto chunk = sections_.get_chunk(x, z);
    if (!chunk.array) {
        return;
    }
    BlockPosition origin{section_base(x), world_min_y, section_base(z)};
    for (jint y = 0; y < sections; ++y) {
        const LocalFrame section_locals(env_);
        if (!section_locals) {
            return;
        }
        origin[1] = section_base(y, world_min_y);
        if (modern_) {
            descriptions_->fill(0);
            const auto data = sections_.modern_data(sections_.get_section(chunk, y));
            if (!data || !sections_.read_palette(data, *descriptions_)) {
                continue;
            }
            ChunkSectionReader::PackedEntries packed;
            if (sections_.packed_entries(data, packed)) {
                std::array<std::int32_t, 256> classes;
                std::transform(descriptions_->begin(), descriptions_->end(), classes.begin(), classify_block_description);
                append_block_highlight_modern_section(packed.words, packed.bits, classes, origin, mode_, false,
                                                      palette_->materials(), append);
            }
        } else {
            ChunkSectionReader::LegacyEntries entries;
            if (sections_.legacy_entries(sections_.get_section(chunk, y), entries)) {
                append_block_highlight_legacy_section(entries, origin, mode_, palette_->materials(), append);
            }
        }
    }
}

void BlockHighlightWorldReader::validate_range(BlockHighlightRecord* first, std::size_t count,
                                               std::int32_t world_min_y) const {
    const LocalFrame locals(env_);
    if (!locals) {
        return;
    }
    if (modern_) {
        validate_modern(first, count, world_min_y);
    } else {
        validate_legacy(first, count);
    }
}

void BlockHighlightWorldReader::validate_legacy(BlockHighlightRecord* first, std::size_t count) const {
    LegacyValidationSection section(env_, sections_);
    const auto exposed_state = static_cast<jchar>(mode_ == 1 ? 0x10 : 0);
    for (std::size_t index = 0; index < count; ++index) {
        auto& record = first[index];
        if (record.validated || !section.select(record.position, true)) {
            continue;
        }
        for (const auto& offset : neighbors) {
            const auto neighbor = neighbor_position(record.position, offset);
            if (neighbor[1] >= 0 && section.select(neighbor, false) && section.state(neighbor) == exposed_state) {
                record.validated = true;
                break;
            }
        }
    }
}

void BlockHighlightWorldReader::validate_modern(BlockHighlightRecord* first, std::size_t count,
                                                std::int32_t world_min_y) const {
    ModernValidationSection section(env_, sections_, *descriptions_, world_min_y);
    for (std::size_t index = 0; index < count; ++index) {
        auto& record = first[index];
        if (record.validated || record.position[1] < world_min_y) {
            continue;
        }
        section.select(record.position, true);
        for (const auto& offset : neighbors) {
            const auto neighbor = neighbor_position(record.position, offset);
            if (neighbor[1] >= world_min_y && section.select(neighbor, false) && section.is_air(neighbor)) {
                record.validated = true;
                break;
            }
        }
    }
}

}
