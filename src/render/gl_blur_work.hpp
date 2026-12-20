#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace opendrip {

enum class BlurFramebuffer { frame, standalone };

enum class SharedTarget : std::size_t {
    hud_combined, hud_rows, hud_blur_source, hud_elements, hud_foreground, hud_scene_source,
    deferred_soft, deferred_sharp, model_effect, model_outline, blur_work, slot_b0, slot_c0,
    model_copy, trail, hud_mask, slot_100, world_source, hud_scene_effect, hud_blur, count,
};

struct GlRenderTarget {
    std::uint32_t framebuffer = 0;
    std::uint32_t texture = 0;
    std::uint32_t auxiliary = 0;
    int width = 0;
    int height = 0;
};

enum class SharedTargetAccess { failed, reused, rebuilt };

struct GlClearColorCache {
    void* context;
    bool (*read)(void* context, std::array<float, 4>& color);
    bool (*write)(void* context, const std::array<float, 4>& color);
};

class GlTargetClear {
public:
    enum class UncachedValues { restore, retain };

    explicit GlTargetClear(const GlClearColorCache* cache);
    ~GlTargetClear();

    GlTargetClear(const GlTargetClear&) = delete;
    GlTargetClear& operator=(const GlTargetClear&) = delete;

    void clear(std::uint32_t auxiliary_format) noexcept;
    void publish(UncachedValues uncached = UncachedValues::restore);
    void retain_depth() noexcept;

private:
    friend class GlBlurWork;
    struct State {
        std::optional<std::array<float, 4>> cached_color;
        std::optional<std::array<float, 4>> incoming_color;
        std::optional<double> incoming_depth;
    };
    struct Checkpoint {
        State state;
        std::array<float, 4> color;
        double depth;
    };
    Checkpoint checkpoint() const noexcept;
    void restore(const Checkpoint& checkpoint) noexcept;

    const GlClearColorCache cache_;
    State state_;
};

class GlBlurWork;

// Carries the world dispatcher state through the terminal clear.
class WorldRenderScope {
public:
    WorldRenderScope(GlBlurWork& work, const std::array<int, 2>& physical_size,
                     std::optional<std::uint32_t> main_framebuffer = std::nullopt,
                     const GlClearColorCache* clear_color_cache = nullptr);
    ~WorldRenderScope();

    WorldRenderScope(const WorldRenderScope&) = delete;
    WorldRenderScope& operator=(const WorldRenderScope&) = delete;

    void set_viewport(const std::array<float, 4>& bounds) noexcept;
    const std::array<float, 4>& cached_viewport() const noexcept { return cached_; }

    bool tracks_framebuffer() const noexcept { return bind_framebuffer_ != nullptr; }
    void set_framebuffer(std::uint32_t name) noexcept;
    void restore_main_framebuffer(bool force = false) noexcept;
    void clear_target(std::uint32_t auxiliary_format) noexcept;
    void publish_clear_values();

private:
    friend class GlBlurWork;
    void set_live_viewport(const std::array<float, 4>& bounds) const noexcept;
    void bind_framebuffer(std::uint32_t name) noexcept;
    void replace_framebuffer(std::uint32_t old_name, std::uint32_t new_name) noexcept;

    GlBlurWork& work_;
    WorldRenderScope* previous_;
    void (*indexed_viewport_)(std::uint32_t, float, float, float, float);
    void (*bind_framebuffer_)(std::uint32_t, std::uint32_t) = nullptr;
    std::array<float, 4> original_{};
    std::array<float, 4> cached_{};
    std::array<std::int32_t, 2> original_framebuffers_{};
    std::uint32_t main_framebuffer_ = 0;
    std::uint32_t cached_framebuffer_ = 0;
    bool framebuffer_changed_ = false;
    GlTargetClear target_clear_;
};

// Owns GL names for one context. The caller protects its framebuffer,
// viewport and current texture-unit state while using the work targets.
class GlBlurWork {
public:
    GlBlurWork();
    ~GlBlurWork();
    GlBlurWork(GlBlurWork&&) noexcept;
    GlBlurWork& operator=(GlBlurWork&&) noexcept;

    SharedTargetAccess access_shared_targets(const std::array<int, 2>& physical_size,
                                            GlTargetClear* window_clear = nullptr) noexcept;
    // A successful access provides GL names until the group is rebuilt or stopped.
    const GlRenderTarget& shared_target(SharedTarget slot) const noexcept;
    WorldRenderScope* world_render() const noexcept { return world_render_; }
    bool matches_frame(int width, int height) const;
    bool prepare_frame(int width, int height);
    bool prepare_filter(int width, int height, BlurFramebuffer target);
    std::array<int, 2> filter_size() const;
    void bind(BlurFramebuffer target) const;
    std::uint32_t attach(std::size_t index) const;
    bool complete() const;
    bool stop();

private:
    friend class WorldRenderScope;
    struct State;
    bool ensure_current();
    std::unique_ptr<State> state_;
    WorldRenderScope* world_render_ = nullptr;
};

}
