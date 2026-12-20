#include "../host_names.hpp"
#include "bed_plates_world.hpp"

#include "../world_entities.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

constexpr std::uint64_t key_seed = 0x811c9dc5;
constexpr std::string_view description_prefix = "block.minecraft.";

constexpr std::uint64_t key_step(std::uint64_t key, std::uint16_t unit) {
    return (key ^ unit) * 0x1000193;
}

constexpr std::uint64_t key_for(std::u16string_view name, std::uint64_t key = key_seed) {
    for (const auto unit : name) {
        key = key_step(key, unit);
    }
    return key;
}

enum class DescriptionPrefix { fixed_offset, keep_short_text };

// Each caller passes the local reference from its description method call.
std::uint64_t hash_description(JNIEnv* env, jstring description, DescriptionPrefix prefix) {
    if (!description) {
        return 0;
    }
    const auto length = env->GetStringLength(description);
    const auto units = checked_jni(env, env->GetStringChars(description, nullptr));
    if (!units) {
        env->DeleteLocalRef(description);
        return 0;
    }
    constexpr auto offset = static_cast<jsize>(description_prefix.size());
    const auto start = prefix == DescriptionPrefix::keep_short_text && length < offset ? 0 : offset;
    auto key = key_seed;
    for (auto index = start; index < length; ++index) {
        key = key_step(key, units[index]);
    }
    env->ReleaseStringChars(description, units);
    env->DeleteLocalRef(description);
    return key;
}

struct BlockKey {
    std::uint64_t key;
    std::int32_t id;
};

constexpr auto classified_blocks = [] {
    constexpr std::array<std::u16string_view, 16> dyes{
        u"white", u"orange", u"magenta", u"light_blue", u"yellow", u"lime", u"pink", u"gray",
        u"light_gray", u"cyan", u"purple", u"blue", u"brown", u"green", u"red", u"black"
    };
    constexpr BlockKey named[]{
        {key_for(u"gold_ore"), 14}, {key_for(u"deepslate_gold_ore"), 14},
        {key_for(u"iron_ore"), 15}, {key_for(u"deepslate_iron_ore"), 15},
        {key_for(u"glass"), 20}, {key_for(u"lapis_ore"), 21}, {key_for(u"deepslate_lapis_ore"), 21},
        {key_for(u"bed"), 26}, {key_for(u"obsidian"), 49},
        {key_for(u"spawner"), 52}, {key_for(u"trial_spawner"), 52}, {key_for(u"chest"), 54},
        {key_for(u"diamond_ore"), 56}, {key_for(u"deepslate_diamond_ore"), 56},
        {key_for(u"ladder"), 65}, {key_for(u"redstone_ore"), 73}, {key_for(u"deepslate_redstone_ore"), 73},
        {key_for(u"end_stone"), 121}, {key_for(u"emerald_ore"), 129}, {key_for(u"deepslate_emerald_ore"), 129},
        {key_for(u"ender_chest"), 130}, {key_for(u"trapped_chest"), 146},
        {key_for(u"nether_quartz_ore"), 153}, {key_for(u"barrel"), 254}, {key_for(u"ancient_debris"), 255}
    };
    std::array<BlockKey, std::size(named) + dyes.size() * 3> keys{};
    auto entry = keys.begin();
    for (const auto key : named) {
        *entry++ = key;
    }
    for (const auto dye : dyes) {
        const auto base = key_for(dye);
        *entry++ = {key_for(u"_bed", base), 26};
        *entry++ = {key_for(u"_wool", base), 35};
        *entry++ = {key_for(u"_stained_glass", base), 20};
    }
    return keys;
}();

bool can_use_material_color(std::int32_t id) {
    switch (id) {
    case 20:
    case 26:
    case 35:
    case 49:
    case 65:
    case 95:
    case 121:
        return false;
    default:
        return true;
    }
}

std::int32_t section_base(std::int32_t section, std::int32_t offset = 0) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(section) * 16u + static_cast<std::uint32_t>(offset));
}

BedBlockPos block_position(BedBlockPos base, jint index) {
    base[0] += index & 15;
    base[1] += (index >> 8) & 15;
    base[2] += (index >> 4) & 15;
    return base;
}

} // namespace

std::int32_t classify_block_description(std::uint64_t key) {
    const auto match = std::find_if(classified_blocks.begin(), classified_blocks.end(),
                                    [key](const BlockKey& block) { return block.key == key; });
    return match != classified_blocks.end() ? match->id : 0;
}

bool ChunkSectionReader::bind(JNIEnv* env, GameVersion version, jclass client_type, jobject world) {
    if (!env || !client_type || !world) {
        return false;
    }
    env_ = env;
    world_ = world;
    modern_ = version == GameVersion::modern;
    const JniClassLookup lookup(env, client_type);
    const auto world_type = checked_jni(env, env->GetObjectClass(world));
    const auto chunk_type = lookup.find(modern_ ? "dzd" : "amy");
    const auto section_type = lookup.find(modern_ ? "dze" : "amz");
    if (!world_type || !chunk_type || !section_type) {
        return false;
    }

    get_chunk_ = get_method(env, world_type, modern_ ? "d" : "a", modern_ ? "(II)Ldzd;" : "(II)Lamy;");
    sections_ = get_field(env, chunk_type, modern_ ? "m" : "d", modern_ ? "[Ldze;" : "[Lamz;");
    section_nonempty_ = get_field(env, section_type, modern_ ? "e" : "b", modern_ ? "S" : "I");
    section_data_ = get_field(env, section_type, modern_ ? "h" : "d", modern_ ? "Ldzl;" : "[C");
    if (!get_chunk_ || !sections_ || !section_nonempty_ || !section_data_) {
        return false;
    }
    if (!modern_) {
        return true;
    }

    const auto state_type = lookup.find("dwy");
    const auto block_type = lookup.find("djn");
    const auto container_type = lookup.find("dzl");
    const auto data_type = lookup.find("dzl$c");
    const auto palette_type = lookup.find("dzj");
    const auto storage_type = lookup.find("axo");
    if (!state_type || !block_type || !container_type || !data_type || !palette_type || !storage_type) {
        return false;
    }
    minimum_y_ = get_method(env, world_type, "L_", "()I");
    get_block_ = get_method(env, state_type, "b", "()Ldjn;");
    description_ = get_method(env, block_type, "v", "()Ljava/lang/String;");
    container_data_ = get_field(env, container_type, "d", "Ldzl$c;");
    data_storage_ = get_field(env, data_type, "b", "Laxo;");
    data_palette_ = get_field(env, data_type, "c", "Ldzj;");
    palette_size_ = get_method(env, palette_type, "b", "()I");
    palette_value_ = get_method(env, palette_type, "a", "(I)Ljava/lang/Object;");
    storage_bits_ = get_method(env, storage_type, "c", "()I");
    storage_raw_ = get_method(env, storage_type, "a", "()[J");
    storage_size_ = get_method(env, storage_type, "b", "()I");
    return minimum_y_ && get_block_ && description_ && container_data_ && data_storage_ && data_palette_ &&
           palette_size_ && palette_value_ && storage_bits_ && storage_raw_;
}

std::optional<std::int32_t> ChunkSectionReader::minimum_y() const {
    if (!modern_) {
        return 0;
    }
    const auto value = env_->CallIntMethod(world_, minimum_y_);
    return clear_jni_error(env_) ? std::nullopt : std::optional<std::int32_t>{value};
}

ChunkSectionReader::Sections ChunkSectionReader::get_chunk(std::int32_t x, std::int32_t z) const {
    const auto chunk = checked_jni(env_, env_->CallObjectMethod(world_, get_chunk_, x, z));
    if (!chunk) {
        return {};
    }
    const auto array = static_cast<jobjectArray>(checked_jni(env_, env_->GetObjectField(chunk, sections_)));
    env_->DeleteLocalRef(chunk);
    if (!array) {
        return {};
    }
    const auto count = env_->GetArrayLength(array);
    if (clear_jni_error(env_)) {
        env_->DeleteLocalRef(array);
        return {};
    }
    return {array, count};
}

jobject ChunkSectionReader::get_section(Sections sections, std::int32_t y) const {
    if (!sections.array || y < 0 || y >= sections.count) {
        return nullptr;
    }
    return checked_jni(env_, env_->GetObjectArrayElement(sections.array, y));
}

bool ChunkSectionReader::legacy_entries(jobject section, LegacyEntries& entries) const {
    if (!section) {
        return false;
    }
    const auto nonempty = env_->GetIntField(section, section_nonempty_);
    if (clear_jni_error(env_) || nonempty == 0) {
        return false;
    }
    const auto array = static_cast<jcharArray>(checked_jni(env_, env_->GetObjectField(section, section_data_)));
    if (!array) {
        return false;
    }
    env_->GetCharArrayRegion(array, 0, static_cast<jsize>(entries.size()), entries.data());
    env_->DeleteLocalRef(array);
    return !clear_jni_error(env_);
}

jobject ChunkSectionReader::modern_data(jobject section) const {
    if (!section) {
        return nullptr;
    }
    const auto nonempty = env_->GetShortField(section, section_nonempty_);
    if (clear_jni_error(env_) || nonempty <= 0) {
        return nullptr;
    }
    const auto container = checked_jni(env_, env_->GetObjectField(section, section_data_));
    if (!container) {
        return nullptr;
    }
    const auto data = checked_jni(env_, env_->GetObjectField(container, container_data_));
    env_->DeleteLocalRef(container);
    return data;
}

bool ChunkSectionReader::read_palette(jobject data, BlockDescriptionPalette& keys, bool accept_air) const {
    const LocalFrame locals(env_);
    if (!data || !locals) {
        return false;
    }
    const auto palette = checked_jni(env_, env_->GetObjectField(data, data_palette_));
    if (!palette) {
        return false;
    }
    const auto size = std::min(env_->CallIntMethod(palette, palette_size_), static_cast<jint>(keys.size()));
    if (clear_jni_error(env_) || size <= 0) {
        return false;
    }

    bool classified = false;
    for (jint index = 0; index < size; ++index) {
        const LocalFrame palette_locals(env_);
        if (!palette_locals) {
            return false;
        }
        const auto state = checked_jni(env_, env_->CallObjectMethod(palette, palette_value_, index));
        const auto block = state ? checked_jni(env_, env_->CallObjectMethod(state, get_block_)) : nullptr;
        const auto key = block ? read_block_description_key(env_, block, description_) : 0;
        if (key == 0xc25d1cdb18a7beee || key == key_for(u"air")) {
            classified |= accept_air;
        } else if (key && classify_block_description(key) > 0) {
            // The original leaves the old slot in place when it finds an unclassified key.
            keys[index] = key;
            classified = true;
        }
    }
    return classified;
}

ChunkSectionReader::PackedStorage ChunkSectionReader::packed_storage(jobject data) const {
    LocalFrame locals(env_);
    if (!data || !locals) {
        return {};
    }
    const auto storage = checked_jni(env_, env_->GetObjectField(data, data_storage_));
    if (!storage) {
        return {};
    }
    const auto bits = env_->CallIntMethod(storage, storage_bits_);
    if (clear_jni_error(env_) || bits <= 0 || bits > 32) {
        return {};
    }
    const auto raw = static_cast<jlongArray>(env_->CallObjectMethod(storage, storage_raw_));
    if (clear_jni_error(env_)) {
        return {};
    }
    if (storage_size_) {
        // The original reads the logical size before inspecting the raw array and decodes by word count.
        env_->CallIntMethod(storage, storage_size_);
        if (clear_jni_error(env_)) {
            return {};
        }
    }
    if (!raw) {
        return {};
    }
    constexpr jint section_size = static_cast<jint>(LegacyEntries{}.size());
    const jint entries_per_word = 64 / bits;
    const auto word_count = env_->GetArrayLength(raw);
    if (clear_jni_error(env_) || word_count <= 0 || word_count > (section_size + entries_per_word - 1) / entries_per_word) {
        return {};
    }
    return {static_cast<jlongArray>(locals.keep(raw)), word_count, bits};
}

bool ChunkSectionReader::read_packed_words(PackedStorage storage, std::vector<jlong>& words) const {
    if (!storage.array) {
        return false;
    }
    words.resize(storage.word_count);
    env_->GetLongArrayRegion(storage.array, 0, storage.word_count, words.data());
    return !clear_jni_error(env_);
}

bool ChunkSectionReader::packed_entries(jobject data, PackedEntries& entries) const {
    const auto storage = packed_storage(data);
    if (!storage.array) {
        return false;
    }
    std::vector<jlong> words;
    const bool read = read_packed_words(storage, words);
    env_->DeleteLocalRef(storage.array);
    if (!read) {
        return false;
    }
    entries.bits = storage.bits;
    entries.words.assign(words.begin(), words.end());
    return true;
}

bool BedLabelWorldReader::bind(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
                              BedLabelPalette& palette) {
    if (!chunk_sections_.bind(env, version, client_type, world)) {
        return false;
    }
    env_ = env;
    world_ = world;
    palette_ = &palette;
    modern_ = version == GameVersion::modern;
    const JniClassLookup lookup(env, client_type);
    const auto world_type = checked_jni(env, env->GetObjectClass(world));
    const auto state_type = lookup.find(modern_ ? "dwy" : "alz");
    position_type_ = lookup.find(modern_ ? "ji" : "cj");
    block_type_ = lookup.find(modern_ ? "djn" : "afh");
    if (!world_type || !position_type_ || !state_type || !block_type_) {
        return false;
    }

    position_constructor_ = get_method(env, position_type_, "<init>", "(III)V");
    get_state_ = get_method(env, world_type, modern_ ? "a_" : "p", modern_ ? "(Lji;)Ldwy;" : "(Lcj;)Lalz;");
    get_block_ = get_method(env, state_type, modern_ ? "b" : "c", modern_ ? "()Ldjn;" : "()Lafh;");
    default_state_ = get_method(env, block_type_, modern_ ? "m" : "Q", modern_ ? "()Ldwy;" : "()Lalz;");
    solid_ = get_method(env, modern_ ? state_type : block_type_, modern_ ? "s" : "d", "()Z");
    map_color_ = get_method(env, block_type_, modern_ ? "w" : "g", modern_ ? "()Lete;" : "(Lalz;)Larn;");
    const auto color_type = lookup.find(modern_ ? "ete" : "arn");
    color_value_ = color_type ? get_field(env, color_type, modern_ ? "ak" : "L", "I") : nullptr;
    if (!position_constructor_ || !get_state_ || !get_block_) {
        return false;
    }
    if (modern_) {
        return true;
    }
    block_id_ = checked_jni(env, host_get_static_method_id(env, block_type_, "a", "(Lafh;)I"));
    return block_id_ != nullptr;
}

BedLabelWorld BedLabelWorldReader::world() {
    return {this,
        [](void* context, std::int32_t x, std::int32_t z, std::int32_t sections, std::int32_t minimum_y,
           std::vector<BedBlockPos>& append) {
            return static_cast<BedLabelWorldReader*>(context)->scan_chunk(x, z, sections, minimum_y, append);
        },
        [](void* context, BedBlockPos position, BedBlockRead read) {
            return static_cast<BedLabelWorldReader*>(context)->block(position, read);
        },
        [](void* context) {
            return static_cast<BedLabelWorldReader*>(context)->chunk_sections_.minimum_y();
        },
        [](void* context, BedLabelPositionRead read) {
            return static_cast<BedLabelWorldReader*>(context)->player_position(read);
        }};
}

std::optional<std::array<double, 3>> BedLabelWorldReader::player_position(BedLabelPositionRead read) const {
    std::array<double, 3> position;
    if (!player_.current(env_, coordinates_, position)) {
        return std::nullopt;
    }
    if (read == BedLabelPositionRead::scan) {
        // The scan revisits X, Z, Y after phase 2 fills the three current slots.
        for (const std::size_t axis : {0, 2, 1}) {
            const auto value = player_.current_axis(env_, coordinates_, axis);
            if (!value) {
                return std::nullopt;
            }
            position[axis] = *value;
        }
    }
    return position;
}

bool BedLabelWorldReader::scan_chunk(std::int32_t chunk_x, std::int32_t chunk_z, std::int32_t sections,
                                    std::int32_t minimum_y, std::vector<BedBlockPos>& append) const {
    const LocalFrame chunk_locals(env_);
    if (!chunk_locals) {
        return false;
    }
    const auto chunk = chunk_sections_.get_chunk(chunk_x, chunk_z);
    const auto count = std::min(sections, chunk.count);

    BedBlockPos base{section_base(chunk_x), minimum_y, section_base(chunk_z)};
    for (jint index = 0; index < count; ++index) {
        const LocalFrame section_locals(env_);
        if (!section_locals) {
            return false;
        }
        const auto section = chunk_sections_.get_section(chunk, index);
        if (!section) {
            continue;
        }
        base[1] = section_base(index, minimum_y);
        if (modern_) {
            scan_modern_section(section, base, append);
        } else {
            scan_legacy_section(section, base, append);
        }
    }
    return true;
}

void BedLabelWorldReader::scan_legacy_section(jobject section, BedBlockPos base,
                                             std::vector<BedBlockPos>& append) const {
    ChunkSectionReader::LegacyEntries entries;
    if (!chunk_sections_.legacy_entries(section, entries)) {
        return;
    }
    // The original tests 4,096 bytes against zero before reading all 4,096 chars.
    const auto half = entries.begin() + entries.size() / 2;
    if (std::all_of(entries.begin(), half, [](jchar entry) { return entry == 0; })) {
        return;
    }
    for (jint index = 0; index < static_cast<jint>(entries.size()); ++index) {
        if ((entries[index] & 0xfff0) == 0x1a0) {
            append.push_back(block_position(base, index));
        }
    }
}

void BedLabelWorldReader::scan_modern_section(jobject section, BedBlockPos base,
                                             std::vector<BedBlockPos>& append) const {
    const auto data = chunk_sections_.modern_data(section);
    if (!data || !chunk_sections_.read_palette(data, *palette_)) {
        return;
    }
    ChunkSectionReader::PackedEntries packed;
    if (!chunk_sections_.packed_entries(data, packed)) {
        return;
    }
    std::array<bool, 256> beds;
    std::transform(palette_->begin(), palette_->end(), beds.begin(),
                   [](std::uint64_t key) { return key && classify_block_description(key) == 26; });
    if (std::none_of(beds.begin(), beds.end(), [](bool bed) { return bed; })) {
        return;
    }

    const auto bits = packed.bits;
    const jint entries_per_word = 64 / bits;
    const std::uint64_t mask = (std::uint64_t{1} << bits) - 1;
    jint block_index = 0;
    for (auto word : packed.words) {
        for (jint entry = 0; entry < entries_per_word; ++entry) {
            const auto palette_index = word & mask;
            word >>= bits;
            if (palette_index >= palette_->size()) {
                // In the packed path the cursor advances only for indices within the table.
                continue;
            }
            if (beds[palette_index]) {
                append.push_back(block_position(base, block_index));
            }
            ++block_index;
        }
    }
}

std::uint64_t read_block_description_key(JNIEnv* env, jobject block, jmethodID description_method) {
    const auto description = static_cast<jstring>(checked_jni(env, env->CallObjectMethod(block, description_method)));
    return hash_description(env, description, DescriptionPrefix::fixed_offset);
}

jstring ChunkSectionReader::description(jobject block) const {
    return static_cast<jstring>(checked_jni(env_, env_->CallObjectMethod(block, description_)));
}

std::uint64_t ChunkSectionReader::direct_description_key(jobject block) const {
    return hash_description(env_, description(block), DescriptionPrefix::keep_short_text);
}

std::optional<BedBlock> BedLabelWorldReader::block(BedBlockPos position, BedBlockRead read) const {
    const LocalFrame locals(env_);
    if (!locals) {
        return std::nullopt;
    }
    const auto cell = checked_jni(env_, env_->NewObject(
        position_type_, position_constructor_, position[0], position[1], position[2]));
    const auto state = cell ? checked_jni(env_, env_->CallObjectMethod(world_, get_state_, cell)) : nullptr;
    const auto block = state ? checked_jni(env_, env_->CallObjectMethod(state, get_block_)) : nullptr;
    if (!block) {
        return std::nullopt;
    }
    BedBlock result{};
    if (modern_) {
        if (read != BedBlockRead::classification) {
            result.shell_classified_id = classify_shell(block);
        }
        if (!result.shell_classified_id) {
            result.classified_id = classify_block_description(chunk_sections_.direct_description_key(block));
        }
    } else {
        result.classified_id = env_->CallStaticIntMethod(block_type_, block_id_, block);
        if (clear_jni_error(env_) || result.classified_id == 0) {
            return std::nullopt;
        }
    }
    if (read == BedBlockRead::classification) {
        return result;
    }

    if (can_use_material_color(result.shell_classified_id.value_or(result.classified_id))) {
        result.fallback_argb = fallback_color(block, read == BedBlockRead::map_color);
    }
    return result;
}

std::optional<std::int32_t> BedLabelWorldReader::classify_shell(jobject block) const {
    const auto description = chunk_sections_.description(block);
    if (!description) {
        return std::nullopt;
    }
    const auto release = [this, description](const char* chars) { env_->ReleaseStringUTFChars(description, chars); };
    const std::unique_ptr<const char, decltype(release)> chars(
        checked_jni(env_, env_->GetStringUTFChars(description, nullptr)), release);
    if (!chars) {
        return std::nullopt;
    }
    std::string_view text(chars.get());
    std::string normalized;
    for (auto position = text.find(description_prefix); position != text.npos;
         position = text.find(description_prefix)) {
        normalized.append(text.substr(0, position));
        text.remove_prefix(position + description_prefix.size());
    }
    normalized.append(text);
    constexpr std::array<std::pair<std::string_view, std::int32_t>, 6> matches{{
        {"wool", 35}, {"_planks", 13}, {"_log", 17}, {"glass", 20}, {"terracotta", 82}, {"clay", 82}
    }};
    const auto match = std::find_if(matches.begin(), matches.end(),
                                    [&normalized](const auto& predicate) {
                                        return normalized.find(predicate.first) != std::string::npos;
                                    });
    return match == matches.end() ? std::nullopt : std::optional<std::int32_t>{match->second};
}

bool BedLabelWorldReader::solid(jobject block) const {
    if (!solid_ || (modern_ && !default_state_)) {
        return modern_;
    }
    const auto state = modern_ ? checked_jni(env_, env_->CallObjectMethod(block, default_state_)) : block;
    if (!state) {
        return false;
    }
    const auto value = env_->CallBooleanMethod(state, solid_);
    return !clear_jni_error(env_) && value == JNI_TRUE;
}

std::optional<std::uint32_t> BedLabelWorldReader::fallback_color(jobject block, bool read_color) const {
    if (!solid(block) || !read_color) {
        return std::nullopt;
    }
    constexpr std::uint32_t missing_color = 0xffffffff;
    const auto default_state = !modern_ && default_state_
        ? checked_jni(env_, env_->CallObjectMethod(block, default_state_)) : nullptr;
    if (!map_color_ || !color_value_ || (!modern_ && !default_state)) {
        return missing_color;
    }
    const auto color = modern_ ? checked_jni(env_, env_->CallObjectMethod(block, map_color_))
                               : checked_jni(env_, env_->CallObjectMethod(block, map_color_, default_state));
    if (!color) {
        return missing_color;
    }
    const auto value = env_->GetIntField(color, color_value_);
    return clear_jni_error(env_) || value == 0 ? missing_color : static_cast<std::uint32_t>(value);
}

} // namespace opendrip
