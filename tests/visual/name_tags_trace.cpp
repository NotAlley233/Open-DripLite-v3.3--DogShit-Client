#include "modules/visual/name_tags.hpp"

#include <cstring>
#include <iomanip>
#include <iostream>
#include <string>

namespace {

template<class Float, class Unsigned>
void read_bits(std::istream& input, Float& value) {
    Unsigned bits = 0;
    input >> bits;
    std::memcpy(&value, &bits, sizeof(value));
}

template<class Unsigned, class Float>
Unsigned bit_pattern(Float value) {
    Unsigned bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

opendrip::PlayerTagRecord read_record(std::istream& input, int index) {
    opendrip::PlayerTagRecord record{};
    auto& words = record.words;
    bool has_score;
    input >> record.ready >> record.sneaking >> record.scoreboard >> record.excluded >> record.teammate
          >> record.roster >> record.associated >> record.invisible >> has_score;
    input >> words.display_width >> words.prefix_width >> words.name_width >> words.suffix_width
          >> words.health_width >> words.score_width >> words.distance_width;
    read_bits<double, std::uint64_t>(input, record.distance_squared);
    read_bits<double, std::uint64_t>(input, record.range_squared);
    read_bits<float, std::uint32_t>(input, record.health);
    read_bits<float, std::uint32_t>(input, record.maximum_health);
    input >> record.height;
    words.display_name = "LeadAVTail";
    words.prefix = "Lead";
    words.name = "AV";
    words.suffix = "Tail";
    words.health = "HP";
    words.distance = "meters";
    if (has_score) {
        words.score = "Score";
    }
    record.position = {index + 12.125, -5.25, index - 24.5};
    record.previous_position = {index + 10.5, -7.625, index - 26.0};
    return record;
}

}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--split") {
        std::string display, name;
        while (std::cin >> std::quoted(display) >> std::quoted(name)) {
            const auto [prefix, suffix] = opendrip::split_player_tag_name(display, name);
            std::cout << std::quoted(prefix) << ' ' << std::quoted(suffix) << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    opendrip::PlayerTagSettings settings{};
    int count;
    while (std::cin >> count >> settings.version >> settings.range_limit >> settings.enabled >> settings.show_invisible
                    >> settings.exclusions_enabled >> settings.hide_excluded >> settings.legacy_host_text
                    >> settings.show_health >> settings.show_distance >> settings.custom_color >> settings.fixed_scale
                    >> settings.roster_override >> settings.teammate_override) {
        settings.name_color = {0.125f, 0.3f, 0.875f};
        settings.roster_color = {0.75f, 0.0625f, 0.26f};
        settings.teammate_color = {0.27f, 0.83f, 0.375f};
        settings.associated_color = {0.375f, 0.25f, 0.5f};
        std::vector<opendrip::PlayerTagRecord> records;
        for (int index = 0; index < count; ++index) {
            records.push_back(read_record(std::cin, index));
        }
        const auto result = opendrip::layout_player_tag_text(records, settings);
        std::cout << result.size() << '\n';
        for (const auto& line : result) {
            std::cout << line.text << ' ' << line.argb;
            for (const double coord : line.position) {
                std::cout << ' ' << bit_pattern<std::uint64_t>(coord);
            }
            for (const double coord : line.previous_position) {
                std::cout << ' ' << bit_pattern<std::uint64_t>(coord);
            }
            for (const double coord : line.offset) {
                std::cout << ' ' << bit_pattern<std::uint64_t>(coord);
            }
            std::cout << ' ' << bit_pattern<std::uint32_t>(line.height) << ' ' << line.scoreboard << ' '
                      << line.sneaking << ' ' << line.fixed_scale << '\n';
        }
    }
    return std::cin.eof() ? 0 : 1;
}
