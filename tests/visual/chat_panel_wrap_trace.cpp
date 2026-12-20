#include "modules/visual/chat_panel_wrap.hpp"
#include "modules/visual/hud_font_metrics.hpp"

#include <windows.h>

#include <clocale>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>

namespace {

float measure(std::string_view text) {
    float width = 0;
    for (const unsigned char byte : text) {
        switch (byte) {
            case ' ': width += 0.1f; break;
            case 'W': width += 3.25f; break;
            case 'i': width += 0.75f; break;
            default:
                if ((byte & 0xc0U) != 0x80U) {
                    width += 2.5f;
                }
                break;
        }
    }
    return width;
}

std::string decode(std::string_view hex) {
    std::string body;
    for (std::size_t offset = 0; offset + 1 < hex.size(); offset += 2) {
        body.push_back(static_cast<char>(std::stoul(std::string(hex.substr(offset, 2)), nullptr, 16)));
    }
    return body;
}

void print_hex(std::string_view text) {
    if (text.empty()) {
        std::cout << '-';
        return;
    }
    for (const unsigned char byte : text) {
        std::cout << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(byte);
    }
    std::cout << std::dec;
}

bool set_test_locale(const char* locale) {
    const auto library = LoadLibraryExW(L"msvcrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) {
        return false;
    }
    const auto address = GetProcAddress(library, "setlocale");
    const auto set_locale = reinterpret_cast<decltype(&std::setlocale)>(reinterpret_cast<void*>(address));
    return set_locale && set_locale(LC_CTYPE, locale);
}

}

int main(int argc, char** argv) {
    bool use_hud_font = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--hud-font") {
            use_hud_font = true;
        } else if (option != "--msvcrt-locale" || ++i == argc || !set_test_locale(argv[i])) {
            std::cerr << "Invalid trace option or unavailable Windows CRT locale\n";
            return 1;
        }
    }
    opendrip::HudTextWidthCache widths;
    const opendrip::HudTextWidthCache::Scope cache(widths);
    float first_width, continuation_width, body_size;
    std::string hex;
    while (std::cin >> first_width >> continuation_width >> body_size >> hex) {
        const auto scaled_measure = [body_size, use_hud_font](std::string_view text, float size) {
            return use_hud_font ? opendrip::hud_panel_text_width(text, size) : measure(text) * (size / body_size);
        };
        const auto lines = opendrip::wrap_hud_panel_body(decode(hex), first_width, continuation_width, body_size,
                                                        scaled_measure);
        std::cout << lines.size();
        for (const auto& line : lines) {
            uint32_t bits;
            std::memcpy(&bits, &line.width, sizeof(bits));
            std::cout << ' ' << bits << ' ';
            print_hex(line.text);
        }
        std::cout << '\n';
    }
}
