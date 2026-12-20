#pragma once

#include <opendrip/jvm.h>

#include "hud_list_internal.hpp"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace opendrip {

std::string hud_key_name_bytes(std::string_view name, bool lowercase);

enum HudModuleCategory { combat = 0, visual = 1, movement = 2, utility = 3 };
inline constexpr uint32_t hud_module_category_mask = (1U << (utility + 1)) - 1;

struct HudModuleCatalogEntry {
    const char* name;
    HudModuleCategory category;
    bool listed = true;
};

inline constexpr std::array hud_module_catalog{
    HudModuleCatalogEntry{"Sprint Reset", combat},
    HudModuleCatalogEntry{"Triggerbot", combat},
    HudModuleCatalogEntry{"Tracers", visual},
    HudModuleCatalogEntry{"Chat", visual, false},
    HudModuleCatalogEntry{"Aim Assist", combat},
    HudModuleCatalogEntry{"Anti-Bot", utility},
    HudModuleCatalogEntry{"Auto Clicker", combat},
    HudModuleCatalogEntry{"Auto Item", utility},
    HudModuleCatalogEntry{"Auto Soup", utility},
    HudModuleCatalogEntry{"Auto Totem", utility},
    HudModuleCatalogEntry{"Backtrack", combat},
    HudModuleCatalogEntry{"Block ESP", visual},
    HudModuleCatalogEntry{"Bridge Assist", movement},
    HudModuleCatalogEntry{"Chams", visual},
    HudModuleCatalogEntry{"Chest Stealer", utility},
    HudModuleCatalogEntry{"Fake Lag", movement},
    HudModuleCatalogEntry{"Lag Range", combat},
    HudModuleCatalogEntry{"Fast Break", utility},
    HudModuleCatalogEntry{"Fast Place", utility},
    HudModuleCatalogEntry{"Fireballs", visual},
    HudModuleCatalogEntry{"Freelook", visual},
    HudModuleCatalogEntry{"Friends", utility, false},
    HudModuleCatalogEntry{"Item ESP", visual},
    HudModuleCatalogEntry{"Outlines", visual},
    HudModuleCatalogEntry{"HUD", visual, false},
    HudModuleCatalogEntry{"Macros", utility},
    HudModuleCatalogEntry{"Misplace", combat},
    HudModuleCatalogEntry{"Options", utility, false},
    HudModuleCatalogEntry{"Name Tags", visual},
    HudModuleCatalogEntry{"Notifications", visual, false},
    HudModuleCatalogEntry{"Player ESP", visual},
    HudModuleCatalogEntry{"Reach", combat},
    HudModuleCatalogEntry{"Refill", utility},
    HudModuleCatalogEntry{"Right Clicker", utility},
    HudModuleCatalogEntry{"Sprint", movement},
    HudModuleCatalogEntry{"Strafe", movement},
    HudModuleCatalogEntry{"Timer", movement},
    HudModuleCatalogEntry{"Velocity", combat},
    HudModuleCatalogEntry{"Block-in", utility},
    HudModuleCatalogEntry{"Radar", visual},
    HudModuleCatalogEntry{"Bed Plates", visual},
    HudModuleCatalogEntry{"Trajectories", visual},
    HudModuleCatalogEntry{"Target Indicator", visual, false},
    HudModuleCatalogEntry{"Hit Select", combat},
};

struct HudModuleState {
    bool enabled = false;
    std::optional<uint64_t> transition;

    bool observe(bool active, uint64_t now_ms) noexcept;
    uint64_t transition_ms(uint64_t now_ms) const noexcept;
};

enum class HudModuleListSource { plain, catalog, live };

struct HudModuleSuffixRange {
    float minimum = 0.0f;
    float maximum = 0.0f;
};

struct HudModuleListLiveInputs {
    std::array<uint8_t, hud_module_catalog.size()> virtual_keys{};
    uint8_t sprint_reset_mode = 0;
    bool triggerbot_blatant = false;
    bool aim_assist_adaptive = false;
    float auto_clicker_rate = 0.0f;
    int32_t backtrack_hold_millis = 0;
    bool block_esp_caves = false;
    uint8_t fake_lag_mode = 0;
    int32_t lag_range_delay_millis = 0;
    HudModuleSuffixRange misplace_range;
    std::optional<bool> player_esp_world_box;
    float reach_maximum = 0.0f;
    int32_t reach_history_length = 0;
    std::optional<float> reach_bounds_expansion;
    float right_clicker_rate = 0.0f;
    float timer_factor = 1.0f;
    bool velocity_legit = false;
    HudModuleSuffixRange velocity_horizontal;
};

struct HudModuleListAppearance {
    uint32_t hidden_categories = 0;
    bool alternate = false;
    bool show_suffix = false;
    bool show_keys = false;
};

class HudModuleList {
public:
    HudModuleList(const OpenDripJvmHudListV1& input, HudModuleListSource source, uint64_t now_ms);
    HudModuleList(const HudModuleList&) = delete;
    HudModuleList& operator=(const HudModuleList&) = delete;

    void update_live_row(size_t index, const HudModuleState& state, uint64_t now_ms) noexcept;
    OpenDripHudListV1 layout(float width, uint64_t now_ms, bool rounded, uint32_t accent_argb,
                            bool fireball_warning_active, bool timer_active = false, bool lag_range_active = false);
    HudModuleListAppearance& appearance() noexcept { return appearance_; }
    float font_scale() const noexcept { return font_scale_; }
    bool is_live() const noexcept { return live_; }

private:
    struct CatalogRow {
        size_t index;
        uint32_t name_argb;
        uint32_t detail_argb;
    };

    std::vector<OpenDripHudModule> modules_;
    std::vector<std::array<std::optional<std::string>, 4>> labels_;
    std::vector<CatalogRow> catalog_rows_;
    bool live_;
    float font_scale_;
    HudModuleListAppearance appearance_;
};

class HudModuleListRows {
public:
    void rebuild(const std::shared_ptr<HudModuleList>& source, std::optional<float> logical_width, uint64_t now_ms,
                 bool rounded, uint32_t accent_argb, bool fireball_warning_active, bool timer_active = false,
                 bool lag_range_active = false, const HudModuleListLiveInputs* live = nullptr,
                 float scale_multiplier = 1.0f);
    const std::vector<OpenDripHudListRow>& rows() const noexcept { return rows_; }
    float text_size() const noexcept { return text_size_; }
    float height() const noexcept { return height_; }

private:
    struct DetailLabels {
        std::string key;
        std::string suffix;
    };

    std::shared_ptr<HudModuleList> owner_;
    std::vector<DetailLabels> detail_labels_;
    // Native module+0x20 keeps the last formatted Sprint Reset suffix when
    // the out-of-range mode branch returns success without writing it.
    std::string sprint_reset_suffix_;
    std::vector<OpenDripHudListRow> rows_;
    // Reuse the previous frame's storage only after its strings and rows
    // have been replaced together. Failed layouts leave the published rows intact.
    std::vector<OpenDripHudListRow> pending_rows_;
    std::vector<DetailLabels> pending_details_;
    std::vector<MeasuredHudModule> measured_;
    float text_size_ = 0.0f;
    float height_ = 0.0f;
};

}
