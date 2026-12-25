#include "studio/panels/content_browser.h"
#include "studio/panels/hierarchy_panel.h"
#include "studio/panels/scene_panels.h"
#include "tests/hierarchy_helpers.h"
#include "tests/robot_helpers.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

using namespace boron;
using Ids = std::vector<std::string>;

namespace {

// The panel on its own, with a scene of boxes: rows are 0 Environment, 1 Terrain, then the boxes.
struct Fixture {
    tests::HeadlessUiHarness ui{ImVec2(300, 900)};
    studio::Editor ed{core::ProjectData{}};
    core::ProjectData& p = ed.project;
    ImGuiIO& io = ImGui::GetIO();
    Ids box;

    explicit Fixture(int boxes) {
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;  // as in the app
        io.ConfigMacOSXBehaviors = false;  // the same keys on every system
        for (int i = 0; i < boxes; ++i) box.push_back(core::AddObstacle(p, core::ProxyShape::Box, {static_cast<float>(3 * i), 0, 0}));
        ed.Changed();
        Settle();
    }
    void Frame() {
        ui.RunFrame([&] {
            if (!ImGui::GetIO().WantTextInput) studio::HandleSceneKeys(ed);
            studio::RenderHierarchyPanel(ed);
        });
    }
    void Settle() {
        for (int i = 0; i < 3; ++i) Frame();
        ed.TickHistory(false);
    }
    ImVec2 Row(int i, float f = 0.5f) { return ImVec2(170, tests::TreeTop() + static_cast<float>(i) * 28 + 27 * f); }
    void Hold(ImGuiKey mod, bool down) { if (mod != ImGuiKey_None) io.AddKeyEvent(mod, down); }
    void Mouse(ImVec2 at, int button, ImGuiKey mod = ImGuiKey_None) {
        Hold(mod, true);
        io.AddMousePosEvent(at.x, at.y);
        Frame();
        io.AddMouseButtonEvent(button, true);
        Frame();
        io.AddMouseButtonEvent(button, false);
        Frame();
        Hold(mod, false);
        Settle();
    }
    // The buttons at the right end of a row.
    void ClickEye(int row) { Mouse(ImVec2(tests::TreeArea().Max.x - 32, Row(row).y), 0); }
    void ClickLock(int row) { Mouse(ImVec2(tests::TreeArea().Max.x - 12, Row(row).y), 0); }
    void Click(int row, ImGuiKey mod = ImGuiKey_None) { Mouse(Row(row), 0, mod); }
    void Press(ImGuiKey key, ImGuiKey mod = ImGuiKey_None, ImGuiKey mod2 = ImGuiKey_None) {
        Hold(mod, true);
        Hold(mod2, true);
        io.AddKeyEvent(key, true);
        Frame();
        io.AddKeyEvent(key, false);
        Hold(mod, false);
        Hold(mod2, false);
        Settle();
    }
    void Drag(ImVec2 from, ImVec2 to) {
        io.AddMousePosEvent(from.x, from.y);
        Frame();
        io.AddMouseButtonEvent(0, true);
        Frame();
        io.AddMousePosEvent(from.x + 20, from.y);
        Frame();
        for (int i = 0; i < 2; ++i) {
            io.AddMousePosEvent(to.x, to.y);
            Frame();
        }
        io.AddMouseButtonEvent(0, false);
        Settle();
    }
    Ids Selected() { return core::InDisplayOrder(p, ed.Selection()); }
    size_t OpenMenus() { return static_cast<size_t>(ImGui::GetCurrentContext()->OpenPopupStack.Size); }
};

}  // namespace

TEST_CASE("Rows are selected with Cmd/Ctrl and Shift as in other editors") {
    Fixture f(5);
    f.Click(3);
    CHECK(f.Selected() == Ids{f.box[1]});
    f.Click(5, ImGuiMod_Ctrl);
    CHECK(f.Selected() == Ids{f.box[1], f.box[3]});
    CHECK(f.ed.selected == f.box[3]);
    f.Click(5, ImGuiMod_Ctrl);
    CHECK(f.Selected() == Ids{f.box[1]});

    // A range counts from the row clicked before it, however often it is changed.
    f.Click(5, ImGuiMod_Shift);
    CHECK(f.Selected() == Ids{f.box[1], f.box[2], f.box[3]});
    f.Click(2, ImGuiMod_Shift);
    CHECK(f.Selected() == Ids{f.box[0], f.box[1]});

    f.Press(ImGuiKey_A, ImGuiMod_Ctrl);
    CHECK(f.Selected() == f.box);
    f.Press(ImGuiKey_Escape);
    CHECK(f.Selected().empty());
    CHECK(f.ed.selected == studio::kSelectEnvironment);

    // The environment is never part of a group, and a plain click starts over.
    f.Click(2);
    f.Click(1, ImGuiMod_Ctrl);
    CHECK(f.ed.selected == studio::kSelectTerrain);
    CHECK(f.Selected().empty());
    f.Press(ImGuiKey_A, ImGuiMod_Ctrl);
    f.Click(4);
    CHECK(f.Selected() == Ids{f.box[2]});
}

TEST_CASE("Selected things that are gone no longer count") {
    Fixture f(3);
    f.ed.SelectSeveral(f.box, f.box[2]);
    core::RemoveEntity(f.p, f.box[0]);
    CHECK(f.ed.Selection() == Ids{f.box[1], f.box[2]});
    f.ed.selected = f.box[1];  // set directly, it is the only one
    CHECK(f.ed.Selection() == Ids{f.box[1]});
}

TEST_CASE("A selection is dragged as one, in one undo step") {
    Fixture f(4);
    const auto shelf = core::AddContainer(f.p, "");
    f.ed.Changed();
    f.Settle();
    f.Click(2);
    f.Click(4, ImGuiMod_Ctrl);
    f.Drag(f.Row(4), f.Row(6));  // onto the container
    CHECK(core::ChildrenOf(f.p, shelf) == Ids{f.box[0], f.box[2]});
    CHECK(f.Selected() == Ids{f.box[0], f.box[2]});
    f.ed.Undo();
    CHECK(core::ChildrenOf(f.p, shelf).empty());
    CHECK(core::ChildrenOf(f.p, "") == Ids{f.box[0], f.box[1], f.box[2], f.box[3], shelf});
    f.Settle();

    // A row that is not selected goes alone.
    f.Drag(f.Row(3), f.Row(6));
    CHECK(core::ChildrenOf(f.p, shelf) == Ids{f.box[1]});
    CHECK(f.Selected() == Ids{f.box[1]});
}

TEST_CASE("Keys duplicate, copy, cut, paste, group and delete the selection") {
    Fixture f(3);
    f.Click(2);
    f.Click(3, ImGuiMod_Shift);
    f.Press(ImGuiKey_D, ImGuiMod_Ctrl);
    CHECK(f.p.obstacles.size() == 5);
    const auto copies = f.Selected();
    REQUIRE(copies.size() == 2);
    CHECK(core::ChildrenOf(f.p, "") == Ids{f.box[0], copies[0], f.box[1], copies[1], f.box[2]});
    f.ed.Undo();
    CHECK(f.p.obstacles.size() == 3);
    f.Settle();

    f.Click(2);
    f.Click(3, ImGuiMod_Shift);
    f.Press(ImGuiKey_G, ImGuiMod_Ctrl);
    REQUIRE(f.p.containers.size() == 1);
    const std::string group = f.p.containers[0].id;
    CHECK(f.Selected() == Ids{group});
    CHECK(core::ChildrenOf(f.p, group) == Ids{f.box[0], f.box[1]});

    // Pasting again and again gives containers side by side.
    f.Press(ImGuiKey_C, ImGuiMod_Ctrl);
    f.Press(ImGuiKey_V, ImGuiMod_Ctrl);
    f.Press(ImGuiKey_V, ImGuiMod_Ctrl);
    CHECK(f.p.containers.size() == 3);
    for (const auto& c : f.p.containers) CHECK(c.parent_id.empty());
    f.ed.Undo();
    f.ed.Undo();
    CHECK(f.p.containers.size() == 1);

    // Cut things stay until they are pasted, here into the container.
    f.ed.Select(f.box[2]);
    f.Press(ImGuiKey_X, ImGuiMod_Ctrl);
    CHECK(f.p.obstacles.size() == 3);
    f.ed.Select(group);
    f.Press(ImGuiKey_V, ImGuiMod_Ctrl);
    CHECK(core::ChildrenOf(f.p, group) == f.box);
    CHECK(f.ed.cut.empty());
    CHECK(!studio::CanPasteHere(f.ed));

    f.ed.Select(group);
    f.Press(ImGuiKey_G, ImGuiMod_Ctrl, ImGuiMod_Shift);
    CHECK(f.p.containers.empty());
    CHECK(f.Selected() == f.box);
    studio::DeleteSelected(f.ed);
    CHECK(f.p.obstacles.empty());
    f.ed.TickHistory(false);
    f.ed.Undo();
    CHECK(f.p.obstacles.size() == 3);

    // Esc takes back a cut before it clears the selection.
    f.ed.Select(f.box[0]);
    f.Press(ImGuiKey_X, ImGuiMod_Ctrl);
    f.Press(ImGuiKey_Escape);
    CHECK(f.ed.cut.empty());
    CHECK(f.ed.selected == f.box[0]);
}

TEST_CASE("The robot cannot be copied, and taking several parts out asks first") {
    Fixture f(1);
    const auto body = tests::AddPart(f.p), wing = tests::AddPart(f.p, body), fin = tests::AddPart(f.p, body);
    core::AddEngine(f.p, core::EngineKind::Hinge, wing);
    f.ed.Changed();
    f.Settle();
    f.ed.SelectSeveral({f.box[0], core::kRobotId}, core::kRobotId);
    CHECK(!studio::CanCopySelected(f.ed));
    studio::DuplicateSelected(f.ed);
    studio::GroupSelected(f.ed);
    CHECK(f.p.obstacles.size() == 1);
    CHECK(f.p.containers.empty());

    studio::RequestMove(f.ed, {{wing, fin}, "", ""});
    REQUIRE(f.ed.pending_move);
    CHECK(f.p.parts.size() == 3);
    f.ed.pending_move.reset();
    studio::RequestMove(f.ed, {{fin}, "", ""});
    CHECK(!f.ed.pending_move);
    CHECK(f.p.parts.size() == 2);
}

TEST_CASE("Arrow keys walk the tree and F2 renames") {
    Fixture f(3);
    REQUIRE(core::MoveEntity(f.p, f.box[1], f.box[0]));
    f.ed.Changed();
    f.Settle();
    f.Click(2);
    f.Press(ImGuiKey_DownArrow);
    CHECK(f.ed.selected == f.box[1]);
    f.Press(ImGuiKey_LeftArrow);  // nothing to close, so it goes to the parent
    CHECK(f.ed.selected == f.box[0]);
    f.Press(ImGuiKey_LeftArrow);
    CHECK(f.ed.collapsed.contains(f.box[0]));
    f.Press(ImGuiKey_DownArrow);
    CHECK(f.ed.selected == f.box[2]);
    f.Press(ImGuiKey_UpArrow);
    f.Press(ImGuiKey_RightArrow);
    CHECK(!f.ed.collapsed.contains(f.box[0]));
    f.Press(ImGuiKey_RightArrow);
    CHECK(f.ed.selected == f.box[1]);
    f.Press(ImGuiKey_DownArrow, ImGuiMod_Shift);
    CHECK(f.Selected() == Ids{f.box[1], f.box[2]});

    f.Press(ImGuiKey_F2);  // only one can be renamed
    CHECK(f.ed.renaming.empty());
    f.Press(ImGuiKey_UpArrow);
    f.Press(ImGuiKey_F2);
    CHECK(f.ed.renaming == f.box[1]);
    REQUIRE(f.io.WantTextInput);
    f.io.AddInputCharactersUTF8("Ramp");
    f.Frame();
    f.Press(ImGuiKey_Enter);
    CHECK(f.p.obstacles[1].name == "Ramp");
}

TEST_CASE("Searching shows what matches and the rows above it") {
    Fixture f(4);
    REQUIRE(core::MoveEntity(f.p, f.box[2], f.box[1]));
    core::RenameEntity(f.p, f.box[2], "Left Wheel");
    core::RenameEntity(f.p, f.box[3], "wheel nut");
    f.ed.collapsed.insert(f.box[1]);
    f.ed.Changed();
    f.ed.search = "WHEEL";
    f.Settle();
    // Rows: 0 Environment, 1 the parent, 2 Left Wheel, 3 wheel nut.
    f.Click(2);
    CHECK(f.Selected() == Ids{f.box[2]});
    f.Click(3);
    CHECK(f.Selected() == Ids{f.box[3]});
    f.Press(ImGuiKey_A, ImGuiMod_Ctrl);
    CHECK(f.Selected() == Ids{f.box[2], f.box[3]});  // not the parent, which only leads there

    f.ed.search = "nothing like this";
    f.Settle();
    f.ed.search.clear();
    f.Settle();

    // Typing into the box filters.
    f.Mouse(ImVec2(100, tests::TreeTop() - 20), 0);
    REQUIRE(f.io.WantTextInput);
    f.io.AddInputCharactersUTF8("nut");
    f.Settle();
    CHECK(f.ed.search == "nut");
}

TEST_CASE("Right-clicking keeps a selection it hits, and the empty space has its own menu") {
    Fixture f(3);
    const auto shelf = core::AddContainer(f.p, "");
    REQUIRE(core::MoveEntity(f.p, f.box[2], shelf));
    f.ed.Changed();
    f.Settle();
    const auto close = [&] {
        f.Press(ImGuiKey_Escape);
        CHECK(f.OpenMenus() == 0);
    };
    f.ed.SelectSeveral({f.box[0], f.box[1]}, f.box[1]);
    f.Settle();
    f.Mouse(f.Row(2), 1);
    CHECK(f.OpenMenus() == 1);
    CHECK(f.Selected() == Ids{f.box[0], f.box[1]});
    close();
    CHECK(f.Selected() == Ids{f.box[0], f.box[1]});  // Esc closed the menu, nothing more
    f.Mouse(f.Row(4), 1);
    CHECK(f.Selected() == Ids{shelf});
    close();

    f.Mouse(ImVec2(170, 800), 1);
    REQUIRE(f.OpenMenus() == 1);
    CHECK(f.ed.selected == studio::kSelectEnvironment);
    // Collapse All is its last entry.
    const ImGuiWindow* menu = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
    f.Mouse(ImVec2(menu->Pos.x + 20, menu->Pos.y + menu->Size.y - studio::ui::tokens::SpaceSm - 6), 0);
    CHECK(f.ed.collapsed.contains(shelf));
    CHECK(f.OpenMenus() == 0);
}

TEST_CASE("The Inspector sums up several and draws without changing them") {
    Fixture f(3);
    tests::AddPart(f.p);
    f.ed.SelectSeveral(f.box, f.box[0]);
    const uint64_t revision = f.ed.Revision();
    for (int i = 0; i < 2; ++i) f.ui.RunFrame([&] { studio::RenderDetailsPanel(f.ed); });
    CHECK(f.ed.Revision() == revision);
    CHECK(f.ed.Selection().size() == 3);
}

TEST_CASE("An edit reaches the other side of a pair, unless both are selected") {
    Fixture f(0);
    const auto body = tests::AddPart(f.p), left = tests::AddPart(f.p, body);
    core::FindPart(f.p, left)->transform.pos = {0, 0.5f, 0};
    const auto right = core::MirrorEntity(f.p, left, 1);
    const auto y = [&](const std::string& id) { return core::FindPart(f.p, id)->transform.pos[1]; };

    core::FindPart(f.p, left)->transform.pos[1] = 0.8f;
    f.ed.SelectSeveral({left, right}, left);
    studio::EntityEdited(f.ed);
    CHECK(y(right) == doctest::Approx(-0.5));
    f.ed.Select(left);
    studio::EntityEdited(f.ed);
    CHECK(y(right) == doctest::Approx(-0.8));
}

TEST_CASE("The eye hides a row or everything that is selected, and Undo takes it back") {
    Fixture f(4);
    f.Click(5);
    f.ClickEye(2);
    CHECK(f.p.obstacles[0].hidden);
    CHECK(f.Selected() == Ids{f.box[3]});  // the selection stays
    CHECK(f.ed.Dirty());
    f.ed.Undo();
    f.Settle();
    CHECK_FALSE(core::AnyHidden(f.p));

    f.Click(2);
    f.Click(4, ImGuiMod_Shift);
    f.ClickEye(3);
    for (int i = 0; i < 4; ++i) CHECK(core::IsHidden(f.p, f.box[static_cast<size_t>(i)]) == (i < 3));
    CHECK(f.Selected().size() == 3);
    f.ClickEye(3);
    CHECK_FALSE(core::AnyHidden(f.p));

    // Something in a hidden row is shown again with that row, not by itself.
    const auto shelf = core::AddContainer(f.p, "");
    REQUIRE(core::MoveEntity(f.p, f.box[0], shelf));
    f.ed.Changed();
    f.Settle();  // 2-4 boxes, 5 shelf, 6 the first box
    f.ClickEye(5);
    CHECK(core::IsHidden(f.p, f.box[0]));
    const auto selected = f.ed.selected;
    f.ClickEye(6);
    CHECK_FALSE(core::HidesItself(f.p, f.box[0]));
    CHECK(f.ed.selected == selected);

    // The environment and the terrain have no buttons, and Preview changes nothing.
    f.ClickEye(1);
    CHECK(f.ed.selected == studio::kSelectTerrain);
    f.ed.mode = studio::ui::StudioMode::Preview;
    f.Settle();
    f.ClickEye(5);
    CHECK(core::HidesItself(f.p, shelf));
    f.ClickEye(2);
    CHECK_FALSE(core::HidesItself(f.p, f.box[1]));
}

TEST_CASE("The robot can be locked but not hidden") {
    Fixture f(1);
    const auto body = tests::AddPart(f.p);
    f.ed.Changed();
    f.Settle();  // 3 Robot, 4 its part
    f.ClickEye(3);
    CHECK_FALSE(core::AnyHidden(f.p));
    f.ClickLock(3);
    CHECK(f.ed.locked == std::set<std::string>{studio::kSelectRobot});
    CHECK(f.ed.IsLocked(body));
    f.ClickEye(4);
    CHECK(core::HidesItself(f.p, body));
}

TEST_CASE("The lock is no change to the project, and rows can still be selected") {
    Fixture f(3);
    const uint64_t revision = f.ed.Revision();
    f.Click(2);
    f.Click(3, ImGuiMod_Shift);
    f.ClickLock(2);
    CHECK(f.ed.locked == std::set<std::string>{f.box[0], f.box[1]});
    CHECK(f.ed.Revision() == revision);
    f.Click(4);
    f.Click(2);
    CHECK(f.Selected() == Ids{f.box[0]});
    f.ClickLock(2);
    CHECK(f.ed.locked == std::set<std::string>{f.box[1]});
    // A new thing may get the id of a deleted one.
    f.Click(3);
    studio::DeleteSelected(f.ed);
    f.Settle();
    CHECK(f.ed.locked.empty());
}

TEST_CASE("Rows with a problem say so, also when they are in a closed one") {
    Fixture f(2);
    const auto shelf = core::AddContainer(f.p, "");
    REQUIRE(core::MoveEntity(f.p, f.box[0], shelf));
    f.p.obstacles[0].glb_relpath = "assets/gone.glb";
    f.p.project_dir = "/nowhere";
    f.ed.Changed();
    f.Settle();
    REQUIRE(f.ed.problems.by_id.contains(f.box[0]));
    CHECK(f.ed.problems.by_id[f.box[0]] == "The model file assets/gone.glb is missing.");
    CHECK(f.ed.problems.by_id.size() == 1);
    const auto row = [&](const std::string& id, studio::ui::FolderArrow arrow) { return studio::HierarchyWarning(f.ed, id, arrow == studio::ui::FolderArrow::Closed); };
    using studio::ui::FolderArrow;
    CHECK(row(f.box[0], FolderArrow::None).find("gone.glb") != std::string::npos);
    CHECK(row(shelf, FolderArrow::Open).empty());
    CHECK(row(shelf, FolderArrow::Closed) == f.p.obstacles[0].name + ": The model file assets/gone.glb is missing.");
    CHECK(row(studio::kSelectEnvironment, FolderArrow::Closed).find("gone.glb") != std::string::npos);
    CHECK(row(f.box[1], FolderArrow::None).empty());

    // A part without weight stops the simulation. Hidden, it is left out.
    const auto body = tests::AddPart(f.p);
    f.p.parts[0].mass = 0;
    f.ed.Changed();
    CHECK(row(studio::kSelectRobot, FolderArrow::Closed).find("has no weight") != std::string::npos);
    core::SetHidden(f.p, Ids{body}, true);
    f.ed.Changed();
    CHECK(row(body, FolderArrow::None).empty());
    f.p.obstacles[0].glb_relpath.clear();
    f.ed.Changed();
    CHECK(row(f.box[0], FolderArrow::None).empty());
}
