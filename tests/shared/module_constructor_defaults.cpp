#include "modules/combat/reach_range.hpp"
#include "modules/movement/bridge_assist.hpp"
#include "modules/movement/timer.hpp"
#include "modules/utility/auto_soup.hpp"
#include "modules/visual/freelook.hpp"
#include "modules/visual/hud_fps.hpp"
#include "modules/visual/hud_header.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

}

int main() {
    try {
        // Reach constructor 0x45e70 writes 3.0f to +0xaf8/+0xb08.
        opendrip::ReachRange reach;
        require(reach.sampled_range() == 3.0f, "reach sample default changed");
        require(reach.published_range() == 3.0f, "reach publish default changed");
        require(opendrip::ReachRange::default_range == 3.0f, "reach default constant changed");

        // Bridge Assist constructor 0x427d0 writes 0x3e7 to +0xab8.
        opendrip::Module13 bridge;
        require(bridge.state().input_counter == 999, "bridge input counter default changed");
        require(opendrip::Module13State::initial_input_counter == 999, "bridge initial constant changed");

        // Timer constructor 0x47680 writes -1.0f to +0xb0.
        opendrip::Module37 timer;
        require(timer.state().saved_factor == -1.0f, "timer saved factor default changed");
        require(opendrip::Module37State::default_saved_factor == -1.0f, "timer default constant changed");
        require(timer.state().last_alternation == 0, "timer alternation default changed");
        require(!timer.state().gated && !timer.state().paused, "timer gate default changed");

        // Auto Soup constructor 0x415a0 writes -1 to +0xa98 and the slot fields.
        opendrip::MushroomStew soup;
        require(soup.last_stew_slot() == -1, "soup stew slot default changed");
        require(soup.saved_slot() == -1, "soup saved slot default changed");
        require(soup.last_health() == -1.0f, "soup health default changed");

        // Freelook constructor 0x43d00 clears both angle pairs and +0xcc.
        opendrip::ViewOverride view;
        require(view.physical().yaw == 0.0f && view.physical().pitch == 0.0f, "freelook physical default changed");
        require(view.display().yaw == 0.0f && view.display().pitch == 0.0f, "freelook display default changed");

        // HUD constructor 0x44330 writes 60 to the FPS history slot at +0xd0.
        require(opendrip::HudFps::history_size == 60, "HUD FPS history default changed");

        // The injected client shows this watermark before any module is enabled.
        const opendrip::HudHeader header{true, "OpenDrip", "1.8.9"};
        const auto top = opendrip::layout_hud_top_rows(header, {}, false, 0xffffffffu);
        require(top.layout.badge.width > 0.0f, "HUD watermark badge missing");
        require(top.layout.title.width > 0.0f, "HUD watermark title missing");
        require(top.layout.detail_x > 0.0f, "HUD watermark version missing");

        std::cout << "module constructor defaults passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
