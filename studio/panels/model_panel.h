#pragma once

#include "studio/editor.h"
#include "studio/model_import.h"

namespace autobot::studio {

// Asks for the units of a project model and whether to keep its pieces separate, then adds it.
class AddModelDialog {
public:
    // `model` must stay valid while the dialog is open, which the shared pointer guarantees.
    void Open(std::string relpath, std::shared_ptr<const GlbModel> model, const core::Vec3& ground_pos, const std::string& parent);
    bool IsOpen() const noexcept { return open_; }
    void Close() noexcept { open_ = false; }
    void Render(Editor& ed);

    // Adds the model with the current choices.
    void Confirm(Editor& ed);

    int unit = 0;  // 0 = metres, 1 = centimetres, 2 = millimetres
    bool split = false;

private:
    bool open_ = false;
    std::string relpath_;
    std::string parent_id_;
    core::Vec3 ground_pos_{};
    std::shared_ptr<const GlbModel> model_;
};

}  // namespace autobot::studio
