#pragma once

#include "core/scene_data.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace boron::core {

// How far it is to the nearest goal for a robot on the ground, from anywhere, around everything that stands in its way:
// fixed objects between the ground and its top, and kill zones. It is a map from above, so it knows nothing of
// ways over or under something, and nothing of objects that move.
class WayMap {
public:
    // Null when there is no goal or no robot, or no way from the spawn point. `p` is without hidden things.
    static std::shared_ptr<const WayMap> Build(const ProjectData& p);
    // In metres along the ground to the edge of the goal zone. Nothing where the robot cannot be, or cannot leave.
    std::optional<float> Distance(const Vec3& at) const;

private:
    enum class Cell : uint8_t { Free, Near, Blocked };  // Near: its middle fits, but it would touch something
    void Spread(std::vector<uint32_t> goal);

    uint32_t width_ = 0, height_ = 0;
    float size_ = 0;                   // of a cell, m
    std::vector<Cell> cells_;
    std::vector<float> distance_;      // infinite where no way leads to the goal
};

}  // namespace boron::core
