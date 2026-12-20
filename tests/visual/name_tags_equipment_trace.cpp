#include "modules/visual/name_tags_equipment.hpp"

#include <cstring>
#include <iostream>
#include <type_traits>

using namespace opendrip;

namespace {

template <typename To, typename From>
To copy_bits(const From& source) noexcept {
    static_assert(sizeof(To) == sizeof(From));
    static_assert(std::is_trivially_copyable_v<To> && std::is_trivially_copyable_v<From>);
    To destination;
    std::memcpy(&destination, &source, sizeof(destination));
    return destination;
}

}

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view(argv[1]) == "armor") {
        unsigned slot;
        int material;
        std::uint32_t dye;
        std::int32_t level_0, level_34;
        while (std::cin >> slot >> material >> dye >> level_0 >> level_34) {
            if (const auto item = make_player_tag_armor(slot, material, dye, level_0, level_34)) {
                std::cout << static_cast<unsigned>(item->glyph) << ' ' << item->argb << ' ';
                for (const auto level : item->levels) {
                    std::cout << level << ' ';
                }
                std::cout << item->positive_levels;
            }
            std::cout << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }

    unsigned flags, templates;
    PlayerTagRecord record{};
    PlayerTagSettings tag_settings{};
    std::uint32_t name_width, health_width, score_width, distance_width;
    double range;
    while (std::cin >> flags >> templates >> tag_settings.version >> tag_settings.range_limit >> range >>
           name_width >> health_width >> score_width >> distance_width) {
        const auto set = [flags](unsigned bit) { return (flags & (1u << bit)) != 0; };
        tag_settings.enabled = set(0);
        tag_settings.legacy_host_text = set(1);
        tag_settings.show_health = set(2);
        tag_settings.show_distance = set(3);
        tag_settings.fixed_scale = set(4);
        tag_settings.show_invisible = set(5);
        tag_settings.exclusions_enabled = set(6);
        tag_settings.hide_excluded = set(7);
        record.ready = set(8);
        record.sneaking = set(9);
        record.scoreboard = set(10);
        record.invisible = set(11);
        record.excluded = set(12);
        record.words.score = set(13) ? std::optional<std::string_view>("Score") : std::nullopt;
        record.words.display_width = copy_bits<float>(name_width);
        record.words.health_width = copy_bits<float>(health_width);
        record.words.score_width = copy_bits<float>(score_width);
        record.words.distance_width = copy_bits<float>(distance_width);
        record.position = {12.125, -5.25, -24.5};
        record.previous_position = {10.5, -7.625, -26.0};
        record.range_squared = range;
        record.height = 1.8125f;
        PlayerTagEquipmentSettings settings{set(14), set(15), set(16)};
        for (unsigned i = 0; i < settings.annotation_templates.size(); ++i) {
            settings.annotation_templates[i] = (templates & (1u << i)) != 0;
        }

        std::array<std::optional<PlayerTagEquipmentItem>, 5> items;
        for (auto& item : items) {
            int glyph;
            std::cin >> glyph;
            if (glyph < 0) {
                continue;
            }
            item.emplace().glyph = static_cast<std::uint8_t>(glyph);
            std::cin >> item->argb >> item->positive_levels;
            for (auto& level : item->levels) {
                std::cin >> level;
            }
        }
        const PlayerTagEquipment equipment{{items[0], items[1], items[2], items[3]}, items[4]};
        const auto commands = layout_player_tag_equipment(record, tag_settings, equipment, settings);
        for (const auto& command : commands) {
            if (const auto* icon = std::get_if<PlayerTagEquipmentIcon>(&command)) {
                std::cout << "I " << static_cast<unsigned>(icon->glyph) << ' ' << icon->argb << ' '
                          << icon->outline << ' ' << icon->glint << ' ';
                const auto batch = pack_player_tag_equipment_icon(*icon);
                std::cout << batch.count << ' ';
                for (std::size_t i = 0; i < batch.count; ++i) {
                    for (const auto word : copy_bits<std::array<std::uint32_t, 28>>(batch.glyphs[i])) {
                        std::cout << word << ' ';
                    }
                }
            } else {
                const auto& line = std::get<PlayerTagEquipmentAnnotation>(command);
                const auto& place = line.placement;
                std::cout << "A " << static_cast<unsigned>(line.template_index) << ' ' << line.level << ' '
                          << line.version_style << ' ' << place.scoreboard << ' ' << place.sneaking << ' '
                          << place.fixed_scale << ' ' << copy_bits<std::uint32_t>(place.height) << ' ';
                for (const auto& xyz : {place.position, place.previous_position}) {
                    for (const auto value : xyz) {
                        std::cout << copy_bits<std::uint64_t>(value) << ' ';
                    }
                }
                for (const auto value : place.offset) {
                    std::cout << copy_bits<std::uint64_t>(value) << ' ';
                }
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
