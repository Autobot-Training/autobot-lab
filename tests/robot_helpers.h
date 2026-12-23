#pragma once

#include "core/scene_ops.h"

#include <string>

namespace autobot::tests {

// Puts a box in the robot, below `parent` or directly below the robot, the way the app does: as an
// object that is moved in. Adds the robot if there is none.
inline std::string AddPart(core::ProjectData& p, const std::string& parent = core::kRobotId) {
    core::AddRobot(p, {0, 0, 1});
    const std::string id = core::AddObstacle(p, core::ProxyShape::Box, {0, 0, 0});
    core::MoveEntity(p, id, parent);
    if (auto* part = core::FindPart(p, id)) part->transform = {};
    return id;
}

}  // namespace autobot::tests
