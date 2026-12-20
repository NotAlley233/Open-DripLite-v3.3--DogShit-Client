#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace opendrip {

struct FireballWarningCamera;
struct PlayerBoxSettings;
struct PlayerModelSettings;
struct PlayerSkeletonRecord;
struct PlayerSkeletonSettings;
struct PlayerTagBackground;
struct PlayerTagGpuDraw;
struct PlayerTagGpuPublication;
struct PlayerTagSettings;
struct PlayerTagView;

class PlayerSkeletonGpu {
public:
    enum class Geometry { model, box, skeleton, tag };

    PlayerSkeletonGpu();
    ~PlayerSkeletonGpu();
    void initialize_input();

    void publish(const std::vector<PlayerSkeletonRecord>& records, const PlayerSkeletonSettings& skeleton,
                 const PlayerBoxSettings& boxes, const PlayerModelSettings& model,
                 float eye_height, float previous_eye_height, const PlayerTagGpuPublication* tags);
    std::size_t published_count() const noexcept;
    std::vector<PlayerTagBackground> tag_backgrounds(PlayerTagView view, const PlayerTagSettings& settings,
                                                     bool translucent) const;
    void prepare_frame(const FireballWarningCamera& camera, std::int32_t version_selection,
                       const PlayerBoxSettings* boxes, const PlayerSkeletonSettings* skeleton, bool model,
                       const PlayerTagGpuDraw* tags);
    bool tag_frame_ready() const noexcept;
    bool can_draw(Geometry geometry, unsigned int vao) const noexcept;
    bool draw(Geometry geometry, const FireballWarningCamera& camera, unsigned int vao);

private:
    struct InputBuffer;
    struct Resources;
    std::unique_ptr<InputBuffer> input_;
    std::unique_ptr<Resources> resources_;
    bool frame_ready_ = false;
    bool tag_frame_ready_ = false;
};

}
