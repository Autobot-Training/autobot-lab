#include "studio/editor.h"

#include "core/scene_ops.h"
#include "studio/serializer.h"

#include <utility>

namespace boron::studio {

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

void Editor::Recover(core::ProjectData recovered) {
    TickHistory(false);
    project = std::move(recovered);
    Changed();
    TickHistory(false);
}

void Editor::Select(const std::string& id) {
    selected = id;
    graph_focus = false;
    added_.clear();
}

void Editor::SelectAdded(const std::string& id, const std::string& parent, bool container) {
    selected = added_ = id;
    added_under_ = parent;
    added_container_ = container;
}

const std::string& Editor::AddTarget(bool container) const {
    const bool just_added = !added_.empty() && added_ == selected;
    return just_added && (container || !added_container_) ? added_under_ : selected;
}

core::Vec3 Editor::StartPoint(const AssetPlace& place) const {
    if (place.point) return *place.point;
    const auto parent = place.parent.empty() ? std::nullopt : core::EntityFrame(project, place.parent);
    return parent ? parent->pos : view_ground;
}

void Editor::Place(const std::string& id, const AssetPlace& place) {
    if (place.point || place.parent.empty()) {
        core::MoveEntity(project, id, place.parent, place.before);
    } else if (core::InRobot(project, place.parent)) {
        core::DropInRobot(project, id, place.parent, place.before);
    } else if (const auto frame = core::EntityFrame(project, place.parent); core::MoveEntity(project, id, place.parent, place.before)) {
        // In a container it stands on the container's position; on an object it goes to the same position.
        if (const auto ref = core::FindEntity(project, place.parent); ref && ref->kind == core::EntityKind::Obstacle) {
            core::SetEntityFrame(project, id, *frame);
        }
    }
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

}  // namespace boron::studio
