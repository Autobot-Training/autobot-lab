#pragma once

#include "core/brain.h"
#include "core/brain_connections.h"
#include "studio/editor.h"

#include <string>
#include <utility>
#include <vector>

namespace boron::studio {

// "Connect Brain": which engine and signal of this robot takes the place of each one that a brain learned with.
class ConnectBrainPanel {
public:
    // With the connections from last time if they still work, otherwise with suggestions.
    void Open(const core::ProjectData& now, const core::BrainFile& brain, core::ProjectData trained);
    bool IsOpen() const noexcept { return open_; }
    void Render(const Editor& ed);

    void Choose(const core::ProjectData& now, size_t slot, const std::string& to);
    void MatchAgain(const core::ProjectData& now);
    bool Ready() const;                 // no row is blocked
    bool Connect();                     // keeps them and closes the window
    bool TakeConnected() { return std::exchange(connected_, false); }  // since the last call

    const std::vector<core::BrainSlot>& Slots() const noexcept { return slots_; }
    const std::vector<core::BrainWire>& Wires() const noexcept { return wires_; }
    const std::vector<core::WireCheck>& Checks() const noexcept { return checks_; }

private:
    void Check(const core::ProjectData& now);
    void Rows(const core::ProjectData& now, bool engines);
    void Summary() const;

    bool open_ = false, connected_ = false;
    core::BrainFile brain_;
    core::ProjectData trained_;
    std::vector<core::BrainSlot> slots_;
    std::vector<std::vector<core::BrainTarget>> targets_;  // by slot
    std::vector<core::BrainWire> wires_;
    std::vector<core::WireCheck> checks_;
    std::vector<std::string> other_;    // differences of the whole robot
    std::string error_;
};

}  // namespace boron::studio
