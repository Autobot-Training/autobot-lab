#pragma once

#include "core/scene_data.h"

namespace boron::studio {

// The touch rules of the whole robot as a table, for the Reward Tuner. Returns true when one changed.
bool TouchRulesTable(core::ProjectData& p);
// Those of one part, for its Details.
bool TouchRulesCard(const core::ProjectData& p, core::RobotPart& part);

}  // namespace boron::studio
