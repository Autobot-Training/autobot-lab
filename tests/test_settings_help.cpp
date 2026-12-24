#include "studio/panels/settings_help.h"
#include "studio/panels/scene_panels.h"
#include "studio/serializer.h"
#include "studio/ui/components.h"
#include "studio/workspace.h"
#include "tests/ui_test_harness.h"

#include <chrono>
#include <set>

using namespace boron;

TEST_CASE("Every setting is explained, and every explanation belongs to a setting") {
    tests::HeadlessUiHarness ui(ImVec2(400, 3000));
    core::ProjectData p;
    p.project_dir = (std::filesystem::temp_directory_path() / "boron_help").string();
    studio::Editor ed(p);
    studio::DevicePanel device(std::filesystem::temp_directory_path() / "boron_help_trainings");
    std::set<std::string> asked;  // the labels the Settings tab draws
    ui.RunFrame([&] {
        studio::ui::WithRowHelp({[&](std::string_view label) { return asked.emplace(label), false; }}, [&] { studio::RenderSettingsPanel(ed, device); });
    });
    CHECK(asked.size() >= 26);
    const auto values = studio::SettingValuesOf({});
    std::set<std::string> known = {"Processor", "Memory Free", "Disk Free", "Physics Speed", "Best Instances"};
    for (const auto& [label, value] : values) known.insert(label);
    for (const auto& label : asked) {
        CAPTURE(label);
        CHECK(studio::FindSettingHelp(label));
        CHECK(known.contains(label));
    }
    std::set<std::string> titles;
    for (const auto& s : studio::SettingHelpTexts()) {
        for (const auto& i : s.items) {
            CAPTURE(i.title);
            CHECK(titles.insert(i.title).second);
            CHECK(known.contains(i.title));
            CHECK(!i.text.empty());
            CHECK(i.higher.empty() == i.lower.empty());
        }
    }
    CHECK(titles.size() == known.size());
    CHECK(values.at("Gamma") == "0.99");
    CHECK(values.at("Learn Rate") == "0.0003");
    CHECK(values.at("Physics Rate") == "500 Hz");
}

TEST_CASE("A question mark reports its row and leaves the setting alone") {
    tests::HeadlessUiHarness ui(ImVec2(400, 300));
    float number = 0.5f;
    bool toggle = true;
    std::string clicked;
    const char* labels[] = {"Number", "Toggle"};
    ImVec2 rows[2];
    float widths[2];
    const auto draw = [&] {
        for (int i = 0; i < 2; ++i) widths[i] = studio::ui::MeasureText(studio::ui::TextVariant::Label, labels[i]).x;
        clicked = studio::ui::WithRowHelp({[](std::string_view label) { return label != "Plain"; }}, [&] {
            rows[0] = ImGui::GetCursorScreenPos();
            studio::ui::PropertyNumber("n", "Number", &number, {.slider_max = 1});
            rows[1] = ImGui::GetCursorScreenPos();
            studio::ui::PropertyToggle("t", "Toggle", &toggle);
            studio::ui::PropertyValue("Plain", "1");
        });
    };
    ui.RunFrame(draw);
    for (int i = 0; i < 2; ++i) {
        const float x = rows[i].x + widths[i] + 13;
        std::string seen;
        ui.ClickAt(ImVec2(x, rows[i].y + 6), [&] { draw(); if (!clicked.empty()) seen = clicked; });
        CHECK(seen == labels[i]);
    }
    CHECK(number == 0.5f);
    CHECK(toggle);
}

TEST_CASE("The help window opens at the setting, searches and closes with Esc") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    core::ProjectData p;
    studio::SettingsHelp help;
    const auto draw = [&] { help.Render(p, {{"Processor", "8 cores"}}); };
    const auto page = [&]() -> ImGuiWindow* {
        for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) if (std::string_view(w->Name).find("##page") != std::string_view::npos) return w;
        return nullptr;
    };
    ui.RunRootFrame(draw);
    CHECK(!page());
    float before = -1;
    for (const auto& s : studio::SettingHelpTexts()) {  // each one further down than the one before, even the last
        for (const auto& i : s.items) {
            help.Open(i.title);
            for (int f = 0; f < 4; ++f) ui.RunRootFrame(draw);
            CAPTURE(i.title);
            CHECK(page()->Scroll.y > before);
            before = page()->Scroll.y;
        }
    }
    help.Open();
    for (int f = 0; f < 4; ++f) ui.RunRootFrame(draw);
    CHECK(page()->Scroll.y == 0);

    // Searching leaves less to scroll.
    const float all = page()->ScrollMax.y;
    const ImVec2 pos = page()->Pos;
    ui.ClickAtRoot(ImVec2(pos.x + 60, pos.y - 20), draw);
    ImGui::GetIO().AddInputCharactersUTF8("CRASH");
    for (int f = 0; f < 3; ++f) ui.RunRootFrame(draw);
    CHECK(page()->ScrollMax.y < all * 0.5f);

    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    ui.RunRootFrame(draw);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    ui.RunRootFrame(draw);
    CHECK(!help.IsOpen());
}
