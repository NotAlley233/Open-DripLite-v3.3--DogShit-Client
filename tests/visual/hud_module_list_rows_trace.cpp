#include "modules/visual/hud_layout_size.hpp"
#include "modules/visual/hud_module_list.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <clocale>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using opendrip::HudModuleList;
using opendrip::HudModuleListLiveInputs;
using opendrip::HudModuleListRows;
using opendrip::HudModuleListSource;
using opendrip::HudModuleState;
using opendrip::HudLayoutSize;

constexpr uint64_t snapshot_ms = 1'000;
constexpr uint64_t now_ms = 1'780'000'000'000;
constexpr uint32_t accent = 0xff3388ccU;

int trace_key_case(const char* locale) {
    const auto library = LoadLibraryExW(L"msvcrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) {
        return 1;
    }
    const auto address = GetProcAddress(library, "setlocale");
    const auto set_locale = reinterpret_cast<decltype(&std::setlocale)>(reinterpret_cast<void*>(address));
    if (!set_locale || !set_locale(LC_CTYPE, locale)) {
        return 1;
    }

    bool lowercase;
    std::string hex;
    while (std::cin >> lowercase >> hex) {
        std::string name;
        for (size_t offset = 0; offset + 1 < hex.size(); offset += 2) {
            name.push_back(static_cast<char>(std::stoul(hex.substr(offset, 2), nullptr, 16)));
        }
        for (const unsigned char byte : opendrip::hud_key_name_bytes(name, lowercase)) {
            std::cout << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(byte);
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

void require(bool condition, const char* context) {
    if (!condition) {
        throw std::runtime_error(context);
    }
}

std::shared_ptr<HudModuleList> snapshot(const OpenDripHudModule& module, float font_scale = 1.0f,
                                        bool use_catalog_ids = true) {
    const OpenDripJvmHudListV1 input{sizeof(input), 0, snapshot_ms, font_scale, 1, 1, 1, &module, 1};
    return std::make_shared<HudModuleList>(input, use_catalog_ids ? HudModuleListSource::catalog :
                                                                  HudModuleListSource::plain, now_ms);
}

const OpenDripHudListRow& only_row(const HudModuleListRows& rows) {
    require(rows.rows().size() == 1, "expected one published row");
    return rows.rows().front();
}

float anchor(const HudModuleListRows& rows) {
    const auto& mask = only_row(rows).mask;
    return mask.x + mask.width;
}

void check_size_cache() {
    HudLayoutSize size;
    HudModuleListRows rows;
    const auto source = snapshot({1, 0, 0, 1, 1, "First", nullptr, nullptr, nullptr, 0, 0});
    std::array<int, 2> pixels{240, 120};
    std::array<unsigned, 2> reads{};
    const auto read = [&](bool width) {
        const auto axis = width ? 0 : 1;
        ++reads[axis];
        return pixels[axis];
    };
    const auto rebuild = [&](float scale, bool rounded) {
        rows.rebuild(source, size.dimension(true, scale, read), now_ms, rounded, accent, false);
    };
    require(size.observe_tick(10) && rows.rows().empty(), "initial state");
    rebuild(0.5f, false);
    require(anchor(rows) == 239.0f && reads == std::array<unsigned, 2>{1, 0}, "list fills only logical width");

    pixels = {360, 180};
    require(!size.observe_tick(10), "same tick");
    rebuild(1.0f, true);
    require(anchor(rows) == 238.0f && size.dimension(true, 1.0f, read) == 240.0f &&
                size.dimension(false, 1.0f, read) == 90.0f && reads == std::array<unsigned, 2>{1, 1},
            "notice shares the original width and samples its height independently");
    pixels = {480, 320};
    require(size.dimension(false, 0.5f, read) == 90.0f && reads == std::array<unsigned, 2>{1, 1},
            "same tick retains heights across scale changes");

    require(size.observe_tick(11) && anchor(rows) == 238.0f, "invalidating dimensions leaves published rows intact");
    pixels = {360, 180};
    rebuild(1.0f, true);
    require(anchor(rows) == 178.0f && size.dimension(false, 1.0f, read) == 90.0f &&
                reads == std::array<unsigned, 2>{2, 2}, "next tick samples both axes again");

    require(size.observe_tick(std::nullopt), "lack of a tick invalidates dimensions");
    pixels = {640, -1};
    rebuild(2.0f, false);
    require(anchor(rows) == 159.0f && size.dimension(false, 2.0f, read) == -0.25f,
            "logical size keeps signed host dimensions");
    require(size.observe_tick(std::nullopt), "repeated missing tick invalidates dimensions");
    pixels = {610, 0};
    rebuild(0.5f, false);
    require(anchor(rows) == 609.0f && size.dimension(false, 0.5f, read) == 0.0f &&
                size.dimension(false, 1.0f, read) == 0.0f, "logical zero is cached");

    require(size.observe_tick(5) && size.observe_tick(4), "tick rollback invalidates dimensions");
    pixels = {160, 120};
    rebuild(0.5f, false);
    size.invalidate();
    require(!size.observe_tick(4) && anchor(rows) == 159.0f, "explicit invalidation retains published rows");

    pixels[0] = 16'777'217;
    rebuild(5.0f, false);
    require(anchor(rows) == 1'677'720.625f, "convert pixel width to single precision before division");
    require(only_row(rows).text[0].argb == accent, "use the accent for an unspecified name color");
}

void check_rounded_list_width_refresh() {
    HudLayoutSize size;
    HudModuleListRows rows;
    const auto source = snapshot({1, 0, 0, 1, 1, "Visible", nullptr, nullptr, nullptr, 0, 0});
    rows.rebuild(source, 240.0f, now_ms, false, accent, false);
    const auto height = rows.height();
    require(height > 0.0f && height == only_row(rows).mask.height, "stage 4 publishes the final list height");

    int pixels = 360;
    unsigned reads = 0;
    const auto read = [&](bool width) {
        require(width, "stage 16 only reads the logical width");
        ++reads;
        return pixels;
    };
    size.observe_tick(1);
    size.refresh_rounded_list_width(false, height, 0.75f, read);
    size.refresh_rounded_list_width(true, 0.0f, 0.75f, read);
    size.refresh_rounded_list_width(true, -1.0f, 0.75f, read);
    size.refresh_rounded_list_width(true, std::numeric_limits<float>::quiet_NaN(), 0.75f, read);
    require(reads == 0, "a live rounded list requires a positive published height");
    size.refresh_rounded_list_width(true, height, 0.75f, read);
    pixels = 640;
    size.refresh_rounded_list_width(true, height, 1.0f, read);
    rows.rebuild(source, size.dimension(true, 1.0f, read), now_ms, true, accent, false);
    require(reads == 1 && anchor(rows) == 238.0f, "stage 4 uses a width sampled by stage 16 on the same GUI tick");

    const auto rounded_height = rows.height();
    rows.rebuild(nullptr, 240.0f, now_ms, true, accent, false);
    require(rows.rows().empty() && rows.height() == rounded_height, "a disabled list retains the last computed height");
    size.observe_tick(2);
    size.refresh_rounded_list_width(false, rows.height(), 1.0f, read);
    require(reads == 1 && size.dimension(true, 1.0f, read) == 320.0f, "a disabled list leaves the next tick to stage 4");

    const auto hidden = snapshot({1, 0, 0, 1, 0, "Hidden", nullptr, nullptr, nullptr, 0, 0});
    rows.rebuild(hidden, 320.0f, now_ms, true, accent, false);
    require(rows.rows().empty() && rows.height() == 0.0f, "a computed empty list publishes a zero height");
}

void check_snapshot_lifetime() {
    HudModuleListRows rows;
    std::string original = "First published snapshot";
    auto source = snapshot({1, 0, 0, 1, 1, original.c_str(), nullptr, nullptr, nullptr, 0, 0});
    original.assign("new caller text");
    std::weak_ptr<HudModuleList> old_owner = source;
    rows.rebuild(source, 240.0f, now_ms, false, accent, false);
    source.reset();
    const char* const old_name = only_row(rows).text[0].text;
    require(!old_owner.expired() && std::string_view(old_name) == "First published snapshot",
            "published row owns a copy of caller text");
    require(rows.text_size() == 10.0f, "published font size");
    const auto* first_storage = rows.rows().data();

    auto replacement = snapshot({2, 0, 0, 1, 1, "Replacement", nullptr, nullptr, nullptr, 0, 0}, 1.5f);
    std::weak_ptr<HudModuleList> new_owner = replacement;
    rows.rebuild(replacement, std::nullopt, now_ms, false, accent, false);
    rows.rebuild(replacement, std::numeric_limits<float>::quiet_NaN(), now_ms, false, accent, false);
    require(only_row(rows).text[0].text == old_name && rows.text_size() == 10.0f,
            "unusable dimensions retain the published snapshot");

    const auto malformed = snapshot({3, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr, 0, 0});
    rows.rebuild(malformed, 240.0f, now_ms, false, accent, false);
    const auto bad_font = snapshot({3, 0, 0, 1, 1, "Bad font", nullptr, nullptr, nullptr, 0, 0},
                                   std::numeric_limits<float>::infinity());
    rows.rebuild(bad_font, 240.0f, now_ms, false, accent, false);
    require(!old_owner.expired() && only_row(rows).text[0].text == old_name &&
                std::string_view(old_name) == "First published snapshot" && rows.text_size() == 10.0f,
            "failed layout and bad font retain rows, owner, and font size");

    rows.rebuild(replacement, 240.0f, now_ms, false, accent, false);
    replacement.reset();
    require(old_owner.expired() && !new_owner.expired() &&
                std::string_view(only_row(rows).text[0].text) == "Replacement" && rows.text_size() == 15.0f,
            "successful publication replaces the owner and its rows together");

    auto next = snapshot({4, 0, 0, 1, 1, "Third", nullptr, nullptr, nullptr, 0, 0});
    rows.rebuild(next, 300.0f, now_ms, true, accent, false);
    require(new_owner.expired() && rows.rows().data() == first_storage &&
                only_row(rows).module_id == 4 && std::string_view(only_row(rows).text[0].text) == "Third" &&
                only_row(rows).text_count == 1 && rows.text_size() == 10.0f,
            "a later publication reuses the first row buffer with fresh labels and metrics");

    rows.rebuild(nullptr, std::nullopt, now_ms, false, accent, false);
    require(new_owner.expired() && rows.rows().empty() && rows.text_size() == 0.0f,
            "null source clears published rows and owner");
}

void check_transition_and_warning() {
    HudModuleListRows rows;
    constexpr uint32_t name_color = 0x80123456U;
    constexpr uint32_t detail_color = 0x90102030U;
    const auto source = snapshot({OPENDRIP_JVM_HUD_MODULE_FIREBALL_WARNING, 1, snapshot_ms, 0, 1,
                                  "Warning", "Alternate", "Suffix", "Key", name_color, detail_color}, 1.25f);

    rows.rebuild(source, 240.0f, now_ms + 249, false, accent, false);
    const auto& resting = only_row(rows);
    require(resting.text_count == 3 && resting.mask.height > 0.0f &&
                std::string_view(resting.text[0].text) == "Alternate" &&
                std::string_view(resting.text[1].text) == "Key" && std::string_view(resting.text[2].text) == "Suffix",
            "disabled row at 249 ms retains ordered labels");
    require(resting.text[0].size == 12.5f && resting.text[1].size == 11.5f && resting.text[2].size == 11.5f,
            "publish main and detail text sizes");
    require(resting.text[0].argb == name_color && resting.text[1].argb == detail_color &&
                resting.text[2].argb == detail_color,
            "use supplied colors before the warning");

    rows.rebuild(source, 240.0f, now_ms + 249, false, accent, true);
    const auto& active = only_row(rows);
    require(active.text[0].argb == 0xffdd2222U && active.text[1].argb == 0xffdd9999U &&
                active.text[2].argb == 0xffdd9999U,
            "publish warning colors for the name, key, and suffix");

    rows.rebuild(source, 240.0f, now_ms + 249, false, accent, false);
    const auto& restored = only_row(rows);
    require(restored.text[0].argb == name_color && restored.text[1].argb == detail_color &&
                restored.text[2].argb == detail_color,
            "restore supplied colors on the next rebuild");
    rows.rebuild(source, 240.0f, now_ms + 250, false, accent, true);
    require(rows.rows().empty(), "disabled row expires at 250 ms");
}

void check_timer_colors() {
    HudModuleListRows rows;
    constexpr uint32_t name_color = 0x80123456U;
    constexpr uint32_t detail_color = 0x90102030U;
    const auto timer = snapshot({OPENDRIP_JVM_HUD_MODULE_TIMER, 1, snapshot_ms, 1, 1,
                                 "Timer", nullptr, "Suffix", "Key", name_color, detail_color});
    rows.rebuild(timer, 240.0f, now_ms, false, accent, false, true);
    require(only_row(rows).text[0].argb == 0xffdd2222U && only_row(rows).text[1].argb == 0xffdd9999U &&
                only_row(rows).text[2].argb == 0xffdd9999U, "publish timer colors independently of the warning");
    rows.rebuild(timer, 240.0f, now_ms, false, accent, true, false);
    require(only_row(rows).text[0].argb == name_color && only_row(rows).text[1].argb == detail_color &&
                only_row(rows).text[2].argb == detail_color, "restore timer colors during a fireball warning");
}

void check_lag_range_colors() {
    HudModuleListRows rows;
    constexpr uint32_t name_color = 0x80123456U;
    constexpr uint32_t detail_color = 0x90102030U;
    const OpenDripHudModule module{OPENDRIP_JVM_HUD_MODULE_LAG_RANGE, 1, snapshot_ms, 1, 1,
                                   "Lag Range", nullptr, "Suffix", "Key", name_color, detail_color};
    const auto source = snapshot(module);

    rows.rebuild(source, 240.0f, now_ms, false, accent, false, false, true);
    const auto& active = only_row(rows);
    require(active.text[0].argb == 0xffdd2222U && active.text[1].argb == 0xffdd9999U &&
                active.text[2].argb == 0xffdd9999U, "publish Lag Range colors for the name, key, and suffix");

    rows.rebuild(source, 240.0f, now_ms, false, accent, true, true, false);
    const auto& restored = only_row(rows);
    require(restored.text[0].argb == name_color && restored.text[1].argb == detail_color &&
                restored.text[2].argb == detail_color, "restore Lag Range colors while Fireballs and Timer are active");

    rows.rebuild(snapshot(module, 1.0f, false), 240.0f, now_ms, false, accent, false, false, true);
    const auto& plain = only_row(rows);
    require(plain.text[0].argb == name_color && plain.text[1].argb == detail_color &&
                plain.text[2].argb == detail_color, "preserve caller colors without catalog IDs");
}

void check_live_transitions() {
    HudModuleState state;
    OpenDripHudModule module{35, 2, state.transition_ms(0), 0, 1, "My Sprint", nullptr, nullptr, nullptr, 0, 0};
    const OpenDripJvmHudListV1 input{sizeof(input), 0, 0, 1.0f, 1, 0, 0, &module, 1};
    const auto source = std::make_shared<HudModuleList>(input, HudModuleListSource::live, 0);
    HudModuleListRows rows;
    const auto rebuild = [&](uint64_t time) { rows.rebuild(source, 240.0f, time, false, accent, false); };
    const auto observe = [&](bool enabled, uint64_t time) {
        require(state.observe(enabled, time), "expected a module edge");
        source->update_live_row(0, state, time);
    };

    rebuild(0);
    require(rows.rows().empty(), "never-enabled live rows stay hidden even at clock zero");
    observe(true, 10);
    require(state.transition_ms(30) == 10 && !state.observe(true, 30), "repeat observation preserves transition");
    rebuild(70);
    const auto first = only_row(rows);
    require(std::string_view(first.text[0].text) == "my sprint", "missing alternate folds the live label");
    observe(false, 70);
    require(70 - state.transition_ms(70) == 190, "falling edge uses complementary elapsed time");
    rebuild(70);
    const auto& reversed = only_row(rows);
    require(std::abs(first.mask.width - reversed.mask.width) < 0.0001f &&
                std::abs(first.mask.height - reversed.mask.height) < 0.0001f,
            "a live reversal preserves published geometry");
    rebuild(129);
    require(rows.rows().size() == 1, "quick reversal retains the row until its remaining transition expires");
    rebuild(130);
    require(rows.rows().empty(), "quick reversal expires after the remaining transition");
    observe(true, 130);
    observe(false, 400);
    require(state.transition_ms(400) == 400, "settled rows start a full transition on change");
    observe(true, 450);
    require(state.transition_ms(450) == 250, "rising edge also preserves an in-flight transition");

    const auto plain = snapshot(module, 1.0f, false);
    plain->update_live_row(0, state, 450);
    const auto& plain_module = plain->layout(240.0f, now_ms, false, accent, false).modules[0];
    require(plain_module.enabled == 0 && now_ms - plain_module.transition_ms == snapshot_ms - module.transition_ms,
            "snapshot rebasing retains the caller's transition age and enable state");

    rebuild(500);
    const auto settled = only_row(rows).mask;
    rebuild(249);
    const auto wrapped = only_row(rows).mask;
    require(wrapped.width == settled.width && wrapped.height == settled.height,
            "a wall-clock correction before the transition stamp completes the enabled animation");
    observe(false, 249);
    require(state.transition_ms(249) == 249, "a falling edge after a clock correction starts a new transition");
    rebuild(248);
    require(rows.rows().empty(), "an unsigned underflow expires a disabled row");
}

void check_live_details() {
    constexpr uint32_t timer = OPENDRIP_JVM_HUD_MODULE_TIMER;
    HudModuleListLiveInputs live;
    live.virtual_keys[timer - 1] = 1;
    live.backtrack_hold_millis = -25;
    live.lag_range_delay_millis = 300;
    live.timer_factor = 2.25f;

    HudModuleListRows rows;
    auto rebuild = [&](const std::shared_ptr<HudModuleList>& source, std::optional<float> width = 240.0f) {
        rows.rebuild(source, width, now_ms, false, accent, false, false, false, &live);
    };
    auto source = [&](const OpenDripHudModule& module, bool alternate, bool show_key = true, bool show_suffix = true) {
        const OpenDripJvmHudListV1 input{sizeof(input), 0, now_ms, 1.0f,
                                       alternate, show_suffix, show_key, &module, 1};
        return std::make_shared<HudModuleList>(input, HudModuleListSource::live, now_ms);
    };
    auto check = [&](const char* key, const char* suffix) {
        const auto& row = only_row(rows);
        require(row.text_count == static_cast<size_t>(1 + (key != nullptr) + (suffix != nullptr)),
                "resolved detail count");
        if (key) {
            require(std::string_view(row.text[1].text) == key, "resolved key");
        }
        if (suffix) {
            require(std::string_view(row.text[row.text_count - 1].text) == suffix, "resolved suffix");
        }
    };

    OpenDripHudModule module{timer, 2, now_ms - 1000, 1, 1, "Timer", nullptr, nullptr, nullptr, 0, 0};
    const auto normal = source(module, false);
    rebuild(normal);
    check("[LMB]", "2.25x");
    const auto* published_key = only_row(rows).text[1].text;
    live.timer_factor = 1.0f;
    live.virtual_keys[timer - 1] = 5;
    const auto alternate = source(module, true);
    rebuild(alternate, std::nullopt);
    check("[LMB]", "2.25x");
    require(only_row(rows).text[1].text == published_key, "failed rebuild retains generated strings");
    rebuild(alternate);
    check("[m5]", "1.00x");
    live.virtual_keys[timer - 1] = 6;
    rebuild(source(module, false));
    check("[M4]", "1.00x");
    rebuild(source(module, true, false, false));
    check(nullptr, nullptr);
    rebuild(snapshot(module));
    check(nullptr, nullptr);

    module.key = "EXPLICIT";
    module.suffix = "custom";
    rebuild(source(module, true));
    check("EXPLICIT", "custom");
    module.key = "";
    module.suffix = "";
    rebuild(source(module, false));
    check("", "");

    module.key = module.suffix = nullptr;
    module.id = OPENDRIP_JVM_HUD_MODULE_BACKTRACK;
    module.enabled = 0;
    module.transition_ms = now_ms - 249;
    rebuild(source(module, false));
    check(nullptr, "-25 ms");
    module.id = OPENDRIP_JVM_HUD_MODULE_LAG_RANGE;
    rebuild(source(module, true));
    check(nullptr, "300 ms");
    module.transition_ms = now_ms - 250;
    rebuild(source(module, false));
    require(rows.rows().empty(), "expired row releases generated details");

    module.enabled = 1;
    const auto expect_suffix = [&](uint32_t id, const char* text, bool lower = false) {
        module.id = id;
        rebuild(source(module, lower));
        check(nullptr, text);
    };
    constexpr std::array sprint_reset_labels{"W-Tap", "S-Tap", "Sneak", "No Stop"};
    for (uint8_t mode = 0; mode < sprint_reset_labels.size(); ++mode) {
        live.sprint_reset_mode = mode;
        expect_suffix(1, sprint_reset_labels[mode]);
    }
    live.sprint_reset_mode = 2;
    expect_suffix(1, "Sneak");
    live.sprint_reset_mode = 4;
    expect_suffix(1, "Sneak");
    expect_suffix(1, "sneak", true);
    live.sprint_reset_mode = 0xff;
    expect_suffix(1, "Sneak");
    expect_suffix(2, "Legit");
    live.triggerbot_blatant = true;
    expect_suffix(2, "blatant", true);
    expect_suffix(5, "Center");
    live.aim_assist_adaptive = true;
    expect_suffix(5, "adaptive", true);

    live.auto_clicker_rate = 12.75f;
    expect_suffix(7, "12 CPS");
    expect_suffix(7, "12 cps", true);
    live.auto_clicker_rate = 0x1p31f;
    expect_suffix(7, "-2147483648 CPS");
    expect_suffix(12, "Blocks");
    live.block_esp_caves = true;
    expect_suffix(12, "Caves");
    constexpr std::array fake_lag_labels{"Static", "Hold", "Toggle", "Proximity", "Anti-Combo"};
    for (uint8_t mode = 0; mode < fake_lag_labels.size(); ++mode) {
        live.fake_lag_mode = mode;
        expect_suffix(16, fake_lag_labels[mode]);
    }
    live.fake_lag_mode = 5;
    expect_suffix(16, "Hold");
    live.fake_lag_mode = 255;
    expect_suffix(16, "Hold");

    live.misplace_range = {2.75f, -1.25f};
    expect_suffix(27, "2.8--1.3");
    live.misplace_range = {1.25f, 2.75f};
    expect_suffix(27, "1.3-2.8");
    expect_suffix(31, nullptr);
    live.player_esp_world_box = false;
    expect_suffix(31, "2D");
    live.player_esp_world_box = true;
    expect_suffix(31, "3d", true);
    live.reach_maximum = 3.4f;
    expect_suffix(32, "3.40");
    live.reach_bounds_expansion = 0.2f;
    expect_suffix(32, "3.40 (0.20)");
    live.reach_history_length = 4;
    expect_suffix(32, "3.40 (4 tick)");
    live.right_clicker_rate = 8.75f;
    expect_suffix(34, "9 CPS");
    live.velocity_horizontal = {65.5f, 85.0f};
    expect_suffix(38, "66-85%");
    live.velocity_legit = true;
    expect_suffix(38, "Legit");
    expect_suffix(38, "legit", true);
}

}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--key-case") {
        return trace_key_case(argv[2]);
    }
    try {
        check_size_cache();
        check_rounded_list_width_refresh();
        check_snapshot_lifetime();
        check_transition_and_warning();
        check_timer_colors();
        check_lag_range_colors();
        check_live_transitions();
        check_live_details();
    } catch (const std::runtime_error& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
