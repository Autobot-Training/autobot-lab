#pragma once

#include "studio/ui/components.h"
#include "studio/watch.h"

#include <optional>

namespace boron::studio {

class AppConfigManager;

// Train Mode's middle: the robots of a training side by side, with their IDs. Fills the current region.
class WatchView {
public:
    // `entering` when Train Mode did not show it last frame: the camera then goes to the robot.
    void Render(const core::Training& training, Viewport& viewport, AppConfigManager& config, bool entering);

    WatchSession& Session() noexcept { return session_; }
    void Enlarge(std::optional<size_t> view) noexcept { enlarged_ = view; }  // shows only this one
    std::optional<size_t> Enlarged() const noexcept { return enlarged_; }

private:
    void Bar(const core::Training& training, Viewport& viewport, AppConfigManager& config);
    // Returns whether it was double-clicked.
    bool One(const core::Training& training, Viewport& viewport, size_t view, int slot);
    void Picker(const core::Training& training, size_t view);

    WatchSession session_;
    std::optional<size_t> enlarged_;
    uint64_t scene_ = 0;  // tells the scenes of different trainings apart
    ui::SearchMenuState search_;
};

}  // namespace boron::studio
