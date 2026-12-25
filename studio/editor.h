#pragma once

#include "core/scene_data.h"
#include "studio/ui/components.h"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace boron::studio {

enum class EditTool : uint8_t { Move, Rotate, Scale, Raise, Lower, Smooth, PlaceTree, Trigger };
enum class WorkspaceView : uint8_t { Scene, Blueprint };

// Selection ids. Only the robot is a scene entity.
inline constexpr const char* kSelectEnvironment = "@environment";
inline constexpr const char* kSelectTerrain = "@terrain";
inline constexpr const char* kSelectRobot = core::kRobotId;

struct PendingMove {
    std::string id, parent, before;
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
    std::string selected = kSelectEnvironment;
    ui::ToastManager toast;
    std::set<std::string> collapsed;  // hierarchy rows whose children are hidden
    std::string revealed;             // the selection the hierarchy last scrolled to

    // The NN Blueprint tab has its own selection. Delete and the Inspector follow whichever was clicked last.
    bool graph_focus = false;
    std::vector<int> graph_nodes, graph_links;

    std::string drag_over;            // hierarchy row under a drag, and since when
    double drag_over_since = 0;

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

    std::string added_, added_under_;
    bool added_container_ = false;

    uint64_t revision_ = 1;
    uint64_t saved_revision_ = 1;
    uint64_t snapshot_revision_ = 1;
    core::ProjectData snapshot_;
    std::vector<core::ProjectData> undo_;
    std::vector<core::ProjectData> redo_;
};

}  // namespace boron::studio
