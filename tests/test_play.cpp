#include "studio/file_dialogs.h"
#include "studio/play.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

using namespace boron;
using studio::Player;

TEST_CASE("--play clicks, types and answers file dialogs like a person") {
    tests::HeadlessUiHarness ui(ImVec2(400, 300));
    Player player;
    int clicks = 0, undone = 0;
    std::string dropped;
    char text[32] = "";
    player.on_drop = [&](const auto& file) { dropped = file.string(); };
    const auto run = [&](const char* line) {
        player.Add(line);
        for (int i = 0; i < 40; ++i) {
            REQUIRE(player.BeforeFrame());
            ui.RunFrame([&] {
                ImGui::SetCursorPos({20, 20});
                if (ImGui::Button("Press", {100, 30})) ++clicks;
                ImGui::SetCursorPos({20, 80});
                ImGui::InputText("##text", text, sizeof(text));
                if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) ++undone;
            });
        }
        return player.LastAnswer();
    };
    CHECK(run("click 60 35") == "ok click 60 35");
    CHECK(clicks == 1);
    run("double 60 35");
    CHECK(clicks == 3);
    run("click 60 90");
    run("type My Robot");
    CHECK(std::string(text) == "My Robot");
    run("click 300 250");
    run("key Ctrl+Shift+Z");
    CHECK(undone == 1);
    run("drop /models/My Wing.glb");
    CHECK(dropped == "/models/My Wing.glb");
    run("shot a.bmp");
    CHECK(player.TakeShot() == "a.bmp");
    CHECK(!player.TakeShot());

    studio::FileDialogs dialogs;
    run("pick /out/a.brn");
    dialogs.SaveFile(nullptr, 7, {}, "");  // would open a window otherwise
    const auto results = dialogs.Poll();
    REQUIRE(results.size() == 1);
    CHECK(results[0].tag == 7);
    CHECK(results[0].path == "/out/a.brn");

    CHECK(run("click 5").starts_with("error click 5"));
    CHECK(run("key Hyper+Q").find("Hyper") != std::string::npos);
    CHECK(run("key F2").starts_with("ok"));
    CHECK(run("dance").starts_with("error dance"));
    CHECK(run("# a note").starts_with("error dance"));  // no answer
    player.End();
    CHECK(!player.BeforeFrame());
}
