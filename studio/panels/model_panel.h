#pragma once

#include "studio/editor.h"
#include "studio/model_import.h"

namespace autobot::studio {

// Asks how a project .glb should join the scene: as the robot, as a robot part or as scenery.
class AddModelDialog {
public:
    // `model` must stay valid while the dialog is open, which the shared pointer guarantees.
    void Open(Editor& ed, std::string relpath, std::shared_ptr<const GlbModel> model, const core::Vec3& ground_pos);
    bool IsOpen() const noexcept { return open_; }
    void Close() noexcept { open_ = false; }
    void Render(Editor& ed);

    // Adds the model with the current choices.
    void Confirm(Editor& ed);

    int role = 0;  // ModelRole
    int unit = 0;  // 0 = metres, 1 = centimetres, 2 = millimetres
    bool split = false;

private:
    bool open_ = false;
    std::string relpath_;
    std::string parent_id_;     // for a robot part
    std::string container_id_;  // for scenery
    core::Vec3 ground_pos_{};
    std::shared_ptr<const GlbModel> model_;
};

}  // namespace autobot::studio
