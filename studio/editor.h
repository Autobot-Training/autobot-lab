#pragma once

#include "core/scene_ops.h"
#include "studio/ui/components.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace boron::studio {

enum class EditTool : uint8_t { Move, Rotate, Scale, Raise, Lower, Smooth, PlaceTree, Trigger };
enum class WorkspaceView : uint8_t { Scene, Blueprint };

// Selection ids. Only the robot is a scene entity.
inline constexpr const char* kSelectEnvironment = "@environment";
inline constexpr const char* kSelectTerrain = "@terrain";
inline constexpr const char* kSelectRobot = core::kRobotId;

struct PendingMove {
    std::vector<std::string> ids;
    std::string parent, before;
};

// Where something new goes in the hierarchy, and in the world.
struct AssetPlace {
    std::string parent;               // empty = the environment
    std::string before;               // the sibling below it, empty = last
    std::optional<core::Vec3> point;  // where it was dropped in the 3D view; otherwise it goes to its parent
};

// Everything the panels share: the open project, selection, tool and undo history.
class Editor {
public:
    explicit Editor(core::ProjectData opened);

    core::ProjectData project;
    ui::StudioMode mode = ui::StudioMode::Edit;
    WorkspaceView view = WorkspaceView::Scene;
    EditTool tool = EditTool::Move;
    std::string selected = kSelectEnvironment;  // of several, the one clicked last
    ui::ToastManager toast;
    std::set<std::string> collapsed;  // hierarchy rows whose children are hidden
    std::set<std::string> locked;     // cannot be clicked or moved in the 3D view. Kept with the view, not the project
    std::string revealed;             // the selection the hierarchy last scrolled to

    // The NN Blueprint tab has its own selection. Delete and the Inspector follow whichever was clicked last.
    bool graph_focus = false;
    std::vector<int> graph_nodes, graph_links;

    std::string search;               // only hierarchy rows with this in their name are listed
    bool focus_view = false;          // the 3D view should move to what is selected
    core::SceneClip copied;
    std::vector<std::string> cut;     // move when pasted. Replaces `copied`
    std::vector<std::string> pasted;  // the copies made last. The next ones go beside them, not inside

    bool menu_open = false;           // a menu or window was open in the last frame

    std::string drag_over;            // hierarchy row under a drag, and since when
    double drag_over_since = 0;

    struct {                          // what the hierarchy warns about
        uint64_t revision = 0;        // of the project it was found in
        double next_look = 0;
        std::map<std::string, std::string> by_id;
    } problems;

    std::map<std::string, std::string> mount_problems;  // likely mistakes in placing engines and sensors, from the 3D view

    // `Try It`: how far the selected hinge or piston is moved in the 3D view, without changing the project.
    float Tried() const { return tried_id_ == selected && tried_revision_ == revision_ ? tried_ : 0; }
    void Try(float value) {
        tried_ = value;
        tried_id_ = selected;
        tried_revision_ = revision_;
    }

    std::string renaming;             // hierarchy row whose name is being typed
    std::string rename_text;
    bool rename_focus = false;

    int mirror_axis = -1;          // -1 = off, else the axis normal to the mirror plane (0=X, 1=Y, 2=Z)
    float brush_radius = 6.0f;     // m
    float brush_strength = 2.0f;   // m/s
    std::string pending_model;     // project model waiting to be added, relative to the project
    AssetPlace pending_place;      // where that model goes
    std::optional<PendingMove> pending_move;  // out of the robot, waiting for the user to confirm
    core::Vec3 view_ground = {0, 0, 0};  // terrain point at the centre of the 3D view

    // Selects what the user clicked in the scene. New things go under it.
    void Select(const std::string& id);
    // Several at once. `last` counts as clicked last. Only entities can be selected together.
    void SelectSeveral(std::vector<std::string> ids, const std::string& last);
    // Adds one to the selection or takes it out.
    void ToggleSelected(const std::string& id);
    bool IsSelected(std::string_view id) const;
    // The selected entities that exist. Empty for the environment and the terrain.
    std::vector<std::string> Selection() const;
    bool IsLocked(std::string_view id) const;  // itself, or something it is in
    // Whether the 3D view shows handles for the selection. Not when any of it is locked or hidden.
    bool CanUseHandles() const;
    // Where a range that the user selects with Shift begins.
    const std::string& RangeStart() const { return IsSelected(range_start_) ? range_start_ : selected; }
    // Selects something that was just added under `parent`. The next one goes beside it, not inside it,
    // until the user selects something. A container is filled next, so only containers go beside it.
    void SelectAdded(const std::string& id, const std::string& parent, bool container = false);
    // The row that something new goes under.
    const std::string& AddTarget(bool container = false) const;

    // Where a new object is created before Place() puts it into the hierarchy.
    core::Vec3 StartPoint(const AssetPlace& place) const;
    // Moves a new object or container, created at the end of the environment, to its place.
    void Place(const std::string& id, const AssetPlace& place);

    // Call after every edit to `project`.
    void Changed() { ++revision_; }
    uint64_t Revision() const noexcept { return revision_; }
    bool Dirty() const noexcept { return revision_ != saved_revision_; }

    bool Save();
    // Takes over unsaved changes from an earlier run, as one step that Undo takes back.
    void Recover(core::ProjectData recovered);

    // Call once per frame. While `interacting` (a slider or gizmo is held) edits are merged into
    // one undo step.
    void TickHistory(bool interacting);
    bool CanUndo() const noexcept { return !undo_.empty(); }
    bool CanRedo() const noexcept { return !redo_.empty(); }
    void Undo();
    void Redo();

private:
    void Restore(std::vector<core::ProjectData>& from, std::vector<core::ProjectData>& to);

    std::vector<std::string> several_;  // counts only while `selected` is the last of them
    std::string range_start_;
    std::string added_, added_under_;
    bool added_container_ = false;

    float tried_ = 0;
    std::string tried_id_;
    uint64_t tried_revision_ = 0;

    uint64_t revision_ = 1;
    uint64_t saved_revision_ = 1;
    uint64_t snapshot_revision_ = 1;
    core::ProjectData snapshot_;
    std::vector<core::ProjectData> undo_;
    std::vector<core::ProjectData> redo_;
};

}  // namespace boron::studio
