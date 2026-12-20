#pragma once

#include <opendrip/hud.h>

#include "../../modules/visual/bed_plates_layout.hpp"
#include "hud_gl_internal.hpp"

namespace opendrip {

inline constexpr char default_bed_label_text[] = "X";

struct HudBedLabels {
    BedLabels world;
    std::optional<BedLabelView> view;
    std::string unprotected_text = default_bed_label_text;
    bool show_distance = false;
    bool enabled = false;
};

bool draw_hud_bed_labels(OpenDripHudGl& renderer, const HudBedLabels& labels,
                         float pixel_width, float pixel_height, bool alternate_background, bool legacy,
                         HudElementGlyphs& foreground);

}
