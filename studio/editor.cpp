#include "studio/editor.h"

#include "core/disk_check.h"
#include "core/text.h"
#include "studio/serializer.h"

#include <algorithm>
#include <utility>

namespace boron::studio {

using core::Say;

namespace {
constexpr size_t kMaxUndo = 64;
}

Editor::Editor(core::ProjectData opened) : project(std::move(opened)), snapshot_(project) {}

bool Editor::Save() {
    std::string err;
    if (!SaveProjectToDisk(project, err)) {
        toast.Show(Say("workspace.save_failed", {{"error", err}}), 6.0f);
        return false;
    }
    saved_revision_ = revision_;
    const std::string saved = Say("workspace.saved", {{"project", project.name}}), message = core::WithDiskNote(saved, project.project_dir);
    if (message == saved) toast.Show(message);
    else toast.Show(message, 6.0f);  // longer to read
    return true;
}

void Editor::Recover(core::ProjectData recovered) {
    TickHistory(false);
    project = std::move(recovered);
    Changed();
    TickHistory(false);
}

void Editor::Select(const std::string& id) {
    selected = range_start_ = id;
    several_.clear();
    graph_focus = false;
    added_.clear();
}

void Editor::SelectSeveral(std::vector<std::string> ids, const std::string& last) {
    const std::string start = range_start_;
    std::erase_if(ids, [&](const auto& id) { return id == last || !core::FindEntity(project, id); });
    Select(last);
    if (!core::FindEntity(project, last)) return;
    ids.push_back(last);
    several_ = std::move(ids);
    if (IsSelected(start)) range_start_ = start;
}

void Editor::ToggleSelected(const std::string& id) {
    auto ids = Selection();
    if (!core::FindEntity(project, id)) return;
    if (std::erase(ids, id) == 0) ids.push_back(id);
    if (ids.empty()) {
        Select(kSelectEnvironment);
        return;
    }
    const std::string last = ids.back();
    SelectSeveral(std::move(ids), last);
    range_start_ = last;
}

bool Editor::IsSelected(std::string_view id) const {
    if (id == selected) return true;
    return !several_.empty() && several_.back() == selected && std::find(several_.begin(), several_.end(), id) != several_.end();
}

std::vector<std::string> Editor::Selection() const {
    std::vector<std::string> ids = !several_.empty() && several_.back() == selected ? several_ : std::vector{selected};
    std::erase_if(ids, [&](const auto& id) { return !core::FindEntity(project, id); });
    return ids;
}

bool Editor::IsLocked(std::string_view id) const {
    if (locked.empty()) return false;
    for (std::string at(id); !at.empty(); at = core::ParentOf(project, at)) if (locked.contains(at)) return true;
    return false;
}

bool Editor::CanUseHandles() const {
    const auto ids = Selection();
    return std::none_of(ids.begin(), ids.end(), [&](const auto& id) { return IsLocked(id) || core::IsHidden(project, id); });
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
