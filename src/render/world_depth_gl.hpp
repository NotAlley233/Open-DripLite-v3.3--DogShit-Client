#pragma once

#include "world_texture_state.hpp"

#include <optional>

namespace opendrip {

struct WorldDepthState {
    bool test;
    int function;
    bool write;
};

struct WorldBlendState {
    bool enabled;
    int source = -1;
    int destination = -1;
};

struct WorldAlphaState {
    bool enabled;
    int function;
    float reference;
};

class WorldRasterScope {
public:
    WorldRasterScope(std::optional<WorldDepthState> depth, std::optional<bool> cull,
                     std::optional<bool> blend_enabled = std::nullopt,
                     std::optional<bool> lighting = std::nullopt,
                     std::optional<WorldAlphaState> alpha = std::nullopt) noexcept;
    ~WorldRasterScope();

    WorldRasterScope(const WorldRasterScope&) = delete;
    WorldRasterScope& operator=(const WorldRasterScope&) = delete;

    static WorldRasterScope* current() noexcept;
    const std::optional<WorldDepthState>& depth() const noexcept { return depth_; }
    const std::optional<WorldBlendState>& blend() const noexcept { return blend_; }
    const std::optional<bool>& cull() const noexcept { return cull_; }
    const std::optional<bool>& lighting() const noexcept { return lighting_; }
    const std::optional<WorldAlphaState>& alpha() const noexcept { return alpha_; }
    const std::optional<WorldTextureState>& textures() const noexcept { return textures_; }
    void track_legacy_line_smooth() noexcept { track_line_smooth_ = true; }
    using ActiveTexture = void (*)(unsigned int);
    void begin_textures(WorldTextureState state, bool fixed_pipeline, ActiveTexture select = nullptr) noexcept;
    void select_texture_unit(unsigned int unit) noexcept;
    void set_texture_enabled(bool enabled) noexcept;
    int source_texture() const noexcept { return source_texture_; }
    void bind_source_texture(int name) noexcept;
    void restore_source_texture() noexcept;
    void finish_textures() noexcept;
    void leave_texture_unit_selected() noexcept { active_texture_ = nullptr; }

private:
    friend class WorldDepthRestore;
    friend class WorldCullRestore;
    friend void set_world_depth_test(bool enabled);
    friend void set_world_depth_write(bool enabled);
    friend void set_world_depth_function(int function);
    friend void set_world_cull_test(bool enabled);
    friend void set_world_blend_enabled(bool enabled);
    friend void set_world_blend_function(int source, int destination);
    friend void set_world_lighting(bool enabled);
    friend void set_world_alpha_test(bool enabled);
    friend void set_world_alpha_function(int function, float reference);
    friend void set_world_line_smooth(bool enabled);

    void apply_source_texture(int name) noexcept;

    WorldRasterScope* const previous_;
    void* const context_;
    std::optional<WorldDepthState> depth_;
    std::optional<bool> cull_;
    std::optional<WorldBlendState> blend_;
    std::optional<bool> lighting_;
    std::optional<WorldAlphaState> alpha_;
    std::optional<bool> line_smooth_;
    std::optional<WorldTextureState> textures_;
    ActiveTexture active_texture_ = nullptr;
    unsigned int original_texture_selector_ = 0;
    int texture_enabled_baseline_ = 0;
    int source_texture_ = -1;
    int previous_source_texture_ = -1;
    bool fixed_texture_ = false;
    bool track_line_smooth_ = false;
};

class WorldDepthRestore {
public:
    WorldDepthRestore();
    ~WorldDepthRestore();

    WorldDepthRestore(const WorldDepthRestore&) = delete;
    WorldDepthRestore& operator=(const WorldDepthRestore&) = delete;
    void keep_current_state() noexcept { restore_ = false; }

private:
    const bool test_enabled_;
    int function_ = 0;
    bool write_enabled_ = false;
    bool restore_ = true;
    WorldRasterScope* const scope_;
    const std::optional<WorldDepthState> cached_depth_;
};

class WorldCullRestore {
public:
    WorldCullRestore();
    ~WorldCullRestore();

    WorldCullRestore(const WorldCullRestore&) = delete;
    WorldCullRestore& operator=(const WorldCullRestore&) = delete;
    void keep_current_state() noexcept { restore_ = false; }

private:
    const bool enabled_;
    WorldRasterScope* const scope_;
    const std::optional<bool> cached_;
    bool restore_ = true;
};

void set_world_depth_test(bool enabled);
void set_world_depth_write(bool enabled);
void set_world_depth_function(int function);
void set_world_cull_test(bool enabled);
bool world_blend_tracked() noexcept;
bool world_lighting_tracked() noexcept;
void set_world_lighting(bool enabled);
bool world_alpha_tracked() noexcept;
void set_world_alpha_test(bool enabled);
void set_world_alpha_function(int function, float reference);
void set_world_line_smooth(bool enabled);
WorldRasterScope* world_texture_scope() noexcept;
void set_world_texture_enabled(bool enabled) noexcept;
void set_world_blend_enabled(bool enabled);
void set_world_blend_function(int source, int destination);
void enable_world_depth_test();
void disable_world_depth_test();
void enable_world_depth_write();
void enable_world_cull_test();
void prepare_world_depth_clear();

}
