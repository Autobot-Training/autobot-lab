#include "studio/panels/hierarchy_panel.h"

#include "core/scene_compiler.h"
#include "core/scene_ops.h"
#include "studio/panels/content_browser.h"
#include "studio/package.h"
#include "studio/panels/scene_panels.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <utility>

namespace boron::studio {

using namespace ui;
using core::EntityKind;
using core::TriggerKind;

namespace {

ImVec4 TriggerColor(TriggerKind kind) {
    switch (kind) {
        case TriggerKind::SpawnPoint: return tokens::NodeInputsPin;
        case TriggerKind::GoalZone: return tokens::Success;
        case TriggerKind::KillZone: break;
    }
    return tokens::Danger;
}

const std::string& NameOf(const core::ProjectData& p, const std::string& id) { return core::EntityName(p, *core::FindEntity(p, id)); }

std::vector<std::string> MountsOf(const core::ProjectData& p, const std::vector<std::string>& ids) {
    std::vector<std::string> out;
    for (const auto& id : core::TopLevelOf(p, ids)) {
        const auto found = core::MountsWithin(p, id);
        out.insert(out.end(), found.begin(), found.end());
    }
    return out;
}

}  // namespace

void RequestMove(Editor& ed, const PendingMove& move) {
    auto& p = ed.project;
    if (core::CanMoveAll(p, move.ids, move.parent) && !core::InRobot(p, move.parent) && !MountsOf(p, move.ids).empty()) {
        ed.pending_move = move;
    } else if (core::MoveEntities(p, move.ids, move.parent, move.before)) {
        EntityEdited(ed);
    }
}

void RenderMovePrompt(Editor& ed) {
    if (!ed.pending_move) return;
    const auto& p = ed.project;
    const PendingMove move = *ed.pending_move;
    const auto mounts = MountsOf(p, move.ids);
    if (mounts.empty()) {  // changed meanwhile
        ed.pending_move.reset();
        return;
    }
    size_t engines = 0;
    for (const auto& m : mounts) engines += core::FindEntity(p, m)->kind == EntityKind::Engine;
    const auto count = [](size_t n, const char* noun) { return std::to_string(n) + " " + noun + (n == 1 ? "" : "s"); };
    const size_t sensors = mounts.size() - engines;
    const std::string what = !sensors ? count(engines, "engine") : !engines ? count(sensors, "sensor")
                                      : count(engines, "engine") + " and " + count(sensors, "sensor");
    const auto tops = core::TopLevelOf(p, move.ids);
    const bool one = tops.size() == 1;
    bool open = true;
    ModalCard("##leave_robot", one ? "Take it out of the robot?" : "Take them out of the robot?", &open, 420,
        [&] {
            Paragraph(TextVariant::Body, TextTone::Primary, one ? NameOf(p, tops.front()) + " has " + what + "."
                                                                : "These " + std::to_string(tops.size()) + " items have " + what + ".");
            Text(TextVariant::Body, TextTone::Secondary, "Engines and sensors only work on the robot. Outside of it they are removed.");
        },
        [&] {
            if (Button("Take Out", {.variant = ButtonVariant::Danger})) {
                if (core::MoveEntities(ed.project, move.ids, move.parent, move.before)) EntityEdited(ed);
                open = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (Button("Cancel")) {
                open = false;
                ImGui::CloseCurrentPopup();
            }
        });
    if (!open) ed.pending_move.reset();
}

void DeleteSelected(Editor& ed) {
    if (core::RemoveEntities(ed.project, ed.Selection())) {
        ed.Select(kSelectEnvironment);
        ed.Changed();
    }
}

bool CanCopySelected(const Editor& ed) {
    const auto ids = ed.Selection();
    return !ids.empty() && std::find(ids.begin(), ids.end(), kSelectRobot) == ids.end();
}

namespace {

// Selects what an edit made or moved, and records the edit.
void Finish(Editor& ed, const std::vector<std::string>& ids) {
    if (!ids.empty()) ed.SelectSeveral(ids, ids.back());
    ed.Changed();
}

struct PasteSpot {
    std::string parent, before;
};

std::optional<PasteSpot> FindPasteSpot(const Editor& ed) {
    const auto& p = ed.project;
    std::vector<std::string> cut = core::TopLevelOf(p, ed.cut), sources = cut;
    if (ed.cut.empty()) for (const auto& top : ed.copied.tops) sources.push_back(top.id);
    if (sources.empty()) return std::nullopt;
    const auto fits = [&](const std::string& parent) {
        return cut.empty() ? core::CanPaste(p, ed.copied, parent) : core::CanMoveAll(p, cut, parent);
    };
    const auto contains = [](const auto& ids, const std::string& id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); };

    std::vector<PasteSpot> spots;
    if (const auto ref = core::FindEntity(p, ed.selected)) {
        const auto is_mount = [&](const std::string& id) {
            const auto e = core::FindEntity(cut.empty() ? ed.copied.items : p, id);
            return e && e->kind >= EntityKind::Engine;
        };
        const bool holds = ref->kind == EntityKind::Container || ref->kind == EntityKind::Robot ||
                           std::all_of(sources.begin(), sources.end(), is_mount);
        // Pasting right after copying, or once more, gives one beside it and not one inside the other.
        if (holds && !contains(sources, ed.selected) && !contains(ed.pasted, ed.selected)) spots.push_back({ed.selected, ""});
        const std::string parent = core::ParentOf(p, ed.selected);
        const auto siblings = core::ChildrenOf(p, parent);
        const auto at = std::find(siblings.begin(), siblings.end(), ed.selected);
        spots.push_back({parent, at == siblings.end() || at + 1 == siblings.end() ? "" : *(at + 1)});
    } else {
        spots.push_back({});
    }
    for (const auto& spot : spots) if (fits(spot.parent)) return spot;
    return std::nullopt;
}

}  // namespace

void DuplicateSelected(Editor& ed) {
    if (!CanCopySelected(ed)) return;
    Finish(ed, core::DuplicateEntities(ed.project, ed.Selection()));
}

void CopySelected(Editor& ed) {
    if (!CanCopySelected(ed)) return;
    ed.copied = core::CopyEntities(ed.project, ed.Selection());
    ed.cut.clear();
    ed.pasted.clear();
}

void CutSelected(Editor& ed) {
    if (!CanCopySelected(ed)) return;
    ed.cut = ed.Selection();
    ed.copied = {};
    ed.pasted.clear();
}

bool CanPasteHere(const Editor& ed) { return FindPasteSpot(ed).has_value(); }

void PasteCopied(Editor& ed) {
    const auto spot = FindPasteSpot(ed);
    if (!spot) {
        if (!ed.copied.Empty() || !ed.cut.empty()) ed.toast.Show("It cannot go here. Select another place and paste again.", 5.0f);
        return;
    }
    if (!ed.cut.empty()) {
        const auto ids = core::TopLevelOf(ed.project, std::exchange(ed.cut, {}));
        ed.SelectSeveral(ids, ids.back());
        RequestMove(ed, {ids, spot->parent, spot->before});
        return;
    }
    const auto& items = ed.copied.items;
    const bool drops = !core::InRobot(ed.project, spot->parent) && !(items.engines.empty() && items.sensors.empty());
    ed.pasted = core::PasteEntities(ed.project, ed.copied, spot->parent, spot->before);
    Finish(ed, ed.pasted);
    if (drops) ed.toast.Show("Pasted without its engines and sensors. They only work on the robot.", 6.0f);
}

void GroupSelected(Editor& ed) {
    if (!CanCopySelected(ed)) return;
    const auto group = core::GroupEntities(ed.project, ed.Selection());
    if (group.empty()) ed.toast.Show("These cannot share a container. Things in the robot must sit on the same object.", 6.0f);
    else Finish(ed, {group});
}

bool CanUngroupSelected(const Editor& ed) {
    const auto ids = ed.Selection();
    return std::any_of(ids.begin(), ids.end(), [&](const auto& id) { return core::FindEntity(ed.project, id)->kind == EntityKind::Container; });
}

void UngroupSelected(Editor& ed) {
    if (!CanUngroupSelected(ed)) return;
    if (const auto freed = core::UngroupEntities(ed.project, ed.Selection())) {
        if (freed->empty()) ed.Select(kSelectEnvironment);
        Finish(ed, *freed);
    } else {
        ed.toast.Show("What is in the container cannot be where the container is.", 5.0f);
    }
}

void EditMenuItems(Editor& ed) {
    const bool any = !ed.Selection().empty(), copy = CanCopySelected(ed);
    if (MenuItem("Cut", {.shortcut = "Cmd/Ctrl+X", .disabled = !copy})) CutSelected(ed);
    if (MenuItem("Copy", {.shortcut = "Cmd/Ctrl+C", .disabled = !copy})) CopySelected(ed);
    if (MenuItem("Paste", {.shortcut = "Cmd/Ctrl+V", .disabled = !CanPasteHere(ed)})) PasteCopied(ed);
    if (MenuItem("Duplicate", {.shortcut = "Cmd/Ctrl+D", .disabled = !copy})) DuplicateSelected(ed);
    if (MenuItem("Delete", {.shortcut = "Del", .disabled = !any})) DeleteSelected(ed);
    ImGui::Separator();
    if (MenuItem("Group in Container", {.shortcut = "Cmd/Ctrl+G", .disabled = !copy})) GroupSelected(ed);
    if (MenuItem("Ungroup", {.shortcut = "Cmd/Ctrl+Shift+G", .disabled = !CanUngroupSelected(ed)})) UngroupSelected(ed);
    ImGui::Separator();
    if (MenuItem("Select All", {.shortcut = "Cmd/Ctrl+A"})) SelectAll(ed);
}

namespace {

constexpr const char* kEntityPayload = "BORON_ENTITY";

struct HierarchyRow {
    std::string id;
    std::string label;
    std::string_view icon;
    ImVec4 color;
    int depth = 0;
    std::string parent;       // empty at the top of the environment
    std::string next;         // the sibling below, empty if last
    std::string first_child;  // empty unless the children are showing
    FolderArrow arrow = FolderArrow::None;
    bool faded = false;       // only here because of what is inside it
    uint64_t lines = 0;       // see ui::TreeRowProps
};

HierarchyRow EntityRow(const core::ProjectData& p, const std::string& id) {
    HierarchyRow row;
    row.id = id;
    const auto ref = *core::FindEntity(p, id);
    row.label = core::EntityName(p, ref);
    const auto look = [&](const ImVec4& color, AssetIcon icon) {
        row.color = color;
        row.icon = AssetIconName(icon);
    };
    const auto of_kind = [&](const auto& e) { return EntityIcon(ref.kind, static_cast<int>(e.kind)); };
    const auto of_shape = [](const auto& e) { return e.glb_relpath.empty() ? EntityIcon(EntityKind::Obstacle, static_cast<int>(e.shape)) : AssetIcon::Mesh; };
    switch (ref.kind) {
        case EntityKind::Container: look(tokens::Warning, AssetIcon::Container); break;
        case EntityKind::Trigger: look(TriggerColor(p.triggers[ref.index].kind), of_kind(p.triggers[ref.index])); break;
        case EntityKind::Obstacle: look(tokens::TextDisabled, of_shape(p.obstacles[ref.index])); break;
        case EntityKind::Robot: look(tokens::AccentHover, AssetIcon::Robot); break;
        case EntityKind::Part: look(tokens::TextPrimary, of_shape(p.parts[ref.index])); break;
        case EntityKind::Engine: look(tokens::NodeEnginePin, of_kind(p.engines[ref.index])); break;
        case EntityKind::Sensor: look(tokens::NodeInputsPin, of_kind(p.sensors[ref.index])); break;
    }
    return row;
}

// A search looks into closed rows too.
bool Closed(const Editor& ed, const std::string& id) { return ed.search.empty() && ed.collapsed.contains(id); }

// Adds the children of `parent`, and theirs, in display order. Returns how many direct ones there are.
size_t AddRows(const Editor& ed, std::vector<HierarchyRow>& rows, const std::string& parent, int depth) {
    const auto children = core::ChildrenOf(ed.project, parent);
    for (size_t i = 0; i < children.size(); ++i) {
        const size_t at = rows.size();
        rows.push_back(EntityRow(ed.project, children[i]));
        rows[at].depth = depth;
        rows[at].parent = parent;
        rows[at].next = i + 1 < children.size() ? children[i + 1] : "";
        if (Closed(ed, children[i])) {
            if (!core::ChildrenOf(ed.project, children[i]).empty()) rows[at].arrow = FolderArrow::Closed;
        } else if (AddRows(ed, rows, children[i], depth + 1) > 0) {
            rows[at].arrow = FolderArrow::Open;
            rows[at].first_child = rows[at + 1].id;
        }
    }
    return children.size();
}

bool Contains(std::string_view text, std::string_view part) {
    return std::search(text.begin(), text.end(), part.begin(), part.end(), [](unsigned char a, unsigned char b) {
               return std::tolower(a) == std::tolower(b);
           }) != text.end();
}

// Leaves the rows whose name matches, and faded the ones above them.
void KeepFound(std::vector<HierarchyRow>& rows, const std::string& search) {
    std::vector<HierarchyRow> kept;
    int above = -1;  // rows less deep than this lead to one that was kept
    for (auto row = rows.rbegin(); row != rows.rend(); ++row) {
        row->faded = !Contains(row->label, search);
        if (row->faded && row->depth >= above) continue;
        above = row->depth;
        if (row->arrow == FolderArrow::Open && (kept.empty() || kept.back().depth <= row->depth)) row->arrow = FolderArrow::None;
        kept.push_back(std::move(*row));
    }
    rows.assign(std::make_move_iterator(kept.rbegin()), std::make_move_iterator(kept.rend()));
}

// Goes up from the last row: a line runs past a row when there is another one on the same level further down.
void ConnectRows(std::vector<HierarchyRow>& rows) {
    uint64_t below = 0;
    for (auto row = rows.rbegin(); row != rows.rend(); ++row) {
        const int depth = std::min(row->depth, 63);
        below &= (uint64_t{1} << depth) - 1;
        row->lines = below;
        if (depth > 0) below |= uint64_t{1} << (depth - 1);
    }
}

std::vector<HierarchyRow> BuildRows(const Editor& ed) {
    const auto top = [&](const char* id, std::string label, const ImVec4& color, AssetIcon icon) {
        HierarchyRow row;
        row.id = id;
        row.label = std::move(label);
        row.color = color;
        row.icon = AssetIconName(icon);
        row.arrow = Closed(ed, id) ? FolderArrow::Closed : FolderArrow::Open;
        return row;
    };
    std::vector<HierarchyRow> rows = {top(kSelectEnvironment, "Environment", tokens::GroupFrozenBorder, AssetIcon::World)};
    if (rows[0].arrow == FolderArrow::Open) {
        rows.push_back(top(kSelectTerrain, "Terrain", tokens::GridMajor, AssetIcon::Terrain));
        rows.back().depth = 1;
        rows.back().arrow = FolderArrow::None;
        AddRows(ed, rows, "", 1);
    }
    if (ed.project.has_robot) {
        const size_t robot = rows.size();
        const std::string& name = ed.project.robot_name;
        rows.push_back(top(kSelectRobot, name == "Robot" ? name : "Robot " + name, tokens::AccentHover, AssetIcon::Robot));
        if (core::ChildrenOf(ed.project, kSelectRobot).empty()) rows[robot].arrow = FolderArrow::None;
        else if (rows[robot].arrow == FolderArrow::Open) AddRows(ed, rows, kSelectRobot, 1);
    }
    if (!ed.search.empty()) KeepFound(rows, ed.search);
    ConnectRows(rows);
    return rows;
}

// What is wrong with each entity, in words. Looks again after every change, and now and then for files that came or went.
const std::map<std::string, std::string>& Problems(Editor& ed) {
    auto& known = ed.problems;
    const double now = ImGui::GetTime();
    if (known.revision == ed.Revision() && now < known.next_look) return known.by_id;
    known = {ed.Revision(), now + 2, {}};
    const auto add = [&](const std::string& id, const std::string& text) {
        std::string& all = known.by_id[id];
        all += (all.empty() ? "" : "\n") + text;
    };
    const auto& p = ed.project;
    const auto missing = MissingModels(p);
    const auto check_file = [&](const auto& items) {
        for (const auto& e : items) {
            if (std::find(missing.begin(), missing.end(), e.glb_relpath) != missing.end()) add(e.id, "The model file " + e.glb_relpath + " is missing.");
        }
    };
    if (!missing.empty()) {
        check_file(p.obstacles);
        check_file(p.parts);
    }
    for (const auto& problem : core::CheckPhysics(p)) if (!problem.entity_id.empty()) add(problem.entity_id, problem.text);
    return known.by_id;
}

// Hides or locks by a click on `id`: everything that is selected when it is part of that.
void SetSwitch(Editor& ed, const std::string& id, bool lock, bool on) {
    const auto ids = ed.IsSelected(id) ? ed.Selection() : std::vector{id};
    if (!lock) {
        if (core::SetHidden(ed.project, ids, on)) ed.Changed();
    } else if (on) {
        ed.locked.insert(ids.begin(), ids.end());
    } else {
        for (const auto& e : ids) ed.locked.erase(e);
    }
}

// `on` is its own state, `above` whether something it is in is hidden or locked.
RowSwitch SwitchOf(bool on, bool above, bool can_change) {
    if (!can_change) return on || above ? RowSwitch::Fixed : RowSwitch::None;
    return on ? RowSwitch::On : above ? RowSwitch::Fixed : RowSwitch::Off;
}

struct DropSpot {
    enum class Mark : uint8_t { Before, After, Inside };
    std::string parent;
    std::string before;
    Mark mark = Mark::Inside;
};

// What is being dragged over the hierarchy: rows of it, or an asset from the Content Browser.
struct Dragged {
    std::vector<std::string> ids;    // empty for an asset
    std::optional<AssetDrop> asset;
    std::vector<EntityKind> kinds;

    bool Fits(const core::ProjectData& p, const std::string& parent) const {
        return asset ? core::CanHold(p, kinds.front(), parent) : core::CanMoveAll(p, ids, parent);
    }
    const char* PayloadType() const { return asset ? kAssetPayload : kEntityPayload; }
    bool NewRobot() const { return asset && kinds.front() == EntityKind::Robot; }
    bool Any(EntityKind from, EntityKind to) const {
        return std::any_of(kinds.begin(), kinds.end(), [&](EntityKind k) { return k >= from && k <= to; });
    }
};

std::optional<Dragged> CurrentDrag(const Editor& ed) {
    const ImGuiPayload* held = ImGui::GetDragDropPayload();
    if (held && held->IsDataType(kAssetPayload)) {
        const auto& asset = *static_cast<const AssetDrop*>(held->Data);
        return Dragged{{}, asset, {AssetKind(asset)}};
    }
    if (held && held->IsDataType(kEntityPayload)) {
        // A selected row takes the whole selection along.
        const std::string id = static_cast<const char*>(held->Data);
        Dragged drag;
        drag.ids = core::TopLevelOf(ed.project, ed.IsSelected(id) ? ed.Selection() : std::vector{id});
        for (const auto& e : drag.ids) drag.kinds.push_back(core::FindEntity(ed.project, e)->kind);
        if (!drag.ids.empty()) return drag;
    }
    return std::nullopt;
}

// Where it lands when dropped on `row` at `f` (0 = top edge, 1 = bottom edge): above it, below it
// or inside it. Falls back to a neighbouring choice when the obvious one is not possible.
std::optional<DropSpot> FindDropSpot(const core::ProjectData& p, const HierarchyRow& row, const Dragged& drag, float f) {
    using Mark = DropSpot::Mark;
    std::vector<DropSpot> options;
    if (drag.NewRobot()) return DropSpot{};  // it has only one place
    if (row.id == kSelectEnvironment || row.id == kSelectTerrain) {
        const auto first = core::ChildrenOf(p, "");
        if (row.id == kSelectTerrain) options = {{"", first.empty() ? "" : first.front(), Mark::After}};
        else options = {{"", "", Mark::Inside}};
    } else if (row.id == kSelectRobot) {
        options = {{kSelectRobot, "", Mark::Inside}};
        // An engine or sensor needs an object to sit on.
        if (!p.parts.empty()) options.push_back({core::ParentForNew(p, EntityKind::Engine, kSelectRobot), "", Mark::Inside});
    } else {
        const DropSpot above{row.parent, row.id, Mark::Before}, inside{row.id, "", Mark::Inside};
        const DropSpot below = row.first_child.empty() ? DropSpot{row.parent, row.next, Mark::After}
                                                       : DropSpot{row.id, row.first_child, Mark::After};
        if (f < 0.25f) options = {above, inside};
        else if (f > 0.75f) options = {below, inside};
        else options = {inside, f < 0.5f ? above : below};
    }
    for (const auto& s : options) if (drag.Fits(p, s.parent)) return s;
    return std::nullopt;
}

void ShowWhyNot(const core::ProjectData& p, const Dragged& drag, const std::string& row) {
    for (const auto& id : drag.ids) if (core::IsWithin(p, row, id)) return;  // still over itself
    ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
    if (drag.Any(EntityKind::Robot, EntityKind::Robot)) Tooltip("The Robot stays at the top");
    else if (drag.Any(EntityKind::Trigger, EntityKind::Trigger)) Tooltip("Triggers go in the Environment, or in a Container there");
    else if (drag.Any(EntityKind::Engine, EntityKind::Sensor)) Tooltip("Engines and sensors go on an object inside the Robot");
    else Tooltip("What is inside it cannot be here");
}

// Carries out a drop. Runs after the rows are drawn.
void Drop(Editor& ed, const Dragged& drag, const DropSpot& spot) {
    if (drag.asset) {
        PlaceAsset(ed, *drag.asset, {spot.parent, spot.before, {}});
        return;
    }
    // The selection stays as it is when it was dragged as a whole.
    if (!std::all_of(drag.ids.begin(), drag.ids.end(), [&](const auto& id) { return ed.IsSelected(id); })) ed.Select(drag.ids.front());
    ed.revealed.clear();  // show it in its new place
    RequestMove(ed, {drag.ids, spot.parent, spot.before});
}

void DrawDropMark(const DropSpot& spot, const HierarchyRow& row, ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 color = ToImU32(tokens::AccentHover);
    if (spot.mark == DropSpot::Mark::Inside) {
        dl->AddRect(a, b, color, tokens::RadiusSm, 0, 1.5f);
        return;
    }
    const float y = spot.mark == DropSpot::Mark::Before ? a.y : b.y;
    const int depth = row.depth + (spot.parent == row.id ? 1 : 0);
    const float x = a.x + 6 + 14.0f * static_cast<float>(depth);
    dl->AddCircleFilled(ImVec2(x, y), 3, color);
    dl->AddLine(ImVec2(x, y), ImVec2(b.x, y), color, 2);
}

void StartRename(Editor& ed, const std::string& id) {
    ed.renaming = id;
    ed.rename_text = NameOf(ed.project, id);
    ed.rename_focus = true;
}

void ClickRow(Editor& ed, const std::vector<HierarchyRow>& rows, const std::string& id) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool entity = core::FindEntity(ed.project, id).has_value();
    if (io.KeyShift && entity) {
        const auto find = [&](const std::string& row) { return std::find_if(rows.begin(), rows.end(), [&](const auto& r) { return r.id == row; }); };
        auto from = find(ed.RangeStart()), to = find(id);
        if (from == rows.end()) from = to;
        if (from > to) std::swap(from, to);
        std::vector<std::string> ids = io.KeyCtrl ? ed.Selection() : std::vector<std::string>();
        for (auto row = from; row <= to; ++row) if (!io.KeyCtrl || !ed.IsSelected(row->id)) ids.push_back(row->id);
        ed.SelectSeveral(std::move(ids), id);
    } else if (io.KeyCtrl && entity) {
        ed.ToggleSelected(id);
    } else {
        ed.Select(id);
    }
}

// Up and Down select the next row, Left and Right close and open rows.
void HandleTreeKeys(Editor& ed, const std::vector<HierarchyRow>& rows) {
    const auto at = std::find_if(rows.begin(), rows.end(), [&](const auto& r) { return r.id == ed.selected; });
    if (at == rows.end() || ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyAlt) return;
    const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key); };
    if (pressed(ImGuiKey_UpArrow) && at != rows.begin()) ClickRow(ed, rows, (at - 1)->id);
    if (pressed(ImGuiKey_DownArrow) && at + 1 != rows.end()) ClickRow(ed, rows, (at + 1)->id);
    if (pressed(ImGuiKey_LeftArrow)) {
        if (at->arrow == FolderArrow::Open && ed.search.empty()) {
            ed.collapsed.insert(at->id);
        } else {  // the row it is in
            for (auto up = at; up != rows.begin(); --up) {
                if ((up - 1)->depth >= at->depth) continue;
                ed.Select((up - 1)->id);
                break;
            }
        }
    }
    if (pressed(ImGuiKey_RightArrow)) {
        if (at->arrow == FolderArrow::Closed) ed.collapsed.erase(at->id);
        else if (at->arrow == FolderArrow::Open) ed.Select((at + 1)->id);
    }
}

void RowMenu(Editor& ed, const HierarchyRow& row, std::function<void()>& action) {
    const auto& p = ed.project;
    if (!ed.IsSelected(row.id)) ed.Select(row.id);
    if (ImGui::IsWindowAppearing()) ed.revealed = ed.selected;
    const auto ids = ed.Selection();
    const bool one = ids.size() == 1;
    const auto kind = core::FindEntity(p, row.id)->kind;
    // Adding goes by what is selected, which is this row.
    SubMenu("Add", [&] { AddMenuItems(ed); }, !one || kind == EntityKind::Trigger);
    if (MenuItem("Focus", {.shortcut = "F"})) {
        ed.focus_view = true;
        ed.view = WorkspaceView::Scene;
    }
    if (MenuItem("Rename", {.shortcut = "F2", .disabled = !one})) action = [&ed, id = row.id] { StartRename(ed, id); };
    if (one && kind >= EntityKind::Part && MenuItem("Mirror")) {
        action = [&ed, id = row.id] {
            const std::string twin = core::MirrorEntity(ed.project, id, ed.mirror_axis < 0 ? 1 : ed.mirror_axis);
            if (twin.empty()) {
                ed.toast.Show("Already mirrored");
            } else {
                ed.Select(twin);
                ed.Changed();
            }
        };
    }
    if (kind != EntityKind::Robot) {
        const bool hidden = core::HidesItself(p, row.id);
        if (MenuItem(hidden ? "Show" : "Hide")) action = [&ed, id = row.id, hidden] { SetSwitch(ed, id, false, !hidden); };
    }
    const bool lock = !ed.locked.contains(row.id);
    if (MenuItem(lock ? "Lock" : "Unlock")) action = [&ed, id = row.id, lock] { SetSwitch(ed, id, true, lock); };
    ImGui::Separator();
    EditMenuItems(ed);
}

void SpaceMenu(Editor& ed) {
    SubMenu("Add", [&] { AddMenuItems(ed); });
    if (MenuItem("Paste", {.shortcut = "Cmd/Ctrl+V", .disabled = !CanPasteHere(ed)})) PasteCopied(ed);
    ImGui::Separator();
    if (MenuItem("Expand All")) ed.collapsed.clear();
    if (MenuItem("Collapse All")) {
        const auto& p = ed.project;
        const auto close = [&](const auto& items) { for (const auto& e : items) if (!core::ChildrenOf(p, e.id).empty()) ed.collapsed.insert(e.id); };
        close(p.containers);
        close(p.obstacles);
        close(p.parts);
        if (p.has_robot) ed.collapsed.insert(kSelectRobot);
    }
}

}  // namespace

std::string HierarchyWarning(Editor& ed, const std::string& row, bool closed) {
    const auto& p = ed.project;
    std::string text;
    int more = 0;
    for (const auto& [id, problem] : Problems(ed)) {
        if (!core::FindEntity(p, id)) continue;
        if (id != row) {
            const bool inside = row == kSelectEnvironment ? !core::InRobot(p, id) : core::IsWithin(p, id, row);
            if (!closed || !inside) continue;
            if (!text.empty()) {
                ++more;
                continue;
            }
            const auto& name = NameOf(p, id);
            text = problem.find(name) == std::string::npos ? name + ": " + problem : problem;
        } else {
            more += !text.empty();
            text = problem;
        }
    }
    return more ? text + "\nAnd " + std::to_string(more) + " more inside." : text;
}

void SelectAll(Editor& ed) {
    std::vector<std::string> ids;
    for (const auto& row : BuildRows(ed)) if (!row.faded && core::FindEntity(ed.project, row.id)) ids.push_back(row.id);
    if (ids.empty()) return;
    ed.SelectSeveral(ids, ids.back());
    ed.revealed = ed.selected;  // the list stays where it is
}

void HandleSceneKeys(Editor& ed) {
    // The Esc that closed a menu is not for the scene. ImGui closes it before this runs.
    const bool menu = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (std::exchange(ed.menu_open, menu) || menu || ImGui::GetDragDropPayload()) return;
    const auto pressed = [](ImGuiKeyChord keys) { return ImGui::IsKeyChordPressed(keys); };
    if (pressed(ImGuiMod_Ctrl | ImGuiKey_X)) CutSelected(ed);
    if (pressed(ImGuiMod_Ctrl | ImGuiKey_C)) CopySelected(ed);
    if (pressed(ImGuiMod_Ctrl | ImGuiKey_V)) PasteCopied(ed);
    if (pressed(ImGuiMod_Ctrl | ImGuiKey_D)) DuplicateSelected(ed);
    if (pressed(ImGuiMod_Ctrl | ImGuiKey_G)) GroupSelected(ed);
    if (pressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_G)) UngroupSelected(ed);
    if (pressed(ImGuiMod_Ctrl | ImGuiKey_A)) SelectAll(ed);
    if (pressed(ImGuiKey_F2) && ed.Selection().size() == 1) StartRename(ed, ed.selected);
    if (pressed(ImGuiKey_Escape)) {
        if (!ed.cut.empty()) ed.cut.clear();
        else ed.Select(kSelectEnvironment);
    }
}

void RenderHierarchyPanel(Editor& ed) {
    auto& p = ed.project;
    PanelHeader("Hierarchy", p.name);
    const bool locked = ed.mode != StudioMode::Edit;  // look and select only
    if (locked) ed.renaming.clear();

    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + tokens::SpaceMd, ImGui::GetCursorPosY() + tokens::SpaceMd));
    char search[64] = {};
    ed.search.copy(search, sizeof(search) - 1);
    if (SearchInput("##search", "Search", search, sizeof(search), std::max(60.0f, ImGui::GetContentRegionAvail().x - tokens::SpaceMd))) ed.search = search;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(tokens::SpaceMd, tokens::SpaceMd));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 1));
    // The arrow keys select rows here, instead of moving ImGui's own focus.
    ImGui::BeginChild("##tree", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoNav);

    if (!locked && ed.renaming.empty() && !ImGui::GetIO().WantTextInput && ImGui::IsWindowFocused()) HandleTreeKeys(ed, BuildRows(ed));

    // A new selection, for example from the 3D view, opens the rows above it.
    const bool reveal = ed.selected != ed.revealed;
    if (reveal) {
        ed.revealed = ed.selected;
        for (const auto& id : ed.Selection()) {
            for (std::string at = core::ParentOf(p, id); !at.empty(); at = core::ParentOf(p, at)) ed.collapsed.erase(at);
            if (id != kSelectRobot) ed.collapsed.erase(core::InRobot(p, id) ? kSelectRobot : kSelectEnvironment);
        }
        if (ed.selected == kSelectTerrain) ed.collapsed.erase(kSelectEnvironment);
    }

    std::erase_if(ed.locked, [&](const auto& id) { return !core::FindEntity(p, id); });  // a new thing may get its id

    // Changes wait until every row is drawn.
    std::function<void()> action;
    bool rename_shown = false;
    const auto rows = BuildRows(ed);
    for (const HierarchyRow& row : rows) {
        ImGui::PushID(row.id.c_str());
        const bool renaming = ed.renaming == row.id;
        if (renaming) ImGui::SetNextItemAllowOverlap();
        const auto ref = core::FindEntity(p, row.id);
        const bool cut = std::any_of(ed.cut.begin(), ed.cut.end(), [&](const auto& id) { return core::IsWithin(p, row.id, id); });
        // Letting go of a drag over its own row is not a click.
        const bool hidden = ref && core::IsHidden(p, row.id), locked_here = ed.locked.contains(row.id);
        const std::string warning = renaming ? "" : HierarchyWarning(ed, row.id, row.arrow == FolderArrow::Closed);
        TreeRowProps look{.label = renaming ? "" : std::string_view(row.label), .depth = row.depth, .icon = row.icon, .color = row.color,
                          .selected = !ed.graph_focus && ed.IsSelected(row.id), .faded = row.faded || cut || hidden, .arrow = row.arrow,
                          .lines = row.lines, .warning = warning};
        if (ref && !renaming) {
            const bool self = core::HidesItself(p, row.id);
            if (ref->kind != EntityKind::Robot) look.hidden = SwitchOf(self, hidden, !locked);
            look.locked = SwitchOf(locked_here, ed.IsLocked(row.id), !locked);
            look.hidden_tip = look.hidden == RowSwitch::Off ? "Hide. It is then left out of Preview and training too"
                            : look.hidden == RowSwitch::On ? "Show" : self ? "Hidden" : "Hidden with what it is in";
            look.locked_tip = look.locked == RowSwitch::Off ? "Lock. It then cannot be clicked or moved in the 3D view"
                            : look.locked == RowSwitch::On ? "Unlock" : locked_here ? "Locked" : "Locked with what it is in";
        }
        const TreeRowClick click = HierarchyTreeRow("##row", look);
        const bool toggled = click == TreeRowClick::Arrow;
        if (click == TreeRowClick::Row && !ImGui::GetDragDropPayload()) {
            action = [&ed, &rows, id = row.id] {
                ClickRow(ed, rows, id);
                ed.revealed = ed.selected;
            };
        }
        if ((click == TreeRowClick::Hidden || click == TreeRowClick::Locked) && !ImGui::GetDragDropPayload()) {
            const bool lock = click == TreeRowClick::Locked;
            action = [&ed, id = row.id, lock, on = lock ? !locked_here : !core::HidesItself(p, row.id)] { SetSwitch(ed, id, lock, on); };
        }
        if (toggled && ed.search.empty() && !ed.collapsed.erase(row.id)) ed.collapsed.insert(row.id);
        if (reveal && ed.selected == row.id && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();

        if (ref && ref->kind != EntityKind::Robot && !renaming && !locked && ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(kEntityPayload, row.id.c_str(), row.id.size() + 1);
            const auto drag = CurrentDrag(ed);
            ImGui::TextUnformatted(drag && drag->ids.size() > 1 ? (std::to_string(drag->ids.size()) + " items").c_str() : row.label.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const auto drag = CurrentDrag(ed)) {
                const float f = (ImGui::GetIO().MousePos.y - a.y) / std::max(1.0f, b.y - a.y);
                if (const auto spot = FindDropSpot(p, row, *drag, f)) {
                    if (!drag->NewRobot()) DrawDropMark(*spot, row, a, b);
                    if (ImGui::AcceptDragDropPayload(drag->PayloadType(), ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                        action = [&ed, drag = *drag, spot = *spot] { Drop(ed, drag, spot); };
                    }
                } else {
                    ShowWhyNot(p, *drag, row.id);
                }
                // Resting on a closed row opens it, to reach what is inside.
                if (ed.drag_over != row.id) {
                    ed.drag_over = row.id;
                    ed.drag_over_since = ImGui::GetTime();
                } else if (row.arrow == FolderArrow::Closed && ImGui::GetTime() - ed.drag_over_since > 0.6) {
                    ed.collapsed.erase(row.id);
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (!locked) ContextMenu("##ctx", [&] {
            if (ref) {
                RowMenu(ed, row, action);
            } else {
                if (ed.selected != row.id) ed.Select(row.id);
                SpaceMenu(ed);
            }
        });
        if (renaming) {
            rename_shown = true;
            const ImVec2 next = ImGui::GetCursorScreenPos();
            const float x = a.x + HierarchyLabelOffset(row.depth) - 4;  // clear of the icon
            ImGui::SetCursorScreenPos(ImVec2(x, std::floor((a.y + b.y - ImGui::GetFrameHeight()) * 0.5f)));
            if (InlineRename("##rename", &ed.rename_text, &ed.rename_focus, std::max(60.0f, b.x - x))) {
                action = [&ed, id = row.id] {
                    ed.renaming.clear();
                    if (core::RenameEntity(ed.project, id, ed.rename_text)) ed.Changed();
                };
            }
            ImGui::SetCursorScreenPos(next);
        }
        ImGui::PopID();
    }
    if (rows.empty()) Text(TextVariant::Label, TextTone::Disabled, "Nothing has this name");
    if (!rename_shown) ed.renaming.clear();  // its row is gone or hidden
    // The empty space below the rows is the environment: click to select nothing, drop to add there.
    if (ImGui::InvisibleButton("##empty", ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), std::max(28.0f, ImGui::GetContentRegionAvail().y)))) {
        ed.Select(kSelectEnvironment);
        ed.revealed = kSelectEnvironment;
    }
    if (ImGui::BeginDragDropTarget()) {
        ed.drag_over.clear();
        if (const auto drag = CurrentDrag(ed); drag && drag->Fits(p, "")) {
            if (ImGui::AcceptDragDropPayload(drag->PayloadType())) action = [&ed, drag = *drag] { Drop(ed, drag, {}); };
        } else if (drag) {
            ShowWhyNot(p, *drag, "");
        }
        ImGui::EndDragDropTarget();
    }
    if (!locked) ContextMenu("##space", [&] {
        if (ed.selected != kSelectEnvironment) ed.Select(kSelectEnvironment);
        SpaceMenu(ed);
    });
    // Dragging near the top or bottom scrolls a long list.
    if (CurrentDrag(ed) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
        const float y = ImGui::GetIO().MousePos.y, top = ImGui::GetWindowPos().y, bottom = top + ImGui::GetWindowSize().y;
        const float step = 400.0f * ImGui::GetIO().DeltaTime;
        if (y < top + 24) ImGui::SetScrollY(ImGui::GetScrollY() - step);
        else if (y > bottom - 24) ImGui::SetScrollY(ImGui::GetScrollY() + step);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    if (action) action();
}

}  // namespace boron::studio
