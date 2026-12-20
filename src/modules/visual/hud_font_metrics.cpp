#include "hud_font_metrics.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <new>
#include <stdexcept>
#include <utility>

namespace opendrip {
namespace {

struct KerningPair {
    uint16_t key;
    int8_t adjustment;
};

#include "hud_font_metrics.inc"

constexpr uint8_t missing_glyph = '?';
constexpr float glyph_spacing = 2.0f;
constexpr std::string_view chat_codes = "0123456789abcdefr";
constexpr std::array<std::array<float, 3>, chat_codes.size()> chat_colors{{
    {0.f, 0.f, 0.f}, {0.f, 0.f, .66f}, {0.f, .66f, 0.f}, {0.f, .66f, .66f},
    {.66f, 0.f, 0.f}, {.66f, 0.f, .66f}, {1.f, .66f, 0.f}, {.5f, .5f, .5f},
    {.33f, .33f, .33f}, {.33f, .33f, 1.f}, {.33f, 1.f, .33f}, {.33f, 1.f, 1.f},
    {.95f, .31f, .31f}, {1.f, .33f, 1.f}, {1.f, 1.f, .33f}, {1.f, 1.f, 1.f}, {1.f, 1.f, 1.f},
}};
constexpr std::array<std::array<float, 3>, chat_codes.size() - 1> panel_colors{{
    {.2f, .2f, .2f}, {0.f, 0.f, .66f}, {.95f, .08f, .58f}, {.78f, .08f, .52f},
    {.95f, .55f, 0.f}, {.66f, 0.f, .66f}, {1.f, .66f, 0.f}, {.5f, .5f, .5f},
    {.33f, .33f, .33f}, {.33f, .33f, 1.f}, {.95f, .41f, .7f}, {.95f, .51f, .95f},
    {.95f, .65f, 0.f}, {1.f, .33f, 1.f}, {1.f, 1.f, .33f}, {1.f, 1.f, 1.f},
}};

struct TextGlyph {
    uint8_t index;
    uint8_t next_byte;
};

float requested_size(float size) noexcept {
    return size == -1.0f ? 11.0f : size;
}

std::string_view until_nul(std::string_view text) noexcept {
    return text.substr(0, text.find('\0'));
}

uint64_t text_width_key(std::string_view text, bool formatted) noexcept {
    constexpr uint64_t prime = 0x100000001b3ULL;
    uint64_t fnv = 0xcbf29ce484222325ULL;
    uint64_t polynomial = 0;
    for (char byte : text) {
        const auto signed_byte = static_cast<int8_t>(byte);
        const auto value = static_cast<uint64_t>(static_cast<int64_t>(signed_byte));
        fnv = (fnv ^ value) * prime;
        polynomial = polynomial * 31 + value;
    }
    const auto length = static_cast<uint64_t>(text.size());
    const auto text_key = ((fnv ^ length) * prime) ^ ((polynomial ^ length) * prime);
    // Chat history and formatted world labels can share the same width entry.
    return text_key + static_cast<uint64_t>(formatted);
}

std::size_t sequence_size(uint8_t first) noexcept {
    if ((first & 0xe0) == 0xc0) return 2;
    if ((first & 0xf0) == 0xe0) return 3;
    if ((first & 0xf8) == 0xf0) return 4;
    return 1;
}

TextGlyph read_glyph(std::string_view& text) noexcept {
    const auto first = static_cast<uint8_t>(text.front());
    const auto following = static_cast<uint8_t>(text.size() > 1 ? text[1] : 0);
    text.remove_prefix(std::min(sequence_size(first), text.size()));
    if (first == 0xc2 && following == 0xa7) {
        return {0xa7, 0xa7};
    }
    return {text_advances[first] ? first : missing_glyph, following};
}

int kerning(TextGlyph glyph) noexcept {
    if (glyph.index >= 128 || glyph.next_byte == 0 || glyph.next_byte >= 128) return 0;

    const auto key = static_cast<uint16_t>((glyph.index << 8) | glyph.next_byte);
    const auto end = std::end(kerning_pairs);
    const auto pair = std::lower_bound(std::begin(kerning_pairs), end, key,
                                       [](const KerningPair& entry, uint16_t target) { return entry.key < target; });
    return pair != end && pair->key == key ? pair->adjustment : 0;
}

float advance(uint8_t drawn_index, TextGlyph glyph) noexcept {
    return static_cast<float>(text_advances[drawn_index] + kerning(glyph)) + glyph_spacing;
}

}

thread_local HudTextWidthCache* HudTextWidthCache::active_ = nullptr;

HudTextWidthCache::Scope::Scope(HudTextWidthCache& cache) noexcept
    : previous_(std::exchange(active_, &cache)) {}

HudTextWidthCache::Scope::~Scope() {
    active_ = previous_;
}

void HudTextWidthCache::advance_phase6() noexcept {
    for (auto entry = widths_.begin(); entry != widths_.end();) {
        if (--entry->second.age == 0) {
            entry = widths_.erase(entry);
        } else {
            ++entry;
        }
    }
}

float HudTextWidthCache::measure(std::string_view text, float size, bool formatted, Measure uncached) noexcept {
    if (!active_) {
        return uncached(text, size);
    }
    text = until_nul(text);
    if (text.empty()) {
        return 0.0f;
    }

    constexpr uint8_t age = 100;
    const auto scale = requested_size(size) / text_base_size;
    const auto key = text_width_key(text, formatted);
    auto& widths = active_->widths_;
    const auto found = widths.find(key);
    if (found != widths.end()) {
        found->second.age = age;
        return found->second.width * scale;
    }

    const float width = uncached(text, text_base_size);
    try {
        widths.emplace(key, Entry{width, age});
    } catch (const std::bad_alloc&) {
        // Measurement still succeeds when there is no memory for a cache entry.
    }
    return width * scale;
}

float hud_text_width(std::string_view text, float size) noexcept {
    return HudTextWidthCache::measure(text, size, false, [](std::string_view bytes, float points) noexcept {
        bytes = until_nul(bytes);
        if (bytes.empty()) return 0.0f;

        float width = 0.0f;
        while (!bytes.empty()) {
            const auto glyph = read_glyph(bytes);
            width += advance(glyph.index, glyph);
        }
        return (requested_size(points) / text_base_size) * (width > 0.0f ? width - glyph_spacing : width);
    });
}

float hud_text_line_height(float size) noexcept {
    return requested_size(size) * text_line_height / text_base_size;
}

const HudIconMetric& hud_icon_metric(uint8_t glyph) noexcept {
    for (const auto& metric : icon_metrics) {
        if (metric.glyph == glyph) {
            return metric;
        }
    }
    static constexpr HudIconMetric blank{' ', 0, 0, 0, 0, 0, 0, 0};
    return blank;
}

HudIconBounds hud_icon_bounds(uint8_t glyph, float size) noexcept {
    const auto& metric = hud_icon_metric(glyph);
    if (metric.width == 0) {
        return {};
    }
    const float scale = requested_size(size) / icon_base_size;
    return {metric.horizontal_offset * scale, (metric.vertical_offset - 2.0f * icon_top_padding) * scale,
            metric.width * scale, metric.height * scale};
}

float hud_icon_width(uint8_t glyph, float size) noexcept {
    if (glyph == ' ') return 0.0f;
    return (requested_size(size) / icon_base_size) * static_cast<float>(hud_icon_metric(glyph).advance);
}

uint8_t hud_icon_glyph(uint8_t glyph) noexcept {
    return hud_icon_metric(glyph).glyph;
}

HudTextRun::HudTextRun(std::string_view text, float size) noexcept
    : text_(until_nul(text)), scale_(requested_size(size) / text_base_size) {}

bool HudTextRun::next(uint8_t& glyph, float& x) noexcept {
    if (text_.empty()) return false;

    const auto current = read_glyph(text_);
    glyph = text_advances[current.index] ? current.index : missing_glyph;
    x = pen_ * scale_;
    // The measurement callback keeps the zero advance for the raw section sign.
    pen_ += advance(glyph, current);
    return true;
}

HudBatchTextRun::HudBatchTextRun(std::string_view text, float size, std::size_t& remaining) noexcept
    : scale_(size / text_base_size) {
    text = until_nul(text);
    if (text.size() <= remaining) {
        text_ = text;
        remaining -= text.size();
    }
}

bool HudBatchTextRun::next(uint8_t& byte, float& x) noexcept {
    if (text_.empty()) return false;

    byte = static_cast<uint8_t>(text_.front());
    text_.remove_prefix(1);
    const auto following = static_cast<uint8_t>(text_.empty() ? 0 : text_.front());
    x = pen_ * scale_;
    pen_ += advance(byte, {byte, following});
    return true;
}

bool hud_batch_glyph_visible(uint8_t byte) noexcept {
    return byte != ' ' && text_advances[byte] != 0;
}

HudPanelTextRun::HudPanelTextRun(std::string_view text, uint32_t argb, std::size_t* remaining) noexcept
    : text_(until_nul(text)), remaining_(remaining) {
    const auto channel = [argb](unsigned shift) { return static_cast<float>((argb >> shift) & 0xffu) / 255.0f; };
    initial_color_ = color_ = {channel(16), channel(8), channel(0), channel(24)};
    if (remaining_ && text_.size() > *remaining_) {
        text_ = {};
    }
}

bool HudPanelTextRun::next_glyph(uint8_t& glyph, uint8_t& following) noexcept {
    while (!text_.empty()) {
        TextGlyph current{};
        if (remaining_) {
            current.index = static_cast<uint8_t>(text_.front());
            text_.remove_prefix(1);
            current.next_byte = text_.empty() ? 0 : static_cast<uint8_t>(text_.front());
        } else {
            current = read_glyph(text_);
        }

        if (!escaped_ && current.index == '\\') {
            escaped_ = true;
            continue;
        }
        if (!escaped_ && current.index == '&') {
            const auto code = chat_codes.find(static_cast<char>(current.next_byte));
            if (code != std::string_view::npos) {
                if (code == panel_colors.size()) {
                    color_ = initial_color_;
                } else {
                    const auto& rgb = panel_colors[code];
                    color_ = {rgb[0], rgb[1], rgb[2], 1.0f};
                }
                text_.remove_prefix(1);
                continue;
            }
        }

        escaped_ = false;
        glyph = current.index;
        following = current.next_byte;
        return true;
    }
    return false;
}

bool HudPanelTextRun::next(uint8_t& glyph, float& pen, std::array<float, 4>& rgba) noexcept {
    TextGlyph current{};
    if (!next_glyph(current.index, current.next_byte)) {
        return false;
    }
    glyph = remaining_ || text_advances[current.index] ? current.index : missing_glyph;
    pen = pen_;
    rgba = color_;
    pen_ += advance(glyph, current);
    if (remaining_) {
        --*remaining_;
    }
    return true;
}

float hud_panel_text_width(std::string_view text, float size) noexcept {
    return HudTextWidthCache::measure(text, size, true, [](std::string_view bytes, float points) noexcept {
        HudPanelTextRun run(bytes, 0);
        float pen = 0.0f;
        TextGlyph current{};
        while (run.next_glyph(current.index, current.next_byte)) {
            pen += advance(current.index, current);
        }
        return (pen > 0.0f ? pen - glyph_spacing : pen) * (requested_size(points) / text_base_size);
    });
}

HudFormattedTextRun::HudFormattedTextRun(std::string_view text, float size,
                                         const std::array<float, 3>& color, HudTextColorCodes color_codes) noexcept
    : text_(until_nul(text)), color_(color), scale_(requested_size(size) / text_base_size), color_codes_(color_codes) {}

bool HudFormattedTextRun::next(uint8_t& glyph, float& x, std::array<float, 3>& color) noexcept {
    while (!text_.empty()) {
        const auto current = read_glyph(text_);
        if (current.index == 0xa7) {
            palette_code_ = true;
        } else if (palette_code_) {
            palette_code_ = false;
            const auto index = chat_codes.find(static_cast<char>(current.index));
            if (index != std::string_view::npos) {
                color_ = chat_colors[index];
                has_color_override_ = true;
            }
        } else if (color_codes_ == HudTextColorCodes::section_and_rgb && current.index == '{') {
            rgb_code_ = true;
            if (hex_) {
                hex_->clear();
            } else {
                hex_.emplace();
            }
        } else if (rgb_code_) {
            if (current.index == '}') {
                rgb_code_ = false;
                if (!hex_) {
                    continue;
                }
                const auto rgb = static_cast<std::uint32_t>(std::strtol(hex_->c_str(), nullptr, 16));
                color_ = {static_cast<float>((rgb >> 16) & 0xffu) / 255.f,
                          static_cast<float>((rgb >> 8) & 0xffu) / 255.f,
                          static_cast<float>(rgb & 0xffu) / 255.f};
                has_color_override_ = true;
            } else if (hex_) {
                try {
                    hex_->push_back(static_cast<char>(current.index));
                } catch (const std::bad_alloc&) {
                    hex_.reset();
                } catch (const std::length_error&) {
                    hex_.reset();
                }
            }
        } else {
            glyph = current.index;
            x = pen_ * scale_;
            color = color_;
            pen_ += advance(glyph, current);
            return true;
        }
    }
    return false;
}

float HudFormattedTextRun::width() const noexcept {
    return (pen_ > 0.f ? pen_ - glyph_spacing : pen_) * scale_;
}

float hud_formatted_text_width(std::string_view text, float size) noexcept {
    return HudTextWidthCache::measure(text, size, true, [](std::string_view bytes, float points) noexcept {
        HudFormattedTextRun run(bytes, points, {});
        std::array<float, 3> color{};
        uint8_t glyph = 0;
        float x = 0.f;
        while (run.next(glyph, x, color)) {
        }
        return run.width();
    });
}

}
