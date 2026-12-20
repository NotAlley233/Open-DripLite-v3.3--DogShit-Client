#include "chat_panel_wrap.hpp"
#include "../shared/legacy_crt_ctype.hpp"

#include <algorithm>
#include <utility>

namespace opendrip {

namespace {

constexpr std::string_view whitespace = " \t\n\r\f\v";

std::size_t next_character(std::string_view text, std::size_t start) {
    std::size_t end = start + 1;
    while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0U) == 0x80U) {
        ++end;
    }
    return end;
}

constexpr std::size_t probe_buffer_size = 257;

std::size_t native_prefix(std::string_view word, float limit, std::size_t probe_bytes,
                          const HudPanelMeasure& measure) {
    // The native call uses the body size as a byte count and the candidate
    // byte index as a font size. The secure copy clears a non-fitting prefix.
    auto text = word.substr(0, probe_bytes);
    if (text.size() == probe_buffer_size) {
        text = {};
    }
    std::size_t candidate = 1;
    for (; candidate < word.size(); ++candidate) {
        if (!(measure(text, static_cast<float>(candidate)) <= limit)) {
            break;
        }
    }
    return candidate - 1;
}

std::size_t progress_prefix(std::string_view word, float limit, float body_size, const HudPanelMeasure& measure) {
    auto size = next_character(word, 0);
    for (auto end = size; end < word.size();) {
        end = next_character(word, end);
        if (measure(word.substr(0, end), body_size) > limit) {
            break;
        }
        size = end;
    }
    return size;
}

}

std::vector<HudPanelBodyLine> wrap_hud_panel_body(std::string_view body, float first_line_width,
                                                 float continuation_width, float body_size,
                                                 const HudPanelMeasure& measure) {
    body = body.substr(0, body.find('\0'));
    std::vector<HudPanelBodyLine> lines;
    HudPanelBodyLine line;
    const auto probe_bytes = body_size > 0.0f
        ? static_cast<std::size_t>(std::min(body_size, static_cast<float>(probe_buffer_size))) : 0;
    const auto limit = [&] { return lines.empty() ? first_line_width : continuation_width; };
    const auto finish_line = [&] {
        lines.push_back(std::move(line));
        line = {};
    };
    static const auto classify = legacy_crt_ctype("isspace");
    const auto is_space = [](char byte) {
        // The native history scanner sign-extends each byte for the legacy CRT.
        return classify ? classify(static_cast<signed char>(byte)) != 0 :
            whitespace.find(byte) != std::string_view::npos;
    };

    while (!body.empty()) {
        const auto start = std::find_if_not(body.begin(), body.end(), is_space);
        body.remove_prefix(static_cast<std::size_t>(start - body.begin()));
        if (body.empty()) {
            break;
        }
        const auto end = std::find_if(body.begin(), body.end(), is_space);
        const auto length = static_cast<std::size_t>(end - body.begin());
        auto word = body.substr(0, length);
        body.remove_prefix(word.size());

        float width = measure(word, body_size);
        auto word_limit = limit();
        // The fit test precedes measurement of the separator.
        if (!line.text.empty() && line.width + width > word_limit) {
            finish_line();
        }
        // Even after finishing a line, the native split keeps this word's limit.
        while (width > word_limit) {
            auto count = native_prefix(word, word_limit, probe_bytes, measure);
            if (!count && word_limit < continuation_width) {
                if (lines.empty()) {
                    finish_line();
                }
                word_limit = continuation_width;
                continue;
            }
            if (!count) {
                count = progress_prefix(word, word_limit, body_size, measure);
            }
            const auto prefix = word.substr(0, count);
            lines.push_back({std::string(prefix), measure(prefix, body_size)});
            word.remove_prefix(count);
            if (word.empty()) {
                break;
            }
            width = measure(word, body_size);
        }
        if (word.empty()) {
            continue;
        }
        if (!line.text.empty()) {
            line.text.push_back(' ');
            line.width += measure(" ", body_size);
        }
        line.text.append(word);
        line.width += width;
    }
    if (!line.text.empty()) {
        finish_line();
    }
    return lines;
}

}
