#include "modules/visual/fireballs_warning.hpp"
#include "modules/visual/name_tags_equipment.hpp"
#include "modules/visual/player_esp_skeleton.hpp"
#include "modules/visual/player_screen_equipment.hpp"
#include "render/rectangles.hpp"

#include <cstring>
#include <iostream>
#include <vector>

namespace {

std::uint32_t bits(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    if ((bits & 0x7fffffffu) > 0x7f800000u) {
        return 0x7fc00000u;
    }
    return bits;
}

float read_float_bits() {
    std::uint32_t data = 0;
    std::cin >> data;
    float value;
    std::memcpy(&value, &data, sizeof(value));
    return value;
}

std::array<float, 3> read_rgb() {
    return {read_float_bits(), read_float_bits(), read_float_bits()};
}

std::optional<std::array<float, 3>> read_optional_rgb() {
    bool present = false;
    std::cin >> present;
    return present ? std::optional{read_rgb()} : std::nullopt;
}

void read_item(std::optional<opendrip::PlayerTagEquipmentItem>& item) {
    int glyph = -1;
    std::cin >> glyph;
    if (glyph >= 0) {
        auto& value = item.emplace();
        value.glyph = static_cast<std::uint8_t>(glyph);
        std::cin >> value.argb >> value.positive_levels;
        for (auto& level : value.levels) {
            std::cin >> level;
        }
    }
}

struct PackedRectangles {
    std::size_t count = 0;
    std::vector<std::uint32_t> fields;
};

int capture_rectangles(void* context, const OpenDripHudRectangles* rectangles) {
    auto& packed = *static_cast<PackedRectangles*>(context);
    packed.count += rectangles->instance_count;
    for (std::size_t index = 0; index < rectangles->byte_count / sizeof(float); ++index) {
        packed.fields.push_back(bits(rectangles->instances[index]));
    }
    return 1;
}

}

int main() {
    int version;
    while (std::cin >> version) {
        opendrip::PlayerSkeletonRecord player{};
        opendrip::PlayerTagEquipment equipment{};
        opendrip::FireballWarningCamera camera{};
        opendrip::PlayerScreenEquipmentSettings settings{};
        unsigned templates;
        bool has_health, has_box;
        float width, height;
        std::cin >> width >> height >> camera.partial >> camera.eye_height >> camera.has_projection
                 >> settings.distance_limit >> settings.show_invisible >> settings.show_armor >> settings.show_held
                 >> settings.show_annotations >> settings.show_health_bar >> templates
                 >> player.sneaking >> player.invisible >> player.excluded >> player.teammate
                 >> player.roster_match >> player.associated >> has_health;
        settings.health_rounding = read_float_bits();
        if (has_health) {
            player.health = opendrip::PlayerHealth{read_float_bits(), read_float_bits(), read_float_bits()};
        }
        player.dynamic_rgb = read_rgb();
        std::cin >> has_box;
        if (has_box) {
            auto& box = settings.box.emplace();
            std::cin >> box.mode;
            box.outline_width = read_float_bits();
            box.fixed_rgb = read_optional_rgb();
            box.roster_rgb = read_optional_rgb();
            box.teammate_rgb = read_optional_rgb();
            box.associated_rgb = read_rgb();
        }
        for (std::size_t index = 0; index < settings.annotation_templates.size(); ++index) {
            settings.annotation_templates[index] = (templates & (1u << index)) != 0;
        }
        for (double& component : player.position) {
            std::cin >> component;
        }
        for (double& component : player.previous_position) {
            std::cin >> component;
        }
        for (double& component : camera.model_view) {
            std::cin >> component;
        }
        for (double& component : camera.projection) {
            std::cin >> component;
        }
        for (auto& item : equipment.armor) {
            read_item(item);
        }
        read_item(equipment.held);
        if (!std::cin) {
            return 1;
        }
        const auto layout = opendrip::layout_player_screen_equipment(player, equipment, camera, settings,
                                                                     version, width, height);
        if (!layout) {
            std::cout << "0\n";
            continue;
        }
        opendrip::RectangleBatch rectangles;
        for (const auto& rect : layout->rectangles) {
            rectangles.add(rect.x, rect.y, rect.width, rect.height, width, height,
                           rect.radii, {rect.fill[0], rect.fill[1], rect.fill[2], rect.fill[3]},
                           {rect.outline[0], rect.outline[1], rect.outline[2], rect.outline[3]},
                           rect.outline_width * 0.25f);
        }
        PackedRectangles packed;
        const OpenDripHudMaskTargetV1 target{sizeof(OpenDripHudMaskTargetV1), &packed, nullptr, nullptr,
                                           capture_rectangles};
        if (!rectangles.submit(target, camera.model_view.data())) {
            return 1;
        }
        std::cout << "1 " << layout->annotation_style_set << ' ' << layout->icons.size() << ' '
                  << layout->annotations.size() << ' ' << layout->rectangles.size() << ' ' << packed.count
                  << ' ' << layout->submitted_icon;
        for (const auto& icon : layout->icons) {
            std::cout << ' ' << unsigned{icon.glyph} << ' ' << icon.argb << ' ' << icon.glint << ' '
                      << bits(icon.x) << ' ' << bits(icon.y) << ' ' << bits(icon.size);
        }
        for (const auto& note : layout->annotations) {
            std::cout << ' ' << unsigned{note.template_index} << ' ' << note.level << ' ' << note.argb << ' '
                      << bits(note.x) << ' ' << bits(note.y) << ' ' << bits(note.size);
        }
        for (const auto& rect : layout->rectangles) {
            std::cout << ' ' << bits(rect.x) << ' ' << bits(rect.y) << ' ' << bits(rect.width) << ' ' << bits(rect.height);
            for (float radius : rect.radii) {
                std::cout << ' ' << bits(radius);
            }
            for (float channel : rect.fill) {
                std::cout << ' ' << bits(channel);
            }
            for (float channel : rect.outline) {
                std::cout << ' ' << bits(channel);
            }
            std::cout << ' ' << bits(rect.outline_width);
        }
        for (auto field : packed.fields) {
            std::cout << ' ' << field;
        }
        std::cout << '\n';
    }
}
