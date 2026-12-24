#pragma once

#include "core/scene_data.h"

#include <vector>

namespace boron::core {

// What happens when a part touches the ground, or an object outside the robot. Never Automatic.
struct TouchRules {
    TouchRule ground = TouchRule::Allowed, objects = TouchRule::Crash;
};

// Our guess for every part: whatever moves against the body, such as a wheel, a rolling ball or a leg, may
// touch the ground. The body and what is fixed to it may not. Nothing may touch objects.
std::vector<TouchRules> AutomaticTouchRules(const ProjectData& p);
// The same with the user's own choices in place.
std::vector<TouchRules> TouchRulesOf(const ProjectData& p);

bool UsesTouchPenalty(const ProjectData& p);  // whether a part loses points for touching
bool AvoidsObjects(const ProjectData& p);     // whether there is a part that may not touch objects
int ChosenTouchRules(const ProjectData& p);   // how many the user set, two per part at most

}  // namespace boron::core
