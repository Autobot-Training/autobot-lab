#include "studio/editor.h"

#include "studio/serializer.h"

#include <utility>

namespace autobot::studio {

namespace {
constexpr size_t kMaxUndo = 64;
}

Editor::Editor(core::ProjectData opened) : project(std::move(opened)), snapshot_(project) {}

bool Editor::Save() {
    std::string err;
    if (!SaveProjectToDisk(project, err)) {
        toast.Show("Save failed: " + err, 6.0f);
        return false;
    }
    saved_revision_ = revision_;
    toast.Show("Saved " + project.name);
    return true;
}

void Editor::TickHistory(bool interacting) {
    if (interacting || revision_ == snapshot_revision_) {
        return;
    }
    undo_.push_back(std::exchange(snapshot_, project));
    if (undo_.size() > kMaxUndo) {
        undo_.erase(undo_.begin());
    }
    redo_.clear();
    snapshot_revision_ = revision_;
}

void Editor::Restore(std::vector<core::ProjectData>& from, std::vector<core::ProjectData>& to) {
    TickHistory(false);
    if (from.empty()) {
        return;
    }
    to.push_back(std::move(project));
    project = std::move(from.back());
    from.pop_back();
    snapshot_ = project;
    snapshot_revision_ = ++revision_;
}

void Editor::Undo() { Restore(undo_, redo_); }
void Editor::Redo() { Restore(redo_, undo_); }

}  // namespace autobot::studio
