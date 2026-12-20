#pragma once

#include "../../modules/visual/hud_fps.hpp"
#include "../../modules/visual/hud_header.hpp"
#include "../../modules/visual/hud_layout_size.hpp"
#include "../../modules/visual/hud_module_list.hpp"
#include "../../modules/visual/notifications.hpp"
#include "../../modules/visual/chat_unread.hpp"
#include "../../modules/visual/fireballs_warning.hpp"
#include "../../modules/visual/player_screen_equipment.hpp"
#include "hud_gl_internal.hpp"

#include <array>
#include <memory>
#include <optional>

struct OpenDripJvmHudSettingsV1;

namespace opendrip {

struct FireballWarning;
struct HudInventoryHint;
struct HudBedLabels;
struct HudPanel;
struct HudRadar;
struct PlayerArrowHudFrame;

struct PlayerScreenOverlayHudFrame {
    const std::vector<PlayerSkeletonRecord>& records;
    const std::vector<PlayerTagEquipment>& equipment;
    PlayerScreenEquipmentSettings settings;
    FireballWarningCamera camera;
    int version;
    bool hide_excluded;
};

class HudOverlay {
public:
    HudOverlay();

    using DisplayDimension = std::optional<int32_t> (*)(void* context, bool width);

    struct RowInputs {
        void* context;
        DisplayDimension display_dimension;
        uint64_t wall_millis;
        bool timer_active;
        bool lag_range_active;
        const HudModuleListLiveInputs* module_list_live;
        float module_scale;
    };

    struct HostQueries {
        void* context;
        int32_t (*scene_texture)(void* context);
        DisplayDimension display_dimension;
        bool enter_stage16;
        bool draw_hud;
        bool chat_open;
        bool legacy_client;
        bool enabled;
        void (*prepare_warning)(void* context) = nullptr;
        const PlayerArrowHudFrame* player_arrows = nullptr;
        const PlayerScreenOverlayHudFrame* screen_overlay = nullptr;
        uint64_t wall_millis;
        void (*prepare_panel)(void* context) = nullptr;
        const GlClearColorCache* clear_color_cache = nullptr;
        const GlTextureCache* texture_cache = nullptr;
        const HudRasterCache* raster_cache = nullptr;
        std::optional<bool> drop_shadow;
    };

    void observe_gui_tick(std::optional<int32_t> tick) noexcept;
    void invalidate_layout() noexcept { layout_size_.invalidate(); }
    std::array<int, 2> physical_size(void* context, DisplayDimension query);
    void rebuild_rows(HudNoticeQueue& notices, const std::shared_ptr<HudModuleList>& modules, const HudHeader& header,
                      const OpenDripJvmHudSettingsV1& settings, HudNoticeClock notice_clock, RowInputs host);
    void frame(const HudHeader& header, HudPanel& panel, const HudInventoryHint* inventory_hint, const HudRadar* radar,
               const FireballWarning* warning, const HudBedLabels* beds, std::optional<float> list_font_scale,
               const OpenDripJvmHudSettingsV1& settings, HostQueries host, GlBlurWork& work);
    void sample_fps();
    void advance_font_cache() {
        if (renderer_) hud_gl_advance_immediate_text_cache(*renderer_);
    }
    bool stop();
    HudFontState& font_state() noexcept { return font_state_; }

private:
    struct DisplayDimensions;

    bool renderer_ready();
    void observe_draw_surface(const DisplayDimensions& dimensions) noexcept;
    std::array<int, 2> physical_size(DisplayDimensions& dimensions);

    HudFps fps_;
    HudUnreadBadge unread_badge_;
    HudLayoutSize layout_size_;
    HudLayoutSize panel_layout_size_;
    HudModuleListRows module_rows_;
    HudTopRows top_rows_;
    HudNoticeRows notice_rows_;
    HudFontState font_state_;
    std::array<void*, 2> draw_surface_{};
    // The physical width and height are cached separately from the list layout.
    std::array<int, 2> physical_pixels_{-1, -1};
    bool warning_active_ = false;
    void* attempted_context_ = nullptr;
    OpenDripHudGl* renderer_ = nullptr;
    // Reused capture buffers preserve capacity like the native font queue.
    std::vector<OpenDripHudRow> masks_;
    std::vector<OpenDripHudColor> colors_;
    HudElementGlyphs element_glyphs_;
    std::vector<HudFontTextFragment> text_scratch_;
    std::vector<HudFontIcon> icon_scratch_;
    std::vector<FireballWarningArrow> arrow_scratch_;
};

}
