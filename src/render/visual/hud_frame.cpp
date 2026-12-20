#include <opendrip/hud_frame.h>

namespace {

constexpr int32_t initial_refresh_hz = 320;

bool due(uint64_t now, uint64_t last, uint64_t interval) {
    return now >= last && now - last >= interval;
}

struct Output {
    const OpenDripHudFrameTargetV1& target;

    bool execute(OpenDripHudFrameAction action, OpenDripHudLayer destination,
                 OpenDripHudLayer source = OPENDRIP_HUD_PRESENT, bool straight = false) const {
        const OpenDripHudFrameCommand command{action, destination, source, straight};
        return target.execute(target.context, &command) != 0;
    }

    bool capture(OpenDripHudLayer layer, bool phase16) const {
        return execute(OPENDRIP_HUD_CLEAR_LAYER, layer) &&
               (!phase16 || execute(OPENDRIP_HUD_DRAW_STAGE, layer));
    }

    bool blend(OpenDripHudLayer destination, OpenDripHudLayer source, bool straight = false) const {
        return execute(OPENDRIP_HUD_BLEND_LAYER, destination, source, straight);
    }
};

void refresh_display(OpenDripHudFrameState& state, const OpenDripHudFrameTargetV1& target) {
    if (!target.current_display) {
        return;
    }
    const auto display = target.current_display(target.context);
    if (display && display != state.display) {
        state.display = display;
        const auto hz = target.display_refresh_hz(target.context, display);
        if (hz > 0) {
            state.refresh_hz = hz;
        }
    }
}

bool capture_elements(const Output& out, bool phase16, bool layered, bool effects) {
    if (!out.capture(OPENDRIP_HUD_ELEMENTS, phase16)) {
        return false;
    }
    const auto text_layer = layered ? OPENDRIP_HUD_FOREGROUND : OPENDRIP_HUD_ELEMENTS;
    if ((layered && !out.execute(OPENDRIP_HUD_CLEAR_LAYER, text_layer)) ||
        !out.execute(OPENDRIP_HUD_DRAW_TEXT, text_layer)) {
        return false;
    }
    if (!layered || !effects) {
        return true;
    }
    return out.execute(OPENDRIP_HUD_CLEAR_LAYER, OPENDRIP_HUD_BLUR_SOURCE) &&
           out.blend(OPENDRIP_HUD_BLUR_SOURCE, OPENDRIP_HUD_ELEMENTS) &&
           out.blend(OPENDRIP_HUD_BLUR_SOURCE, OPENDRIP_HUD_COMBINED) &&
           out.blend(OPENDRIP_HUD_BLUR_SOURCE, OPENDRIP_HUD_FOREGROUND) &&
           out.execute(OPENDRIP_HUD_CLEAR_LAYER, OPENDRIP_HUD_BLUR) &&
           out.execute(OPENDRIP_HUD_FILTER_LAYER, OPENDRIP_HUD_BLUR, OPENDRIP_HUD_BLUR_SOURCE);
}

bool present(const Output& out, bool layered, bool effects) {
    if (!out.blend(OPENDRIP_HUD_PRESENT, OPENDRIP_HUD_ELEMENTS, layered)) {
        return false;
    }
    if (layered && (!out.blend(OPENDRIP_HUD_PRESENT, OPENDRIP_HUD_SCENE_EFFECT, true) ||
                    (effects && !out.blend(OPENDRIP_HUD_PRESENT, OPENDRIP_HUD_BLUR, true)) ||
                    !out.blend(OPENDRIP_HUD_PRESENT, OPENDRIP_HUD_FOREGROUND, true))) {
        return false;
    }
    return out.blend(OPENDRIP_HUD_PRESENT, OPENDRIP_HUD_COMBINED);
}

}

int opendrip_hud_compose_frame(OpenDripHudFrameState* state, const OpenDripHudFrameV1* frame,
                               const OpenDripHudFrameTargetV1* target) {
    if (!state || !frame || !target || frame->size != sizeof(*frame) || target->size != sizeof(*target) ||
        !target->execute || (target->current_display == nullptr) != (target->display_refresh_hz == nullptr)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (frame->viewport_width < 5 || frame->viewport_height < 5) {
        return OPENDRIP_OK;
    }
    const Output out{*target};
    const bool layered = frame->mode == 0;
    const auto now = frame->time_ms;
    const auto hz = state->refresh_hz > 0 ? state->refresh_hz : initial_refresh_hz;
    const bool capture_rows = due(now, state->last_rows_ms, 16);
    if (capture_rows) {
        refresh_display(*state, *target);
        if (!out.capture(OPENDRIP_HUD_ROWS, frame->phase16) ||
            !out.execute(OPENDRIP_HUD_DRAW_TEXT, OPENDRIP_HUD_ROWS)) {
            return OPENDRIP_HOST_FAILURE;
        }
    }
    if (due(now, state->last_elements_ms, 1000 / hz)) {
        if (!capture_elements(out, frame->phase16, layered, frame->effects)) {
            return OPENDRIP_HOST_FAILURE;
        }
        state->last_elements_ms = now;
    }
    if (due(now, state->last_combined_ms, layered ? 8 : 16)) {
        if (!out.capture(OPENDRIP_HUD_COMBINED, frame->phase16) ||
            !out.blend(OPENDRIP_HUD_COMBINED, OPENDRIP_HUD_ROWS)) {
            return OPENDRIP_HOST_FAILURE;
        }
        state->last_combined_ms = now;
    }
    if (capture_rows) {
        const auto action = layered ? OPENDRIP_HUD_CAPTURE_SCENE_EFFECT : OPENDRIP_HUD_CLEAR_LAYER;
        if (!out.execute(action, OPENDRIP_HUD_SCENE_EFFECT)) {
            return OPENDRIP_HOST_FAILURE;
        }
        state->last_rows_ms = now;
    }
    return present(out, layered, frame->effects) ? OPENDRIP_OK : OPENDRIP_HOST_FAILURE;
}
