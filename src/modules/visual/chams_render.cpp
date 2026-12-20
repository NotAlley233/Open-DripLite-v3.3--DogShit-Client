#include "chams_render.hpp"

#include <cstring>

namespace opendrip {
namespace {

constexpr uint32_t polygon_offset_fill = 0x8037;
constexpr uint32_t lighting = 0x0b50;
constexpr uint32_t cull_face = 0x0b44;
constexpr uint32_t fog = 0x0b60;
constexpr uint32_t texture_2d = 0x0de1;
constexpr uint32_t blend = 0x0be2;

uint32_t translation_component(float value) noexcept {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        result = result * 31 + ((bits >> shift) & 255);
    }
    return result;
}

uint64_t translation_key(float x, float y, float z) noexcept {
    const auto x_key = static_cast<uint64_t>(translation_component(x));
    return (x_key * 31 + translation_component(y)) * 31 + translation_component(z);
}

Module14Rgb player_tint(const Module14Record& record, const Module14RenderOptions& options) {
    if (record.roster_match && options.tint_roster) {
        return options.roster;
    }
    if (record.teammate && options.tint_teammates) {
        return options.teammate;
    }
    return record.associated ? options.associated : options.primary;
}

}

void Module14Render::remember(const Module14Record& record) {
    const auto& [x, y, z] = record.translation;
    records_.insert_or_assign(translation_key(x, y, z), record);
}

void Module14Render::translate(float x, float y, float z) {
    if (x == 0.0f && y == 0.0f && z == 0.0f) {
        return;
    }
    const auto found = records_.find(translation_key(x, y, z));
    if (found != records_.end()) {
        current_ = found->second;
    }
}

void Module14Render::scale(float x, float y, float z, const Module14RenderOptions& options,
                           const Module14RenderHost& host) {
    if (!current_) {
        return;
    }
    if (x == 0.9375f && y == 0.9375f && z == 0.9375f) {
        if (options.polygon_offset) {
            host.capability(host.context, polygon_offset_fill, true);
            host.offset(host.context, 1.0f, -1'100'000.0f);
            applied_offset_ = true;
        }
        if (options.tint) {
            if (current_->primary_color) {
                current_rgb_ = player_tint(*current_, options);
            }
            reapply_tint(options, host);
            applied_tint_ = true;
        }
    } else if (x == 1.0f / 3.0f && y == 1.0f / 3.0f && z == 1.0f / 3.0f) {
        blend_marker_ = true;
        reapply_tint(options, host);
    } else if (x == -0.0266666691750288f && y == -0.0266666691750288f && z == 0.0266666691750288f) {
        finish_model(host);
    }
}

bool Module14Render::enable(uint32_t capability, const Module14RenderHost& host) {
    if (capability == cull_face && current_) {
        finish_model(host);
    }
    return capability == fog && records_.empty();
}

void Module14Render::disable(uint32_t capability, int version, const Module14RenderOptions& options,
                             const Module14RenderHost& host) {
    if (!current_) {
        return;
    }
    if (capability == blend && blend_marker_) {
        blend_marker_ = false;
        reapply_tint(options, host);
    } else if ((capability == blend && version != 13) || (capability == texture_2d && version == 13)) {
        finish_model(host);
    }
}

void Module14Render::reapply_tint(const Module14RenderOptions& options, const Module14RenderHost& host) const {
    if (current_ && options.tint) {
        host.color(host.context, current_->primary_color ? current_rgb_ : options.secondary);
        host.capability(host.context, lighting, false);
    }
}

void Module14Render::finish_model(const Module14RenderHost& host) {
    if (applied_offset_) {
        host.offset(host.context, 1.0f, 1'100'000.0f);
        host.capability(host.context, polygon_offset_fill, false);
        applied_offset_ = false;
    }
    if (applied_tint_) {
        host.white(host.context);
        host.capability(host.context, lighting, true);
        applied_tint_ = false;
    }
    current_.reset();
    blend_marker_ = false;
}

void Module14Render::reset_frame() noexcept {
    current_.reset();
    records_.clear();
    applied_offset_ = applied_tint_ = blend_marker_ = false;
}

void Module14Render::deactivate(const Module14RenderHost& host) {
    finish_model(host);
    records_.clear();
}

}
