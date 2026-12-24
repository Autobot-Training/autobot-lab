#include "core/touch_rules.h"

#include "core/scene_compiler.h"

#include <algorithm>

namespace boron::core {

std::vector<TouchRules> AutomaticTouchRules(const ProjectData& p) {
    std::vector<TouchRules> out;
    for (const bool moves : MovingParts(p)) out.push_back({moves ? TouchRule::Allowed : TouchRule::Crash, TouchRule::Crash});
    return out;
}

std::vector<TouchRules> TouchRulesOf(const ProjectData& p) {
    auto out = AutomaticTouchRules(p);
    for (size_t i = 0; i < out.size(); ++i) {
        if (p.parts[i].touch_ground != TouchRule::Automatic) out[i].ground = p.parts[i].touch_ground;
        if (p.parts[i].touch_objects != TouchRule::Automatic) out[i].objects = p.parts[i].touch_objects;
    }
    return out;
}

bool UsesTouchPenalty(const ProjectData& p) {
    return std::any_of(p.parts.begin(), p.parts.end(), [](const auto& part) { return part.touch_ground == TouchRule::LosePoints || part.touch_objects == TouchRule::LosePoints; });
}

bool AvoidsObjects(const ProjectData& p) {
    return std::any_of(p.parts.begin(), p.parts.end(), [](const auto& part) { return part.touch_objects != TouchRule::Allowed; });
}

int ChosenTouchRules(const ProjectData& p) {
    int n = 0;
    for (const auto& part : p.parts) n += (part.touch_ground != TouchRule::Automatic) + (part.touch_objects != TouchRule::Automatic);
    return n;
}

}  // namespace boron::core
