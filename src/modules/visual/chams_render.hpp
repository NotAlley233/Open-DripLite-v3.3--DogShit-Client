#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <unordered_map>

namespace opendrip {

using Module14Rgb = std::array<float, 3>;

struct Module14Record {
    std::array<float, 3> translation{};
    bool primary_color = false;
    bool roster_match = false;
    bool teammate = false;
    bool associated = false;
};

struct Module14RenderOptions {
    bool polygon_offset = false;
    bool tint = false;
    bool tint_roster = false;
    bool tint_teammates = false;
    Module14Rgb primary{};
    Module14Rgb secondary{};
    Module14Rgb roster{};
    Module14Rgb teammate{};
    Module14Rgb associated{};
};

struct Module14RenderHost {
    void* context;
    void (*capability)(void*, uint32_t capability, bool enabled);
    void (*offset)(void*, float factor, float units);
    void (*color)(void*, const Module14Rgb& rgb);
    void (*white)(void*);
};

class Module14Render {
public:
    void remember(const Module14Record& record);
    void translate(float x, float y, float z);
    void scale(float x, float y, float z, const Module14RenderOptions& options, const Module14RenderHost& host);
    // A fog enable requests candidate collection while there are no cached records.
    bool enable(uint32_t capability, const Module14RenderHost& host);
    void disable(uint32_t capability, int version, const Module14RenderOptions& options, const Module14RenderHost& host);
    void reapply_tint(const Module14RenderOptions& options, const Module14RenderHost& host) const;
    void reset_frame() noexcept;
    void deactivate(const Module14RenderHost& host);
    bool has_applied_effect() const noexcept { return applied_offset_ || applied_tint_; }

private:
    void finish_model(const Module14RenderHost& host);

    std::unordered_map<uint64_t, Module14Record> records_;
    std::optional<Module14Record> current_;
    Module14Rgb current_rgb_{};
    bool applied_offset_ = false;
    bool applied_tint_ = false;
    bool blend_marker_ = false;
};

}
