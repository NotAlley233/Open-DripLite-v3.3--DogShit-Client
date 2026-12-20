#include "injector.hpp"

#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string_view>
#include <thread>

namespace opendrip::injector {
namespace {

constexpr WORD muted = FOREGROUND_INTENSITY;
constexpr WORD normal = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;
constexpr WORD accent = FOREGROUND_RED | FOREGROUND_INTENSITY;
constexpr WORD success = FOREGROUND_GREEN | FOREGROUND_INTENSITY;

class Screen {
public:
    Screen() : input_(GetStdHandle(STD_INPUT_HANDLE)), output_(GetStdHandle(STD_OUTPUT_HANDLE)) {
        available_ = GetConsoleMode(input_, &mode_) && GetConsoleCursorInfo(output_, &cursor_);
        if (!available_) return;
        SetConsoleTitleW(L"DripLite | Injector");
        SetConsoleMode(input_, (mode_ | ENABLE_EXTENDED_FLAGS | ENABLE_WINDOW_INPUT) &
            ~(ENABLE_QUICK_EDIT_MODE | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT));
        CONSOLE_CURSOR_INFO hidden{cursor_.dwSize, FALSE};
        SetConsoleCursorInfo(output_, &hidden);
        update();
    }
    ~Screen() {
        if (!available_) return;
        SetConsoleMode(input_, mode_);
        SetConsoleCursorInfo(output_, &cursor_);
        SetConsoleTextAttribute(output_, normal);
    }
    bool available() const { return available_; }
    int width() const { return width_; }
    int height() const { return height_; }
    bool update() {
        CONSOLE_SCREEN_BUFFER_INFO info{};
        if (!GetConsoleScreenBufferInfo(output_, &info)) return false;
        const int width = info.srWindow.Right - info.srWindow.Left + 1;
        const int height = info.srWindow.Bottom - info.srWindow.Top + 1;
        const bool changed = width != width_ || height != height_ ||
            info.srWindow.Left != origin_.X || info.srWindow.Top != origin_.Y;
        width_ = width;
        height_ = height;
        origin_ = {info.srWindow.Left, info.srWindow.Top};
        return changed;
    }
    void clear() const {
        for (int y = 0; y < height_; ++y) {
            DWORD written = 0;
            const COORD at{origin_.X, static_cast<SHORT>(origin_.Y + y)};
            FillConsoleOutputCharacterW(output_, L' ', static_cast<DWORD>(width_), at, &written);
            FillConsoleOutputAttribute(output_, normal, static_cast<DWORD>(width_), at, &written);
        }
    }
    void line(const std::wstring& value, int row, WORD color = normal) const {
        if (row < 0 || row >= height_) return;
        const auto clipped = value.substr(0, static_cast<size_t>(std::max(0, width_ - 4)));
        const COORD at{static_cast<SHORT>(origin_.X + (width_ - static_cast<int>(clipped.size())) / 2),
                       static_cast<SHORT>(origin_.Y + row)};
        SetConsoleCursorPosition(output_, at);
        SetConsoleTextAttribute(output_, color);
        DWORD written = 0;
        WriteConsoleW(output_, clipped.data(), static_cast<DWORD>(clipped.size()), &written, nullptr);
    }
    void message(const std::wstring& value, int first, int rows, WORD color) const {
        auto remaining = value;
        const auto width = static_cast<size_t>(std::max(1, width_ - 6));
        for (int row = 0; row < rows && !remaining.empty(); ++row) {
            auto count = std::min(width, remaining.size());
            if (count < remaining.size()) {
                const auto space = remaining.rfind(L' ', count);
                if (space != std::wstring::npos && space > width / 2) count = space;
            }
            line(remaining.substr(0, count), first + row, color);
            remaining.erase(0, count);
            while (!remaining.empty() && remaining.front() == L' ') remaining.erase(0, 1);
        }
    }
    void progress(int value, bool failed) const {
        const int length = std::max(4, width_ * 3 / 4);
        const int filled = length * value / 100;
        const COORD at{static_cast<SHORT>(origin_.X + (width_ - length) / 2),
                       static_cast<SHORT>(origin_.Y + std::max(0, height_ - 5))};
        DWORD written = 0;
        FillConsoleOutputAttribute(output_, failed ? BACKGROUND_RED : BACKGROUND_GREEN,
                                   static_cast<DWORD>(filled), at, &written);
        auto rest = at;
        rest.X += static_cast<SHORT>(filled);
        FillConsoleOutputAttribute(output_, BACKGROUND_RED | BACKGROUND_GREEN | BACKGROUND_BLUE,
                                   static_cast<DWORD>(length - filled), rest, &written);
    }
    std::vector<KEY_EVENT_RECORD> keys() const {
        std::vector<KEY_EVENT_RECORD> result;
        DWORD pending = 0;
        GetNumberOfConsoleInputEvents(input_, &pending);
        while (pending--) {
            INPUT_RECORD input{};
            DWORD count = 0;
            if (!ReadConsoleInputW(input_, &input, 1, &count) || !count) break;
            if (input.EventType == KEY_EVENT && input.Event.KeyEvent.bKeyDown) result.push_back(input.Event.KeyEvent);
        }
        return result;
    }
private:
    HANDLE input_, output_;
    DWORD mode_ = 0;
    CONSOLE_CURSOR_INFO cursor_{};
    COORD origin_{};
    int width_ = 80, height_ = 30;
    bool available_ = false;
};

void frame(const Screen& screen, const std::wstring& message, int percent,
           const std::vector<std::wstring>& details, bool failed, bool finished) {
    screen.clear();
    if (screen.height() < 18 || screen.width() < 48) {
        screen.line(L"DripLite | Injector", 0, accent);
        screen.message(message, 2, std::max(1, screen.height() - 5), failed ? accent : normal);
        screen.line(L"Enlarge this window | Q close | L logs", screen.height() - 1, muted);
        return;
    }
    const wchar_t* logo[] = {
        LR"( ____  ____  ___ ____  _     ___ _____ _____ )",
        LR"(|  _ \|  _ \|_ _|  _ \| |   |_ _|_   _| ____|)",
        LR"(| | | | |_) || || |_) | |    | |  | | |  _|  )",
        LR"(| |_| |  _ < | ||  __/| |___ | |  | | | |___ )",
        LR"(|____/|_| \_\___|_|   |_____|___| |_| |_____|)"
    };
    size_t longest = 0;
    for (const auto* row : logo) longest = std::max(longest, std::wstring_view(row).size());
    const int top = screen.height() >= 30 ? 2 : 0;
    for (int row = 0; row < 5; ++row) {
        std::wstring text(logo[row]);
        text.resize(longest, L' ');
        screen.line(text, top + row, accent);
    }
    screen.line(L"MINECRAFT 1.8.9 / 1.21.4  |  WINDOWS x64", top + 6, muted);
    int row = top + 8;
    for (const auto& detail : details) {
        if (row >= screen.height() - 10) break;
        screen.line(detail, row++);
    }
    screen.message(message, screen.height() - 9, 3, failed ? accent : finished ? success : normal);
    screen.progress(percent, failed);
    screen.line(finished ? L"ENTER close  /  W WebUI  /  L logs" : failed ?
        L"ENTER close  /  L logs" : L"Q stop watching  /  L logs", screen.height() - 2, muted);
}

struct Job {
    std::mutex mutex;
    Stage stage = Stage::loading;
    std::wstring message = L"Preparing injection...";
    Result result;
    bool done = false;
};

}

int console(Options options) {
    Screen screen;
    if (!screen.available()) {
        std::fputs("Interactive mode needs a Windows console. Use --list or --pid <PID>.\n", stderr);
        return 1;
    }
    wchar_t temporary[32768]{};
    const auto length = GetTempPathW(static_cast<DWORD>(std::size(temporary)), temporary);
    std::error_code error;
    const auto folder = length && length < std::size(temporary)
        ? std::filesystem::path(temporary) / L"OpenDrip" / L"injector" : directory() / L"logs";
    std::filesystem::create_directories(folder, error);
    const auto path = folder / (std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L".log");
    std::ofstream log(path, std::ios::binary);
    if (!log) {
        frame(screen, L"Cannot create the injector log. Check write access to " + folder.wstring(),
              0, {}, true, false);
        while (screen.keys().empty()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        return 1;
    }
    log << "DripLite injector\nDLL " << utf8(options.dll.wstring()) << '\n' << std::flush;
    const auto open_log = [&] {
        ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };
    Target selected{options.pid, {}, L"Explicit target PID " + std::to_wstring(options.pid)};
    std::vector<Target> found;
    size_t highlight = 0;
    std::wstring number;
    ULONGLONG next_scan = 0;
    bool redraw = true;
    while (!selected.pid) {
        if (GetTickCount64() >= next_scan) {
            const auto highlighted_pid = found.empty() ? 0 : found[highlight].pid;
            auto next = targets(true);
            const bool changed = found.size() != next.size() ||
                !std::equal(found.begin(), found.end(), next.begin(), [](const Target& a, const Target& b) {
                    return a.pid == b.pid;
                });
            if (changed) number.clear();
            found = std::move(next);
            const auto highlighted = std::find_if(found.begin(), found.end(), [highlighted_pid](const Target& target) {
                return target.pid == highlighted_pid;
            });
            highlight = highlighted == found.end() ? 0 : static_cast<size_t>(highlighted - found.begin());
            next_scan = GetTickCount64() + 1000;
            redraw = true;
            if (found.size() == 1 && number.empty()) { selected = found.front(); break; }
        }
        if (screen.update()) redraw = true;
        if (redraw) {
            std::vector<std::wstring> rows;
            const auto visible = static_cast<size_t>(std::max(1, screen.height() - 21));
            const auto first = highlight >= visible ? highlight - visible + 1 : 0;
            for (size_t index = first; index < found.size() && index < first + visible; ++index) {
                rows.push_back((index == highlight ? L"> " : L"  ") + std::to_wstring(index + 1) +
                    L" | PID " + std::to_wstring(found[index].pid) + L" | " + found[index].title);
            }
            if (found.empty()) rows.push_back(L"Start Minecraft and leave its window open.");
            frame(screen, found.empty() ? L"Waiting for Minecraft..." :
                  L"Select a game with UP / DOWN and ENTER, or type its number: " + number,
                  0, rows, false, false);
            redraw = false;
        }
        for (const auto& key : screen.keys()) {
            if (key.wVirtualKeyCode == 'Q' || key.wVirtualKeyCode == VK_ESCAPE) return 0;
            if (key.wVirtualKeyCode == 'L') open_log();
            if (key.wVirtualKeyCode == VK_UP && highlight > 0) --highlight;
            if (key.wVirtualKeyCode == VK_DOWN && highlight + 1 < found.size()) ++highlight;
            if (key.wVirtualKeyCode == VK_BACK && !number.empty()) number.pop_back();
            if (key.uChar.UnicodeChar >= L'0' && key.uChar.UnicodeChar <= L'9' && number.size() < 8) {
                number.push_back(key.uChar.UnicodeChar);
            }
            if (key.wVirtualKeyCode == VK_RETURN && !found.empty()) {
                if (number.empty()) selected = found[highlight];
                else {
                    const auto index = std::stoul(number);
                    if (index > 0 && index <= found.size()) selected = found[index - 1];
                    number.clear();
                }
            }
            redraw = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    options.pid = selected.pid;
    log << "Target PID " << selected.pid << " | " << utf8(selected.title) << '\n' << std::flush;
    Job job;
    std::atomic<bool> cancelled{false};
    std::thread worker([&] {
        const auto progress = [&](Stage stage, const std::wstring& message) {
            const std::lock_guard lock(job.mutex);
            job.stage = stage;
            job.message = message;
            log << GetTickCount64() << " " << static_cast<int>(stage) << " " << utf8(message) << '\n' << std::flush;
        };
        Result result;
        try {
            result = run(options, cancelled, progress);
        } catch (const std::exception& failure) {
            const std::string text(failure.what());
            result.error.assign(text.begin(), text.end());
            progress(Stage::failed, result.error);
        }
        const std::lock_guard lock(job.mutex);
        job.result = std::move(result);
        job.done = true;
    });
    bool closing = false;
    int exit = 0;
    std::wstring previous;
    bool previously_done = false;
    while (!closing) {
        const bool resized = screen.update();
        bool done;
        Result result;
        Stage stage;
        std::wstring message;
        {
            const std::lock_guard lock(job.mutex);
            done = job.done;
            result = job.result;
            stage = job.stage;
            message = job.message;
        }
        if (resized || message != previous || done != previously_done) {
            const int percent = stage == Stage::ready ? 100 : stage == Stage::waiting ? 70 : 30;
            frame(screen, message, percent,
                  {selected.title, L"Game PID " + std::to_wstring(selected.pid)},
                  stage == Stage::failed, done && result.ready);
            previous = message;
            previously_done = done;
        }
        for (const auto& key : screen.keys()) {
            if (key.wVirtualKeyCode == 'L') open_log();
            if (key.wVirtualKeyCode == 'W' && done && result.ready) {
                std::wstring launch_error;
                if (!open_controls(selected.pid, launch_error)) {
                    const std::lock_guard lock(job.mutex);
                    job.message = launch_error;
                    log << utf8(launch_error) << '\n' << std::flush;
                }
            }
            if (key.wVirtualKeyCode == 'Q' || key.wVirtualKeyCode == VK_ESCAPE ||
                (done && key.wVirtualKeyCode == VK_RETURN)) {
                closing = true;
                cancelled = true;
                exit = done && !result.error.empty() ? 1 : 0;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    worker.join();
    return exit;
}

}
