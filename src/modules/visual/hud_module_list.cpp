#include "hud_module_list.hpp"

#include "../shared/legacy_crt_ctype.hpp"
#include "../shared/msvcrt_vsprintf.hpp"

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

#include "hud_font_metrics.hpp"

namespace opendrip {

namespace {

constexpr OpenDripHudListFontV1 list_font{
    sizeof(OpenDripHudListFontV1), nullptr,
    [](void*, const char* text, float size) { return hud_text_width(text, size); },
    [](void*, float size) { return hud_text_line_height(size); },
};

void fold_ascii(std::string& text, bool lowercase) {
    for (auto& ch : text) {
        if (lowercase && ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch + ('a' - 'A'));
        } else if (!lowercase && ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - ('a' - 'A'));
        }
    }
}

std::string key_name(uint8_t virtual_key, bool lowercase) {
    if (!virtual_key) {
        return {};
    }
    // Context resources for the native mouse-key slots (+0x190..+0x1d0);
    // virtual keys 5 and 6 intentionally select M5 and M4 respectively.
    constexpr std::array<const char*, 7> mouse_names{
        nullptr, "LMB", "RMB", nullptr, "M3", "M5", "M4",
    };
    std::string label;
    if (virtual_key < mouse_names.size() && mouse_names[virtual_key]) {
        label = hud_key_name_bytes(mouse_names[virtual_key], lowercase);
    } else {
        std::array<char, 50> ansi{};
        const auto scan = MapVirtualKeyA(virtual_key, MAPVK_VK_TO_VSC);
        const int length = GetKeyNameTextA(static_cast<LONG>(scan << 16), ansi.data(), static_cast<int>(ansi.size()));
        if (length > 0) {
            label = hud_key_name_bytes({ansi.data(), ansi.size()}, lowercase);
        }
    }
    if (label.empty()) {
        return {};
    }
    // The live list wraps every resolved key caption through the "[%s]" resource.
    std::string formatted;
    formatted.reserve(label.size() + 2);
    formatted.push_back('[');
    formatted += label;
    formatted.push_back(']');
    return formatted;
}

std::string format_suffix(const char* pattern, ...) {
    char text[64]{};
    va_list arguments;
    va_start(arguments, pattern);
    const auto formatter = legacy_vsprintf_s();
    const int length = formatter ? formatter(text, sizeof(text), pattern, arguments) :
                                   std::vsnprintf(text, sizeof(text), pattern, arguments);
    va_end(arguments);
    if (length < 0 || static_cast<std::size_t>(length) >= sizeof(text)) {
        return {};
    }
    return {text, static_cast<std::size_t>(length)};
}

std::string live_suffix(uint32_t id, const HudModuleListLiveInputs& live) {
    switch (id) {
        case 1: {
            constexpr std::array modes{"W-Tap", "S-Tap", "Sneak", "No Stop"};
            return live.sprint_reset_mode < modes.size() ? modes[live.sprint_reset_mode] : std::string{};
        }
        case 2:
            return live.triggerbot_blatant ? "Blatant" : "Legit";
        case 5:
            return live.aim_assist_adaptive ? "Adaptive" : "Center";
        case 7: {
            const auto rate = live.auto_clicker_rate;
            // CVTTSS2SI yields the minimum signed value for unrepresentable inputs.
            const int32_t truncated = rate >= -0x1p31f && rate < 0x1p31f ?
                static_cast<int32_t>(rate) : std::numeric_limits<int32_t>::min();
            return format_suffix("%d CPS", truncated);
        }
        case OPENDRIP_JVM_HUD_MODULE_BACKTRACK:
            return format_suffix("%d ms", live.backtrack_hold_millis);
        case 12:
            return live.block_esp_caves ? "Caves" : "Blocks";
        case 16: {
            constexpr std::array modes{"Static", "Hold", "Toggle", "Proximity", "Anti-Combo"};
            // The original switch table sends out-of-range modes to its Hold branch.
            return live.fake_lag_mode <= 4 ? modes[live.fake_lag_mode] : modes[1];
        }
        case OPENDRIP_JVM_HUD_MODULE_LAG_RANGE:
            return format_suffix("%d ms", live.lag_range_delay_millis);
        case 27:
            return format_suffix("%.1f-%.1f", static_cast<double>(live.misplace_range.minimum),
                                 static_cast<double>(live.misplace_range.maximum));
        case 31:
            if (live.player_esp_world_box) {
                return *live.player_esp_world_box ? "3D" : "2D";
            }
            return {};
        case 32: {
            if (live.reach_history_length > 0) {
                return format_suffix("%.2f (%d tick)", static_cast<double>(live.reach_maximum),
                                     live.reach_history_length);
            }
            if (live.reach_bounds_expansion) {
                return format_suffix("%.2f (%.2f)", static_cast<double>(live.reach_maximum),
                                     static_cast<double>(*live.reach_bounds_expansion));
            }
            return format_suffix("%.2f", static_cast<double>(live.reach_maximum));
        }
        case 34:
            return format_suffix("%.0f CPS", static_cast<double>(live.right_clicker_rate));
        case OPENDRIP_JVM_HUD_MODULE_TIMER:
            return format_suffix("%.2fx", static_cast<double>(live.timer_factor));
        case 38:
            return live.velocity_legit ? "Legit" :
                format_suffix("%.0f-%.0f%%", static_cast<double>(live.velocity_horizontal.minimum),
                              static_cast<double>(live.velocity_horizontal.maximum));
        default:
            return {};
    }
}

}

std::string hud_key_name_bytes(std::string_view name, bool lowercase) {
    static const auto to_upper = legacy_crt_ctype("toupper");
    static const auto to_lower = legacy_crt_ctype("tolower");

    std::string result(name.substr(0, name.find('\0')));
    if (const auto convert = lowercase ? to_lower : to_upper) {
        // The HUD passes sign-extended ANSI bytes to the legacy CRT and then to the font.
        for (auto& byte : result) {
            byte = static_cast<char>(convert(static_cast<signed char>(byte)));
        }
    } else {
        fold_ascii(result, lowercase);
    }
    return result;
}

bool HudModuleState::observe(bool active, uint64_t now_ms) noexcept {
    if (enabled == active) {
        return false;
    }
    const uint64_t elapsed = now_ms - transition_ms(now_ms);
    // The complementary age keeps an in-flight animation continuous on reversal.
    transition = now_ms - (elapsed < hud_transition_ms ? hud_transition_ms - elapsed : 0);
    enabled = active;
    return true;
}

uint64_t HudModuleState::transition_ms(uint64_t now_ms) const noexcept {
    return transition.value_or(now_ms - hud_transition_ms);
}

HudModuleList::HudModuleList(const OpenDripJvmHudListV1& input, HudModuleListSource source, uint64_t now_ms)
    : modules_(input.modules, input.modules + input.module_count), labels_(input.module_count),
      live_(source == HudModuleListSource::live), font_scale_(input.font_scale),
      appearance_{input.hidden_categories, input.alternate != 0, input.show_suffix != 0, input.show_keys != 0} {
    for (size_t index = 0; index < modules_.size(); ++index) {
        auto& module = modules_[index];
        if (source != HudModuleListSource::plain && (module.id == OPENDRIP_JVM_HUD_MODULE_LAG_RANGE ||
                                                    module.id == OPENDRIP_JVM_HUD_MODULE_FIREBALL_WARNING ||
                                                    module.id == OPENDRIP_JVM_HUD_MODULE_TIMER)) {
            catalog_rows_.push_back({index, module.name_argb, module.detail_argb});
        }
        module.transition_ms += now_ms - input.frame_ms;
        const std::array fields{&module.name, &module.alternate_name, &module.suffix, &module.key};
        for (size_t label = 0; label < fields.size(); ++label) {
            if (*fields[label]) {
                auto& copy = labels_[index][label].emplace(*fields[label]);
                *fields[label] = copy.c_str();
            }
        }
        if (live_ && !module.alternate_name) {
            auto& alternate_name = labels_[index][1].emplace(module.name);
            fold_ascii(alternate_name, true);
            module.alternate_name = alternate_name.c_str();
        }
    }
}

void HudModuleList::update_live_row(size_t index, const HudModuleState& state, uint64_t now_ms) noexcept {
    if (live_) {
        auto& module = modules_[index];
        module.enabled = state.enabled;
        module.transition_ms = state.transition_ms(now_ms);
    }
}

OpenDripHudListV1 HudModuleList::layout(float width, uint64_t now_ms, bool rounded, uint32_t accent_argb,
                                        bool fireball_warning_active, bool timer_active, bool lag_range_active) {
    for (const auto& row : catalog_rows_) {
        auto& module = modules_[row.index];
        const bool active = (module.id == OPENDRIP_JVM_HUD_MODULE_LAG_RANGE && lag_range_active) ||
                            (module.id == OPENDRIP_JVM_HUD_MODULE_FIREBALL_WARNING && fireball_warning_active) ||
                            (module.id == OPENDRIP_JVM_HUD_MODULE_TIMER && timer_active);
        module.name_argb = active ? 0xffdd2222U : row.name_argb;
        module.detail_argb = active ? 0xffdd9999U : row.detail_argb;
    }
    return {sizeof(OpenDripHudListV1), appearance_.hidden_categories, now_ms, width - (rounded ? 2.0f : 1.0f),
            font_scale_, accent_argb, rounded, appearance_.alternate, appearance_.show_suffix, appearance_.show_keys,
            modules_.data(), modules_.size()};
}

void HudModuleListRows::rebuild(const std::shared_ptr<HudModuleList>& source, std::optional<float> logical_width,
                                uint64_t now_ms, bool rounded, uint32_t accent_argb,
                                bool fireball_warning_active, bool timer_active, bool lag_range_active,
                                const HudModuleListLiveInputs* live, float scale_multiplier) {
    if (!source) {
        rows_.clear();
        detail_labels_.clear();
        pending_rows_.clear();
        pending_details_.clear();
        measured_.clear();
        owner_.reset();
        text_size_ = 0.0f;
        // Stage 4 skips writing the list height when the list is disabled.
        return;
    }

    if (!logical_width || !std::isfinite(*logical_width)) {
        return;
    }

    const float font_scale = source->font_scale() * scale_multiplier;
    const float text_size = font_scale * 10.0f;
    if (!(text_size > 1.0f) || text_size >= static_cast<float>(std::numeric_limits<int>::max())) {
        return;
    }

    try {
        auto input = source->layout(*logical_width, now_ms, rounded, accent_argb, fireball_warning_active,
                                    timer_active, lag_range_active);
        input.font_scale = font_scale;
        std::array<OpenDripHudModule, hud_module_catalog.size()> modules;
        auto& detail_labels = pending_details_;
        if (live && source->is_live() && (input.show_keys || input.show_suffix) && input.module_count <= modules.size()) {
            std::copy_n(input.modules, input.module_count, modules.begin());
            input.modules = modules.data();
            for (size_t index = 0; index < input.module_count; ++index) {
                auto& row = modules[index];
                if (!hud_module_listed(row, input)) {
                    continue;
                }
                std::string key;
                if (input.show_keys && !row.key && row.id > 0 && row.id <= live->virtual_keys.size()) {
                    key = key_name(live->virtual_keys[row.id - 1], input.alternate != 0);
                }
                bool suffix_present = false;
                std::string suffix;
                if (input.show_suffix && !row.suffix) {
                    if (row.id == 1) {
                        constexpr std::array modes{"W-Tap", "S-Tap", "Sneak", "No Stop"};
                        if (live->sprint_reset_mode < modes.size()) {
                            sprint_reset_suffix_ = modes[live->sprint_reset_mode];
                        }
                        // Out-of-range modes return success without writing the native
                        // buffer, so the previous suffix (possibly empty) stays present.
                        suffix = sprint_reset_suffix_;
                        suffix_present = true;
                    } else {
                        suffix = live_suffix(row.id, *live);
                        suffix_present = !suffix.empty();
                    }
                }
                if (input.alternate) {
                    fold_ascii(suffix, true);
                }
                if (!key.empty() || suffix_present) {
                    if (detail_labels.empty()) {
                        detail_labels.resize(input.module_count);
                    }
                    auto& text = detail_labels[index];
                    if (!key.empty()) {
                        text.key = std::move(key);
                        row.key = text.key.c_str();
                    }
                    if (suffix_present) {
                        text.suffix = std::move(suffix);
                        row.suffix = text.suffix.c_str();
                    }
                }
            }
        }
        auto& rows = pending_rows_;
        rows.resize(input.module_count);
        OpenDripHudListExtent extent{};
        const int result = build_hud_list_rows(input, list_font, rows.data(), extent, measured_);
        if (result == OPENDRIP_OK) {
            rows.resize(extent.row_count);
            rows_.swap(rows);
            // Keep the published strings alive until their rows are replaced together.
            detail_labels_.swap(detail_labels);
            owner_ = source;
            text_size_ = text_size;
            height_ = extent.height;
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    // Keep capacity, but never retain borrowed module or text pointers between builds.
    measured_.clear();
    pending_rows_.clear();
    pending_details_.clear();
}

}
