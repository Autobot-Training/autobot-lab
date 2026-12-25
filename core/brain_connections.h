#pragma once

#include "core/scene_data.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Lets a brain drive another robot than the one it learned with: which engine and which signal of this robot takes
// the place of each one that the brain knows. The network itself never changes.
namespace boron::core {

// One thing that a brain controls (an engine) or reads (a signal).
struct BrainSlot {
    bool engine = false;
    std::string source_id;   // in the project it learned with
    std::string key;         // of the signal, see Signal::key
    std::string name;        // "Nose_Thruster", "Fuselage Velocity"
    std::string detail;      // "Thruster, 10 N", "3 values"
};
// The engines first, both in the order of the network.
std::vector<BrainSlot> SlotsOf(const ProjectData& trained);

// What could be chosen for a slot: all engines, or the signals with the same meaning. Not all of them fit.
struct BrainTarget {
    std::string id;          // of the entity; a signal keeps the key of its slot
    std::string name;
};
std::vector<BrainTarget> TargetsFor(const ProjectData& now, const BrainSlot& slot);

// What the user or Boron chose for a slot.
struct BrainWire {
    std::string to;          // entity id, empty = nothing yet
    bool guessed = false;    // chosen by Boron, and not the very same thing as in training
};
// One wire per slot: the same thing if it is still there, then one with the same name, then the only one that fits.
// Never another kind of engine or sensor, that is for the user to choose.
// Signals follow what took the place of their source.
std::vector<BrainWire> SuggestWires(const ProjectData& trained, const ProjectData& now);
// Sets one wire. After an engine, the signals of the old one move along to the new one.
void SetWire(const ProjectData& trained, const ProjectData& now, std::vector<BrainWire>& wires, size_t slot, std::string_view to);

struct WireCheck {
    enum class State : uint8_t {
        Ok,
        Guessed,             // fits, but the user should have a look
        Different,           // works, but not like in training
        Blocked,             // the brain cannot run like this
    } state = State::Ok;
    std::string text;        // why. When Ok: small differences, mostly empty
};
std::vector<WireCheck> CheckWires(const ProjectData& trained, const ProjectData& now, std::span<const BrainWire> wires);
// What else is not like in training, as sentences: the weight, the decisions per second, engines the brain does not know.
std::vector<std::string> OtherDifferences(const ProjectData& trained, const ProjectData& now, std::span<const BrainWire> wires);

// The robot as the brain sees it.
struct ConnectedRobot {
    ProjectData project;               // `now`, reading and controlling what the brain does
    std::vector<size_t> engine_order;  // for every output of the brain, its place in NetworkEngines(project)
};
// Nothing when a wire is blocked.
std::optional<ConnectedRobot> ConnectRobot(const ProjectData& trained, const ProjectData& now, std::span<const BrainWire> wires);

// Kept beside the checkpoints of a training, for all of its brains.
std::filesystem::path WiresFile(const std::filesystem::path& run);
bool SaveWires(const std::filesystem::path& run, const ProjectData& trained, std::span<const BrainWire> wires, std::string& out_error);
// Empty when there are none.
std::vector<BrainWire> LoadWires(const std::filesystem::path& run, const ProjectData& trained);

}  // namespace boron::core
