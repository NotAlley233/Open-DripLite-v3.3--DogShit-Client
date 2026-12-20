#pragma once

#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace opendrip::injector {

struct Target {
    DWORD pid = 0;
    std::wstring executable;
    std::wstring title;
};

enum class Stage { loading, waiting, ready, failed };
using Progress = std::function<void(Stage, const std::wstring&)>;

struct Options {
    DWORD pid = 0;
    std::filesystem::path dll;
    bool wait = false;
    bool open = false;
};

struct Result {
    bool loaded = false;
    bool ready = false;
    int version = -1;
    std::wstring error;
};

std::filesystem::path directory();
std::wstring windows_error(DWORD code);
std::wstring quote(const std::wstring& value);
std::string utf8(const std::wstring& value);
std::vector<Target> targets(bool game_windows_only);
Result run(const Options& options, const std::atomic<bool>& cancelled, const Progress& progress);
bool open_controls(DWORD pid, std::wstring& error);
int console(Options options);

}
