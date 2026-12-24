#pragma once

#include "core/scene_data.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// What the user changed since a training started, to decide whether its brain can go on and to tell them.
namespace boron::core {

enum class ChangeKind : uint8_t { Robot, Rewards, Scene, Learning };
struct ProjectChange {
    ChangeKind kind;
    std::string text;  // "Chassis: Mass from 1 to 2", "Added Tree_4"
};

// Leaves out what a training does not notice, such as names and the order in the hierarchy. The blueprint is
// not in it, see NetworkMisfit().
std::vector<ProjectChange> ChangesSince(const ProjectData& trained, const ProjectData& now);

// Whether scores from before and after can be compared.
bool SameRules(std::span<const ProjectChange> changes);

// Empty when a brain made for `trained` also fits `now`, otherwise why not, as a sentence.
std::string NetworkMisfit(const ProjectData& trained, const ProjectData& now);

// "a, b, c and 4 more"
std::string ListText(std::span<const std::string> items, size_t most);

}  // namespace boron::core
