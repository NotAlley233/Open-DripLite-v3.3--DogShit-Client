#pragma once

#include "../../modules/visual/target_indicator.hpp"

#include <memory>

namespace opendrip {

struct FireballWarningCamera;

class AssociatedMarkerGl {
public:
    AssociatedMarkerGl();
    ~AssociatedMarkerGl();

    // Uses the current world framebuffer and viewport.
    bool draw(const AssociatedMarker& marker, const FireballWarningCamera& camera);
    // Delete resources on their owning WGL context.
    bool stop();

private:
    struct Resources;
    std::unique_ptr<Resources> resources_;
};

}
