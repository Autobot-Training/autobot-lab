#include "studio/ui/components.h"
#include "studio/ui/icons.h"
#include "studio/ui/typography.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

#include <array>
#include <string_view>
#include <utility>

using namespace boron::studio::ui;
using boron::tests::HeadlessUiHarness;

TEST_CASE("Typography primitives render all variants and tones without stack leaks") {
    HeadlessUiHarness ui;

    CHECK(ToUppercaseAscii("Sensor - Doppler_Radar") == "SENSOR - DOPPLER_RADAR");

    for (int wt : {400, 500, 600, 700}) {
        SetChromeConfig({.ue4_bevel_enabled = true, .button_font_weight = wt});
        ui.RunFrame([&] {
            Text(TextVariant::HeadingLg, "Recent Projects (1 Project = 1 Scene)");
            Text(TextVariant::HeadingSm, "RC Plane Forest A-to-B");
            Text(TextVariant::CardTitle, "Sensor - Doppler_Radar");
            Text(TextVariant::Control, "Compile to PyTorch");
            Text(TextVariant::Body, "Recent Projects");
            Text(TextVariant::TreeItem, "Doppler_Radar");
            Text(TextVariant::Label, "Max Range");
            Text(TextVariant::MonoChip, "+742.5");
            Text(TextVariant::MonoValue, "18,640 steps/sec");
            Text(TextVariant::MonoCode, "def forward(self, x):");
            KeyValueReadout("Reward:", "+742.5", tokens::Success);
        });
        CHECK(ui.TotalRenderedVertices() > 0);
    }
}

TEST_CASE("UE4 Slate Buttons handle variants, bevel toggle, clicks, and disabled guard") {
    HeadlessUiHarness ui;

    SUBCASE("All button variants render cleanly in both UE4 Bevel ON and OFF modes") {
        for (bool bevel : {true, false}) {
            SetChromeConfig({.ue4_bevel_enabled = bevel, .button_font_weight = 600});
            ui.RunFrame([&] {
                Button("Secondary", {.variant = ButtonVariant::Secondary});
                Button("Primary",   {.variant = ButtonVariant::Primary});
                Button("Success",   {.variant = ButtonVariant::Success});
                Button("Warning",   {.variant = ButtonVariant::Warning});
                Button("Danger",    {.variant = ButtonVariant::Danger});
                Button("ToggleOn",  {.variant = ButtonVariant::ToggleOn});
                Button("Ghost",     {.variant = ButtonVariant::Ghost});
                Button("Small##sm", {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm});
            });
            CHECK(ui.TotalRenderedVertices() > 50);
        }
    }

    SUBCASE("Enabled button fires on click while disabled button blocks clicks") {
        ImVec2 enabled_center{};
        ImVec2 disabled_center{};
        int enabled_clicks = 0;
        int disabled_clicks = 0;

        auto render = [&] {
            if (Button("Compile##en", {.variant = ButtonVariant::Primary, .width = 120.0f, .height = 28.0f})) {
                ++enabled_clicks;
            }
            enabled_center = ImVec2(
                (ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f,
                (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);

            if (Button("Locked##dis", {.variant = ButtonVariant::Primary, .disabled = true, .width = 120.0f, .height = 28.0f})) {
                ++disabled_clicks;
            }
            disabled_center = ImVec2(
                (ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f,
                (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
        };

        ui.RunFrame(render);
        ui.ClickAt(enabled_center, render);
        CHECK(enabled_clicks == 1);

        ui.ClickAt(disabled_center, render);
        CHECK(disabled_clicks == 0);
    }

    SUBCASE("ButtonGrid lays out rows of equal buttons and says which was clicked") {
        int clicked = -1;
        ImVec2 last_min{}, last_max{};
        const auto render = [&] {
            if (const int c = ButtonGrid("grid", std::array{"Forward", "Left", "Up", "Back", "Right", "Down"}, 3, 1); c >= 0) clicked = c;
            last_min = ImGui::GetItemRectMin();
            last_max = ImGui::GetItemRectMax();
        };
        ui.RunFrame(render);
        ui.ClickAt(ImVec2((last_min.x + last_max.x) * 0.5f, (last_min.y + last_max.y) * 0.5f), render);
        CHECK(clicked == 5);
        ui.ClickAt(ImVec2(last_min.x - 20, last_min.y - 10), render);  // the one before the last, a row higher
        CHECK(clicked == 1);
    }

    SUBCASE("Foldout is closed at first, and a click opens and closes it") {
        bool open = true;
        ImVec2 title{};
        const auto render = [&] {
            open = Foldout("fold", "Seen from the part");
            title = ImVec2(ImGui::GetItemRectMin().x + 20, ImGui::GetItemRectMin().y + 5);
        };
        ui.RunFrame(render);
        CHECK_FALSE(open);
        ui.ClickAt(title, render);
        CHECK(open);
        ui.RunFrame(render);
        CHECK(open);
        ui.ClickAt(title, render);
        CHECK_FALSE(open);
    }

    SUBCASE("ToggleButton flips state and ToolButton enforces exact 28x26 pixel geometry") {
        bool bevel_toggle = true;
        ImVec2 toggle_center{};
        ImVec2 tool_size{};

        auto render = [&] {
            ToggleButton("UE4 Bevel", &bevel_toggle, ButtonSize::Sm);
            toggle_center = ImVec2(
                (ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f,
                (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);

            ToolButton("move_tool", "M", true, "Move");
            tool_size = ImGui::GetItemRectSize();
        };

        ui.RunFrame(render);
        CHECK(tool_size.x == doctest::Approx(tokens::ToolBtnWidth));
        CHECK(tool_size.y == doctest::Approx(tokens::ToolBtnHeight));

        ui.ClickAt(toggle_center, render);
        CHECK(bevel_toggle == false);
    }
}

TEST_CASE("ModePills, FilterPills, and GeomGroupMaskRow transition state on click") {
    HeadlessUiHarness ui;

    SUBCASE("ModePills switches between Edit, Preview, and Train") {
        StudioMode mode = StudioMode::Edit;
        ImVec2 pills_min{};
        ImVec2 pills_max{};

        auto render = [&] {
            ModePills("top_modes", &mode);
            pills_min = ImGui::GetItemRectMin();
            pills_max = ImGui::GetItemRectMax();
        };

        ui.RunFrame(render);
        const float y_mid = (pills_min.y + pills_max.y) * 0.5f;
        const float width = pills_max.x - pills_min.x;

        // Click middle segment (PREVIEW)
        ui.ClickAt(ImVec2(pills_min.x + width * 0.50f, y_mid), render);
        CHECK(mode == StudioMode::Preview);

        // Click right segment (TRAIN)
        ui.ClickAt(ImVec2(pills_min.x + width * 0.88f, y_mid), render);
        CHECK(mode == StudioMode::Train);
    }

    SUBCASE("FilterPills switches active filter tab") {
        static constexpr std::array<std::string_view, 3> kTabs = {"All", "Local", "Imported"};
        int active_tab = 0;
        ImVec2 bar_min{};
        ImVec2 bar_max{};

        auto render = [&] {
            FilterPills("hub_filters", kTabs, &active_tab);
            bar_min = ImGui::GetItemRectMin();
            bar_max = ImGui::GetItemRectMax();
        };

        ui.RunFrame(render);
        ui.ClickAt(ImVec2(bar_max.x - 18.0f, (bar_min.y + bar_max.y) * 0.5f), render);
        CHECK(active_tab == 2);
    }

    SUBCASE("GeomGroupMaskRow toggles individual collision layer bits") {
        uint32_t mask = 0b00111u;  // bits 0, 1, 2 active (matches HTML Frame 2 default)
        ImVec2 row_pos{};

        auto render = [&] {
            row_pos = ImGui::GetCursorScreenPos();
            GeomGroupMaskRow("sensor_mask", &mask, 5, 200.0f);
        };

        ui.RunFrame(render);
        // Bit 3 button sits around 70% across the 200px row
        ui.ClickAt(ImVec2(row_pos.x + 140.0f, row_pos.y + 11.0f), render);
        CHECK((mask & (1u << 3u)) != 0u);

        // Bit 0 button sits near left edge
        ui.ClickAt(ImVec2(row_pos.x + 15.0f, row_pos.y + 11.0f), render);
        CHECK((mask & 1u) == 0u);
    }
}

TEST_CASE("Cards, Panels, Inspector Sliders, Scrubber, Modals, and Toasts work end-to-end") {
    HeadlessUiHarness ui;

    SUBCASE("PanelHeader, AssetTile, HierarchyTreeRow, Chips, and StatusBar match exact heights") {
        ImVec2 hdr_sz{};
        ImVec2 tile_sz{};
        ImVec2 lock_sz{};
        ImVec2 sb_sz{};

        ui.RunFrame([&] {
            PanelHeader("Inspector", "", std::make_pair(std::string_view("Doppler_Radar"), ChipTone::Teal));
            hdr_sz = ImGui::GetItemRectSize();

            for (ChipTone tone : {ChipTone::Neutral, ChipTone::Blue, ChipTone::Teal, ChipTone::Green,
                                  ChipTone::Amber, ChipTone::Red, ChipTone::Purple, ChipTone::Orange}) {
                Chip("+742.5", tone);
                ImGui::SameLine();
            }
            ImGui::NewLine();

            HubNavItem("nav_recent", "Recent Projects", true);
            HierarchyTreeRow("tree_0", {.label = "Environment", .icon = "world", .color = tokens::GroupFrozenBorder});
            HierarchyTreeRow("tree_2", {.label = "Doppler_Radar", .depth = 2, .icon = "radar", .color = tokens::NodeInputsPin, .selected = true});
            HierarchyTreeRow("tree_3", {.label = "Fuselage", .depth = 1, .icon = "cube", .faded = true, .arrow = FolderArrow::Open});

            AssetTile("tile_plane", AssetIcon::Mesh, tokens::Accent, "RC_Plane_With_A_Very_Long_Name.glb", "Mesh", true);
            tile_sz = ImGui::GetItemRectSize();

            BlueprintPinDot(tokens::NodeInputsPin, false);
            BlueprintPinDot(tokens::NodeCustomPin, true);
            Notice(NoticeTone::Warning, "16 instances are more than this computer can run at the same moment");
            Notice(NoticeTone::Ok, "OK: Dummy tensor torch.zeros(1, 64) -> [1, 64]");
            Notice(NoticeTone::Error, "Line 12 Shape Error: expected [1, 64], got [1, 32]");

            TrainLockBanner("Scene Editing Locked During Training");
            lock_sz = ImGui::GetItemRectSize();

            static constexpr std::array<std::pair<std::string_view, std::string_view>, 2> kLeft = {{
                {"Environment", "Forest A-to-B"},
                {"Trainer", "PyTorch CPU"},
            }};
            static constexpr std::array<StatusBarRightItem, 2> kRight = {{
                {"Reward", "+742.5", tokens::Success},
                {"Crashes", "18", tokens::Danger},
            }};
            StatusBar(kLeft, kRight);
            sb_sz = ImGui::GetItemRectSize();
        });

        CHECK(hdr_sz.y  == doctest::Approx(tokens::PanelHeaderHeight));
        CHECK(tile_sz.x == doctest::Approx(tokens::AssetTileMinWidth));
        CHECK(tile_sz.y == doctest::Approx(tokens::AssetTileHeight));
        CHECK(lock_sz.y == doctest::Approx(tokens::TrainBannerHeight));
        CHECK(sb_sz.y   == doctest::Approx(tokens::StatusBarHeight));
    }

    SUBCASE("PropertyNumber and ScrubberTrack update values accurately on mouse interaction") {
        float max_range = 20.0f;
        int scrub_step = 10;
        ImVec2 slider_min{}, slider_max{};
        ImVec2 scrub_min{}, scrub_max{};

        auto render = [&] {
            CardBox("sensor_card", "Sensor - Doppler_Radar", [&] {
                PropertyNumber("max_range", "Max Range", &max_range, {.max = 500, .slider_max = 100, .unit = "m"});
                slider_min = ImGui::GetItemRectMin();
                slider_max = ImGui::GetItemRectMax();
            });

            ScrubberTrack("episode_scrub", &scrub_step, 128, false);
            scrub_min = ImGui::GetItemRectMin();
            scrub_max = ImGui::GetItemRectMax();
        };

        ui.RunFrame(render);

        // Drag slider to near its right end
        const float slider_y = (slider_min.y + slider_max.y) * 0.5f;
        ui.DragMouse(
            ImVec2(slider_min.x + 110.0f, slider_y),
            ImVec2(slider_max.x - 95.0f, slider_y),
            render);
        CHECK(max_range > 70.0f);

        // Click exact midpoint of ScrubberTrack -> step ~64 / 128
        ui.ClickAt(
            ImVec2((scrub_min.x + scrub_max.x) * 0.5f, (scrub_min.y + scrub_max.y) * 0.5f),
            render);
        CHECK(scrub_step >= 62);
        CHECK(scrub_step <= 66);
    }

    SUBCASE("ModalCard and ToastManager lifecycle operate cleanly") {
        bool modal_open = true;
        ToastManager toast;
        toast.Show("Compiled BlueprintPolicy(nn.Module)", 0.5f);
        CHECK(toast.IsVisible());

        ui.RunFrame([&] {
            ModalCard("export_modal", "Project Package, Export & Reuse", &modal_open, 520.0f,
                [&] { Text(TextVariant::Body, "Export portable .brn archive"); },
                [&] { Chip("Package Valid", ChipTone::Green); });
            toast.Render(0.1f);
        });
        CHECK(toast.IsVisible());

        ui.RunFrame([&] {
            toast.Render(0.6f);
        });
        CHECK(!toast.IsVisible());
    }
}

TEST_CASE("Esc closes a modal, but first what is open or edited in it") {
    HeadlessUiHarness ui(ImVec2(800, 600));
    bool open = true, menu = false, menu_open = false;
    char text[32] = "";
    ImVec2 field;
    const auto frame = [&] {
        ui.RunFrame([&] {
            ModalCard("##esc", "Title", &open, 400, [&] {
                TextField("##field", "", text, sizeof(text), 200);
                field = ImVec2((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) / 2, (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) / 2);
                if (std::exchange(menu, false)) ImGui::OpenPopup("menu");
                menu_open = ImGui::BeginPopup("menu");
                if (menu_open) {
                    ImGui::TextUnformatted("One");
                    ImGui::EndPopup();
                }
            }, {});
        });
    };
    const auto escape = [&] {
        for (const bool down : {true, false}) {
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, down);
            frame();
        }
        frame();
    };
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;  // as in the app
    for (int i = 0; i < 3; ++i) frame();

    menu = true;
    for (int i = 0; i < 3; ++i) frame();
    REQUIRE(menu_open);
    escape();
    CHECK_FALSE(menu_open);
    CHECK(open);

    ImGui::GetIO().AddMousePosEvent(field.x, field.y);
    frame();
    for (const bool down : {true, false}) {
        ImGui::GetIO().AddMouseButtonEvent(0, down);
        frame();
    }
    REQUIRE(ImGui::IsAnyItemActive());
    escape();
    CHECK(open);
    escape();
    CHECK_FALSE(open);
}

TEST_CASE("Every asset type has an icon that draws something") {
    HeadlessUiHarness ui(ImVec2(400, 300));
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    ImGui::GetIO().Fonts->GetTexDataAsAlpha8(&px, &w, &h);
    for (int i = 0; i <= static_cast<int>(AssetIcon::Robot); ++i) {
        const auto name = AssetIconName(static_cast<AssetIcon>(i));
        CAPTURE(name);
        REQUIRE(HasIcon(name));
        ImVec2 a, b;
        ui.RunFrame([&] {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            DrawIcon(dl, name, {100, 100}, kIconSize, tokens::Accent);
            a = dl->VtxBuffer[dl->VtxBuffer.Size - 4].uv;
            b = dl->VtxBuffer[dl->VtxBuffer.Size - 2].uv;
        });
        int inked = 0;
        for (int y = static_cast<int>(a.y * h); y < static_cast<int>(b.y * h); ++y) {
            for (int x = static_cast<int>(a.x * w); x < static_cast<int>(b.x * w); ++x) inked += px[y * w + x] > 128;
        }
        CHECK(inked > 40);
        CHECK(inked < 500);
    }
    for (const char* name : {"eye", "eye-off", "lock", "lock-open", "alert-triangle"}) CHECK(HasIcon(name));  // of hierarchy rows
    CHECK(!HasIcon("no-such-icon"));
}

TEST_CASE("Menus open from the menu bar and by right-click") {
    HeadlessUiHarness ui;
    auto& io = ImGui::GetIO();
    ImVec2 file{}, edit{}, target{}, item{};
    int saved = 0, undone = 0, removed = 0, inner = 0;
    ImVec2 more, inside;
    std::string shown;
    const auto centre = [] {
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        return ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    };
    // The button's place is known before its menu is drawn, so take it from the cursor.
    const auto menu = [&](const char* label, ImVec2& at, const std::function<void()>& items) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        at = ImVec2(p.x + 8, p.y + 8);
        MenuBarMenu(label, items);
        ImGui::SameLine(0, 0);
    };
    const auto render = [&] {
        shown.clear();
        menu("File", file, [&] {
            shown = "File";
            if (MenuItem("Save")) ++saved;
            item = centre();
        });
        menu("Edit", edit, [&] {
            shown = "Edit";
            if (MenuItem("Undo", {.shortcut = "Z", .disabled = true})) ++undone;
            item = centre();
        });
        ImGui::NewLine();
        ImGui::Button("Card", ImVec2(200, 60));
        target = centre();
        ContextMenu("##card", [&] {
            shown = "Card";
            if (MenuItem("Remove")) ++removed;
            item = centre();
            SubMenu("Off", [&] { FAIL("A disabled menu cannot open"); }, true);
            SubMenu("More", [&] {
                shown = "More";
                if (MenuItem("Inner")) ++inner;
                inside = centre();
            });
            more = centre();
        });
    };
    ui.RunFrame(render);
    ui.ClickAt(file, render);
    ui.RunFrame(render);
    CHECK(shown == "File");
    ui.ClickAt(item, render);
    CHECK(saved == 1);
    ui.RunFrame(render);
    CHECK(shown.empty());

    // With one menu open, hovering the next one switches to it. Its only entry is disabled.
    ui.ClickAt(file, render);
    io.AddMousePosEvent(edit.x, edit.y);
    ui.RunFrame(render);
    ui.RunFrame(render);
    CHECK(shown == "Edit");
    ui.ClickAt(item, render);
    CHECK(undone == 0);
    ui.ClickAt(ImVec2(900, 600), render);
    ui.RunFrame(render);
    CHECK(shown.empty());

    io.AddMousePosEvent(target.x, target.y);
    ui.RunFrame(render);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    ui.RunFrame(render);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ui.RunFrame(render);
    ui.RunFrame(render);
    CHECK(shown == "Card");
    ui.ClickAt(item, render);
    CHECK(removed == 1);

    // A menu inside the menu opens beside it.
    io.AddMousePosEvent(target.x, target.y);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    ui.RunFrame(render);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    for (int i = 0; i < 3; ++i) ui.RunFrame(render);
    ui.ClickAt(more, render);
    for (int i = 0; i < 3; ++i) ui.RunFrame(render);
    CHECK(shown == "More");
    CHECK(inside.x > more.x);
    ui.ClickAt(inside, render);
    CHECK(inner == 1);
    ui.RunFrame(render);
    CHECK(shown.empty());
}

TEST_CASE("DrawBar, TextField and BlueprintNode") {
    HeadlessUiHarness ui;

    SUBCASE("A bar fills the width and centers its controls") {
        ui.RunFrame([&] {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            const BarArea bar = DrawBar(tokens::BlueprintBarHeight);
            CHECK(bar.width == width);
            CHECK(bar.Right() == at.x + width);
            CHECK(bar.CenterY(18) == at.y + 10);
            CHECK(bar.Below().y == at.y + tokens::BlueprintBarHeight);
        });
    }

    SUBCASE("The brand sits at the left of the bar and grows by the version") {
        ui.RunFrame([&] {
            const BarArea bar = DrawBar(tokens::MenuBarHeight);
            const float logo_end = AppBrand(bar);
            CHECK(logo_end == bar.min.x + tokens::SpaceLg + 24);
            CHECK(AppBrand(bar, "0.1.0") == logo_end + tokens::SpaceMd + MeasureText(TextVariant::MonoValue, "v0.1.0").x);
        });
    }

    SUBCASE("Typing changes the text field's buffer") {
        char text[32] = "";
        ImVec2 centre{};
        const auto render = [&] {
            TextField("##name", "Name", text, sizeof(text), 200);
            centre = ImVec2(ImGui::GetItemRectMin().x + 20, ImGui::GetItemRectMin().y + 8);
        };
        ui.RunFrame(render);
        ui.ClickAt(centre, render);
        ImGui::GetIO().AddInputCharactersUTF8("Rover");
        ui.RunFrame(render);
        ui.RunFrame(render);
        CHECK(std::string(text) == "Rover");
    }

    SUBCASE("A node reports its pins on the edges and grows with its text") {
        const std::vector<BlueprintNodeRow> rows = {{"[27] > [64]", true, true}, {"a note"}, {"rest [2]", false, true}};
        std::vector<std::pair<size_t, bool>> pins;
        ImVec2 small{}, large{};
        const auto render = [&] {
            pins.clear();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            BlueprintNode({.title = "Linear", .size = "[64]", .rows = rows}, [&](size_t row, bool input, ImVec2 a, ImVec2 b) {
                pins.emplace_back(row, input);
                CHECK((input ? a.x < at.x + 20 : b.x > at.x + 90));
            });
            small = ImGui::GetItemRectSize();
            BlueprintNode({.title = "A much longer title for this node", .size = "[4096]"});
            large = ImGui::GetItemRectSize();
        };
        ui.RunFrame(render);
        CHECK(pins == std::vector<std::pair<size_t, bool>>{{0, true}, {0, false}, {2, false}});
        CHECK(large.x > small.x);
        CHECK(small.y > large.y);
    }
}

TEST_CASE("SearchMenu filters by name and description and picks with the keyboard or mouse") {
    HeadlessUiHarness ui;
    auto& io = ImGui::GetIO();
    static constexpr SearchMenuItem kItems[] = {
        {"Linear", "LAYERS", "Learned weights"}, {"SiLU", "ACTIVATIONS", "Smooth version of ReLU"}, {"ReLU", "ACTIVATIONS", "No negative values"}};
    SearchMenuState state;
    int picked = -1;
    bool open = true, shown = false;
    ImVec2 at{};
    const auto render = [&] {
        if (std::exchange(open, false)) ImGui::OpenPopup("##menu");
        shown = false;
        MenuPopup("##menu", [&] {
            shown = true;
            at = ImGui::GetCursorScreenPos();
            if (const int i = SearchMenu("Search...", kItems, &state); i >= 0) picked = i;
        });
    };
    const auto frames = [&](int n) { for (int i = 0; i < n; ++i) ui.RunFrame(render); };
    const auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frames(1);
        io.AddKeyEvent(key, false);
        frames(2);
    };
    frames(3);
    REQUIRE(shown);

    SUBCASE("Enter picks the item whose name matches, before one that only mentions it") {
        io.AddInputCharactersUTF8("relu");
        frames(2);
        CHECK(std::string(state.text) == "relu");
        press(ImGuiKey_Enter);
        CHECK(picked == 2);
        CHECK(!shown);
    }
    SUBCASE("The arrow keys move through the list") {
        press(ImGuiKey_DownArrow);
        press(ImGuiKey_DownArrow);
        press(ImGuiKey_UpArrow);
        press(ImGuiKey_Enter);
        CHECK(picked == 1);
    }
    SUBCASE("A click picks") {
        ui.ClickAt(ImVec2(at.x + 30, at.y + ImGui::GetFrameHeight() + 45), render);
        CHECK(picked == 0);
    }
    SUBCASE("Nothing matches, and Escape closes") {
        io.AddInputCharactersUTF8("zzz");
        frames(2);
        press(ImGuiKey_Enter);
        CHECK(picked == -1);
        press(ImGuiKey_Escape);
        CHECK(!shown);
    }
}

TEST_CASE("A long validation message wraps") {
    HeadlessUiHarness ui(ImVec2(260, 400));
    float one = 0, many = 0;
    ui.RunFrame([&] {
        Notice(NoticeTone::Error, "Short");
        one = ImGui::GetItemRectSize().y;
        Notice(NoticeTone::Error, "All inputs must have the same size (now 21, 3, 64, 128)");
        many = ImGui::GetItemRectSize().y;
    });
    CHECK(many > one + 8);
}

TEST_CASE("Number fields take typed values and keep them inside the limits") {
    HeadlessUiHarness ui(ImVec2(300, 300));
    auto& io = ImGui::GetIO();
    int whole = 64;
    float fraction = 0.1f;
    ImVec2 first{}, second{};
    const auto render = [&] {
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - 20;
        first = ImVec2(right, ImGui::GetCursorScreenPos().y + 8);
        PropertyNumber("out", "Outputs", &whole, {.min = 1, .max = 4096});
        second = ImVec2(right, ImGui::GetCursorScreenPos().y + 8);
        PropertyNumber("p", "Probability", &fraction, {.max = 0.9, .slider_max = 0.9});
    };
    const auto type = [&](ImVec2 at, const char* text) {
        ui.ClickAt(at, render);
        io.AddInputCharactersUTF8(text);
        ui.RunFrame(render);
        ui.RunFrame(render);
    };
    const auto enter = [&] {
        for (const bool down : {true, false}) {
            io.AddKeyEvent(ImGuiKey_Enter, down);
            ui.RunFrame(render);
            ui.RunFrame(render);
        }
    };
    ui.RunFrame(render);
    type(first, "128");
    CHECK(whole == 128);
    enter();
    CHECK(whole == 128);
    type(first, "99999");
    enter();
    CHECK(whole == 4096);
    type(first, "0");
    enter();
    CHECK(whole == 1);
    type(first, "abc");
    enter();
    CHECK(whole == 1);
    type(second, "0.25");
    enter();
    CHECK(fraction == doctest::Approx(0.25));
    type(second, "7");
    enter();
    CHECK(fraction == doctest::Approx(0.9));
}

TEST_CASE("A node can have a pin in its header") {
    HeadlessUiHarness ui;
    std::vector<size_t> pins;
    ui.RunFrame([&] {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const std::vector<BlueprintNodeRow> rows = {{"Fan [21]", false, true}};
        BlueprintNode({.title = "State & Sensors", .size = "[21]", .rows = rows, .header_output = true}, [&](size_t row, bool input, ImVec2 a, ImVec2 b) {
            pins.push_back(row);
            CHECK(!input);
            if (row == kNodeHeaderRow) CHECK((a.y == at.y && b.y == at.y + tokens::NodeHeaderHeight));
        });
    });
    CHECK(pins == std::vector<size_t>{kNodeHeaderRow, 0});
}

TEST_CASE("Only text that is clearly one number is read as one") {
    CHECK(ParseNumber("0.25") == 0.25);
    CHECK(ParseNumber("  -3\n") == -3);
    CHECK(ParseNumber("+7") == 7);
    CHECK(ParseNumber("0,25") == 0.25);
    CHECK(ParseNumber("0,125") == 0.125);
    CHECK(ParseNumber("12,5") == 12.5);
    CHECK(ParseNumber("3e-4") == 3e-4);
    CHECK(ParseNumber("0.25 kg", "kg") == 0.25);
    CHECK(ParseNumber("0.25KG", "kg") == 0.25);
    CHECK(ParseNumber("5 m2", "m2") == 5);
    for (const char* text : {"", " ", "abc", "12abc34", "1 2", "1.2.3", "1,500", "1,234.5", "1.234,5", "0.25 g", "kg", "--1", "-", ".", "nan", "inf", "0x10", "1e999", "3e"}) {
        CAPTURE(text);
        CHECK(!ParseNumber(text, "kg"));
    }
}

TEST_CASE("Numbers are written short and without an exponent") {
    CHECK(FormatNumber(0) == "0");
    CHECK(FormatNumber(20) == "20");
    CHECK(FormatNumber(-0.5) == "-0.5");
    CHECK(FormatNumber(0.3f) == "0.3");
    CHECK(FormatNumber(3e-4f) == "0.0003");
    CHECK(FormatNumber(1e-7f) == "0.0000001");
    CHECK(FormatNumber(1000000) == "1000000");
    CHECK(FormatNumber(0.9999f) == "0.9999");
    CHECK(FormatNumber(9.99999999) == "10");
}

TEST_CASE("Number settings filter typing and paste, and keep slider and typing limits apart") {
    HeadlessUiHarness ui(ImVec2(300, 300));
    auto& io = ImGui::GetIO();
    static std::string clipboard;
    ImGui::GetPlatformIO().Platform_GetClipboardTextFn = [](ImGuiContext*) { return clipboard.c_str(); };
    float mass = 5, vec[3] = {1, 2, 3};
    uint32_t rays = 16;
    int changes = 0;
    ImVec2 mass_at{}, rays_at{}, vec_at{};
    const auto render = [&] {
        const auto field = [] { return ImVec2(ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - 60, ImGui::GetCursorScreenPos().y + 9); };
        mass_at = field();
        changes += PropertyNumber("mass", "Mass", &mass, {.min = 0.001, .max = 1000, .slider_min = 0.001, .slider_max = 20, .unit = "kg"});
        rays_at = field();
        changes += PropertyNumber("rays", "Rays", &rays, {.min = 1, .max = 1024});
        PropertyVec3("pos", "Position", vec);
        vec_at = ImVec2(ImGui::GetItemRectMin().x + 20, ImGui::GetItemRectMax().y - 8);
    };
    const auto key = [&](ImGuiKey k, ImGuiKey mod = ImGuiKey_None) {
        for (const bool down : {true, false}) {
            // Dear ImGui swaps Cmd and Ctrl on a Mac.
            if (mod != ImGuiKey_None) io.AddKeyEvent(io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl, down);
            io.AddKeyEvent(k, down);
            ui.RunFrame(render);
            ui.RunFrame(render);
        }
    };
    const auto paste = [&](const char* text) {
        clipboard = text;
        key(ImGuiKey_V, ImGuiKey_LeftCtrl);
    };
    const auto type = [&](const char* text) {
        io.AddInputCharactersUTF8(text);
        ui.RunFrame(render);
        ui.RunFrame(render);
    };
    ui.RunFrame(render);
    ui.RunFrame(render);
    CHECK(changes == 0);

    // Typing goes past the slider, up to the hard limit.
    ui.ClickAt(mass_at, render);
    type("50");
    CHECK(mass == 50);
    key(ImGuiKey_Enter);
    CHECK(mass == 50);
    ui.ClickAt(mass_at, render);
    type("k7,g5");  // letters are left out, and a comma works as a point
    CHECK(mass == 7.5f);

    // Paste takes one clear number, whole.
    paste("0.25 kg");
    CHECK(mass == 0.25f);
    paste("12abc34");
    CHECK(mass == 0.25f);
    paste("9999");
    CHECK(mass == 1000);
    key(ImGuiKey_Enter);
    CHECK(mass == 1000);

    // Whole numbers stay whole.
    ui.ClickAt(rays_at, render);
    paste("2.5");
    CHECK(rays == 16);
    paste("64");
    CHECK(rays == 64);
    type("3.2");
    CHECK(rays == 32);
    key(ImGuiKey_Enter);

    // Position fields follow the same paste rule.
    ui.ClickAt(vec_at, render);
    ui.ClickAt(vec_at, render);
    ui.RunFrame(render);
    paste("1x2");
    CHECK(vec[0] == 1);
    paste("-4,5");
    CHECK(vec[0] == -4.5f);
    key(ImGuiKey_Enter);
    CHECK(vec[0] == -4.5f);
    CHECK(vec[1] == 2);

    // Dragging gives round numbers inside the slider's range.
    ui.DragMouse(ImVec2(mass_at.x - 60, mass_at.y), ImVec2(mass_at.x - 77, mass_at.y), render);
    CHECK(mass < 20);
    CHECK(mass > 0);
    CHECK(std::abs(mass * 10 - std::round(mass * 10)) < 1e-3f);
}

TEST_CASE("Line plots draw any number of values without leaving their frame") {
    HeadlessUiHarness ui(ImVec2(300, 300));
    std::vector<float> values;
    for (const size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{500}}) {
        values.assign(n, 3.0f);
        ui.RunFrame([&] {
            const float room = ImGui::GetContentRegionAvail().x;
            LinePlot("##p", values, {.capacity = 100, .unit = "N"});
            CHECK(ImGui::GetItemRectSize().x == doctest::Approx(room));
            CHECK(ImGui::GetItemRectSize().y == tokens::PlotHeight);
        });
    }
}

TEST_CASE("The polar scope fills the width and keeps its height") {
    HeadlessUiHarness ui(ImVec2(300, 300));
    const std::vector<ScopePoint> points = {{0, 0.5f}, {1.5f, 7.0f}, {-3.0f, 1.0f, tokens::Danger, false}};
    ui.RunFrame([&] {
        const float room = ImGui::GetContentRegionAvail().x;
        PolarScope("##s", points, "40 m");
        CHECK(ImGui::GetItemRectSize().x == doctest::Approx(room));
        CHECK(ImGui::GetItemRectSize().y == tokens::ScopeSize);
    });
}

TEST_CASE("The depth image fills the width and is never taller than the scope") {
    HeadlessUiHarness ui(ImVec2(300, 400));
    const std::vector<float> values(8 * 32, 0.5f);
    ui.RunFrame([&] {
        const float room = ImGui::GetContentRegionAvail().x;
        DepthImage("##wide", values, 32, "10 m");
        CHECK(ImGui::GetItemRectSize().x == doctest::Approx(room));
        CHECK(ImGui::GetItemRectSize().y == doctest::Approx(std::min(room / 4, tokens::ScopeSize)));
        DepthImage("##tall", values, 8, "10 m");
        CHECK(ImGui::GetItemRectSize().y == tokens::ScopeSize);
        DepthImage("##none", {}, 0, "");  // before the first reading
    });
}

TEST_CASE("A control row centers controls of different heights") {
    HeadlessUiHarness ui(ImVec2(400, 200));
    ImVec2 small_min, small_max, tall_min, tall_max;
    const auto keep = [](ImVec2& a, ImVec2& b) { a = ImGui::GetItemRectMin(); b = ImGui::GetItemRectMax(); };
    const auto render = [&] {
        ControlRow("##r", {
            [&] { ImGui::Dummy(ImVec2(30, 20)); keep(small_min, small_max); },
            [&] { ImGui::Dummy(ImVec2(50, 30)); keep(tall_min, tall_max); },
        }, 6);
        CHECK(ImGui::GetItemRectSize().x == 86);
        CHECK(ImGui::GetItemRectSize().y == 30);
    };
    ui.RunFrame(render);
    ui.RunFrame(render);
    CHECK(small_min.y + small_max.y == tall_min.y + tall_max.y);
    CHECK(tall_min.x - small_max.x == 6);
}

TEST_CASE("Long button labels are shortened, and keep the end that matters") {
    using boron::studio::ui::ShortLabel;
    CHECK(ShortLabel("Chassis Details", {}) == "Chassis Details");
    CHECK(ShortLabel("Chassis Details", {.max_length = 15}) == "Chassis Details");
    CHECK(ShortLabel("DriveWheel_Left_Front", {.max_length = 10}) == "DriveWh...");
    CHECK(ShortLabel("DriveWheel_Left_Front Details", {.max_length = 22, .keep_end = " Details"}) == "DriveWheel_... Details");
    CHECK(ShortLabel("Front Left Wheel", {.max_length = 9}) == "Front...");  // no space before the dots
    CHECK(ShortLabel("\u00c4\u00d6\u00dc\u00c4\u00d6\u00dc", {.max_length = 5}) == "\u00c4\u00d6...");  // characters, not bytes
    CHECK(ShortLabel("ABCDEF", {.max_length = 2}) == "A...");

    // A shorter label makes a narrower button, which still works.
    boron::tests::HeadlessUiHarness ui;
    float whole = 0, cut = 0;
    bool clicked = false;
    ImVec2 at;
    const auto draw = [&] {
        boron::studio::ui::Button("A very long name##a");
        whole = ImGui::GetItemRectSize().x;
        clicked |= boron::studio::ui::Button("A very long name##b", {.limit = {.max_length = 8}});
        cut = ImGui::GetItemRectSize().x;
        at = ImGui::GetItemRectMin();
    };
    ui.RunFrame(draw);
    CHECK(cut < whole);
    ui.ClickAt(ImVec2(at.x + 5, at.y + 5), draw);
    CHECK(clicked);
}

TEST_CASE("The app icon is a dark rounded square with a white logo") {
    const auto px = boron::studio::ui::AppIconPixels(128);
    REQUIRE(px.size() == 128 * 128 * 4);
    const auto at = [&](int x, int y) { const auto* p = &px[static_cast<size_t>((y * 128 + x) * 4)]; return std::array<int, 4>{p[0], p[1], p[2], p[3]}; };
    CHECK(at(0, 0)[3] == 0);                                      // the round corner
    CHECK(at(64, 6) == std::array<int, 4>{0x0D, 0x10, 0x14, 255});  // the square
    CHECK(at(23, 23) == std::array<int, 4>{255, 255, 255, 255});  // a bracket of the logo
    CHECK(at(50, 70) == std::array<int, 4>{255, 255, 255, 255});  // the B
    CHECK(at(62, 58)[0] < 40);                                    // the hole in it
}

TEST_CASE("A progress bar stays inside its row, whatever it is told") {
    boron::tests::HeadlessUiHarness ui;
    for (const float share : {-1.0f, 0.0f, 0.5f, 1.0f, 7.0f}) {
        ui.RunFrame([&] {
            const float room = ImGui::GetContentRegionAvail().x;
            boron::studio::ui::ProgressBar(share);
            CHECK(ImGui::GetItemRectSize().x == doctest::Approx(room));
        });
    }
}

TEST_CASE("A click on a hierarchy row says what was clicked") {
    HeadlessUiHarness ui(ImVec2(300, 100));
    TreeRowProps row{.label = "A name that is much too long to fit into one row of the tree", .depth = 1, .icon = "cube", .arrow = FolderArrow::Closed,
                     .lines = 1, .warning = "Something is wrong", .hidden = RowSwitch::Off, .locked = RowSwitch::On};
    TreeRowClick got = TreeRowClick::None;
    ImVec2 a, b;
    const auto draw = [&] {
        if (const auto c = HierarchyTreeRow("row", row); c != TreeRowClick::None) got = c;
        a = ImGui::GetItemRectMin();
        b = ImGui::GetItemRectMax();
    };
    ui.RunFrame(draw);
    const auto click = [&](float x) {
        got = TreeRowClick::None;
        ui.ClickAt({x, (a.y + b.y) * 0.5f}, draw);
        return got;
    };
    CHECK(click(a.x + 24) == TreeRowClick::Arrow);
    CHECK(click(a.x + 80) == TreeRowClick::Row);
    CHECK(click(b.x - 12) == TreeRowClick::Locked);
    CHECK(click(b.x - 32) == TreeRowClick::Hidden);
    CHECK(click(b.x - 52) == TreeRowClick::Row);  // the warning is no button
    row.hidden = row.locked = RowSwitch::Fixed;
    CHECK(click(b.x - 12) == TreeRowClick::None);
    CHECK(click(b.x - 32) == TreeRowClick::None);
    row.hidden = row.locked = RowSwitch::None;
    CHECK(click(b.x - 32) == TreeRowClick::Row);
}
