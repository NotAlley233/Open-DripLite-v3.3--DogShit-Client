#include "../../src/modules/visual/name_tags_background.hpp"

#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>

namespace {

template<class Matrix>
void write_matrix(const Matrix& matrix) {
    for (const auto value : matrix) {
        std::cout << ' ' << value;
    }
}

void write_background(const opendrip::PlayerTagBackground& background) {
    write_matrix(background.model);
    for (const float value : background.rgba) {
        std::cout << ' ' << value;
    }
}

}

int main() {
    using namespace opendrip;
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    PlayerTagSettings settings{};
    PlayerTagView view{};
    bool translucent, secondary, gpu, instances, has_record, has_score, eye_override;
    std::uint32_t invocations;
    while (std::cin >> settings.version >> settings.range_limit >> settings.enabled >> settings.show_invisible
           >> settings.exclusions_enabled >> settings.hide_excluded >> settings.legacy_host_text
           >> settings.show_health >> settings.show_distance >> settings.fixed_scale
           >> translucent >> secondary >> gpu >> instances >> invocations >> has_record) {
        std::cin >> view.partial_tick >> view.yaw >> view.pitch >> view.eye_height >> view.previous_eye_height
                 >> view.perspective >> view.alternate_sneaking_offset >> eye_override;
        view.cpu_eye_height = eye_override ? std::optional{view.eye_height} : std::nullopt;
        for (auto& plane : view.frustum) {
            for (float& value : plane) {
                std::cin >> value;
            }
        }
        PlayerTagRecord record{};
        auto& words = record.words;
        std::cin >> record.ready >> record.sneaking >> record.scoreboard >> record.excluded >> record.invisible
                 >> record.distance_squared >> record.range_squared >> record.height >> has_score
                 >> words.display_width >> words.health_width >> words.score_width >> words.distance_width;
        for (double& value : record.position) {
            std::cin >> value;
        }
        for (double& value : record.previous_position) {
            std::cin >> value;
        }
        if (!std::cin) {
            return 1;
        }
        if (has_score) {
            words.score = std::string_view{"Score"};
        }
        std::vector<PlayerTagRecord> primary;
        if (has_record) {
            primary.push_back(record);
        }
        const auto paths = select_player_tag_phase14_paths(primary, settings, secondary, gpu, instances, invocations);
        const auto dimensions = player_tag_gpu_dimensions(words, settings);
        std::cout << paths.gpu_backgrounds << ' ' << paths.immediate_text << ' ' << paths.cpu_backgrounds
                  << ' ' << invocations << ' ' << dimensions.half_width << ' ' << dimensions.half_height;
        const auto pose = layout_player_tag_cpu_pose(record, view, settings);
        std::cout << ' ' << bool(pose);
        if (pose) {
            std::cout << ' ' << pose->host_text;
            write_matrix(pose->model);
            write_background(layout_player_tag_cpu_background(*pose, words, settings, translucent));
        }
        const auto background = layout_player_tag_gpu_background(record, view, settings, translucent);
        std::cout << ' ' << bool(background);
        if (background) {
            write_background(*background);
        }
        std::cout << '\n';
    }
}
