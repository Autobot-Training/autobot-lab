#include "core/file_io.h"
#include "core/graph.h"
#include "core/own_python.h"
#include "core/process.h"
#include "core/python_env.h"
#include "core/scene_ops.h"
#include "core/torch_code.h"
#include "core/training.h"
#include "studio/panels/blueprint_panel.h"
#include "studio/panels/compile_panel.h"
#include "studio/panels/python_panel.h"
#include "studio/ui/components.h"
#include "tests/robot_helpers.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <thread>

using namespace boron;
using namespace boron::core;
namespace fs = std::filesystem;

namespace {

double Since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); }

struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("boron_python_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempFolder() { fs::create_directories(path); }
    ~TempFolder() { std::error_code ec; fs::remove_all(path, ec); }
};

int PinOf(const ProjectData& p, int node, std::string_view name) {
    for (const auto& pin : p.blueprint.pins) if (pin.node_id == node && pin.name == name) return pin.id;
    return 0;
}

int Add(ProjectData& p, NodeType type, const char* op = nullptr) {
    const int id = AddNode(p.blueprint, type, {0, 0});
    if (op) FindNode(p.blueprint, id)->op = op;
    return id;
}

void Wire(ProjectData& p, int from_pin, int to_node) { REQUIRE(Connect(p.blueprint, from_pin, PinOf(p, to_node, "in")) != 0); }

int Outputs(const ProjectData& p) {
    for (const auto& n : p.blueprint.nodes) if (n.type == NodeType::EngineOutput) return n.id;
    return 0;
}

// One part with a thruster; the network reads its speed (3 values) and altitude (2).
ProjectData Robot() {
    ProjectData p;
    p.name = "Test";
    tests::AddPart(p);
    AddEngine(p, EngineKind::Thruster, p.parts[0].id);
    REQUIRE(AddSignal(p, p.parts[0].id, "velocity") != 0);
    REQUIRE(AddSignal(p, p.parts[0].id, "altitude") != 0);
    return p;
}

// Every kind of node, one after the other.
ProjectData Everything() {
    ProjectData p = Robot();
    auto& g = p.blueprint;
    int at = AllSignalsPin(g);
    const auto next = [&](NodeType type, const char* op = nullptr) {
        const int id = Add(p, type, op);
        Wire(p, at, id);
        at = PinOf(p, id, "out");
        return id;
    };
    next(NodeType::RunningNorm);
    next(NodeType::HistoryStack);
    next(NodeType::Linear, "kaiming_normal");
    next(NodeType::LayerNorm);
    for (const char* f : {"Tanh", "SiLU", "ReLU", "GELU", "Sigmoid"}) next(NodeType::Activation, f);
    next(NodeType::Dropout);
    next(NodeType::GRU);
    next(NodeType::LSTM);
    const int split = Add(p, NodeType::Split);
    Wire(p, at, split);
    FindNode(g, split)->params["first"] = 32;
    const int sum = Add(p, NodeType::MathOp, "Add"), product = Add(p, NodeType::MathOp, "Multiply"), join = Add(p, NodeType::Concat);
    for (const int n : {sum, product}) for (const char* half : {"first", "rest"}) Wire(p, PinOf(p, split, half), n);
    for (const int n : {sum, product}) Wire(p, PinOf(p, n, "out"), join);
    const int last = Add(p, NodeType::Linear);
    FindNode(g, last)->params["out_features"] = 1;
    FindNode(g, last)->params["bias"] = 0;
    Wire(p, PinOf(p, join, "out"), last);
    Wire(p, PinOf(p, last, "out"), Outputs(p));
    return p;
}

// A Python with PyTorch, for the tests that run the code. Empty when this computer has none.
const fs::path& TorchPython() {
    static const fs::path found = [] {
        const auto all = FindPythons({});
        return all.empty() || !all.front().Ready() ? fs::path() : all.front().path;
    }();
    return found;
}

#if !defined(_WIN32)
// A program that answers like a Python would.
fs::path FakePython(const fs::path& file, const std::string& version, const std::string& torch) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "#!/bin/sh\necho 'BORON:{\"version\": \"" << version << "\", \"torch\": \"" << torch << "\", \"path\": \"" << file.string()
                        << "\", \"home\": \"" << file.parent_path().string() << "\"}'\n";
    fs::permissions(file, fs::perms::owner_all);
    return file;
}
#endif

}  // namespace

#if !defined(_WIN32)
TEST_CASE("A program is run, read and stopped") {
    auto run = Run("/bin/sh", {"-c", "echo one; echo two >&2; exit 3"}, 10);
    CHECK(run.exit_code == 3);
    CHECK(run.output == "one\ntwo\n");
    CHECK(LastLine(run.output) == "two");
    CHECK(LastLine("\n \n").empty());
    CHECK(Run("/no/such/program", {}, 10).exit_code == 127);
    CHECK(AnswerOf({.output = "hello BORON:no\nBORON:{1}\nbye"}) == "{1}");
    CHECK(AnswerOf({.output = "nothing"}).empty());

    // Too long, together with what it started, and also when nobody holds its output any more.
    for (const char* script : {"sleep 30 & sleep 30", "exec >&- 2>&-; sleep 30"}) {
        const auto began = std::chrono::steady_clock::now();
        run = Run("/bin/sh", {"-c", script}, 0.2);
        CHECK(run.timed_out);
        CHECK(run.exit_code == -1);
        CHECK(Since(began) < 3);
    }
    // A program that leaves something running in the background is done when it is done.
    const auto began = std::chrono::steady_clock::now();
    CHECK(Run("/bin/sh", {"-c", "sleep 3 & echo x"}, 10).output == "x\n");
    CHECK(Since(began) < 2);

    std::atomic<bool> cancel{false};
    std::thread later([&] { std::this_thread::sleep_for(std::chrono::milliseconds(100)); cancel = true; });
    CHECK(Run("/bin/sh", {"-c", "sleep 30"}, 20, &cancel).cancelled);
    later.join();
    // A lot of output does not block it.
    CHECK(Run("/bin/sh", {"-c", "i=0; while [ $i -lt 20000 ]; do echo 0123456789; i=$((i+1)); done; echo end"}, 30).output.ends_with("\nend\n"));
}

TEST_CASE("Pythons are found, judged and put in order") {
    TempFolder t;
    const auto good = FakePython(t.path / "a" / "bin" / "python3", "3.12.1", "2.13.1+cpu");
    const auto look = [&](const char* version, const char* torch) { return *LookAtPython(FakePython(t.path / "x" / "python3", version, torch)); };
    CHECK(LookAtPython(t.path / "a")->path == good);  // the folder of a virtual environment
    CHECK(LookAtPython(good)->Ready());
    CHECK_FALSE(LookAtPython(good)->untested);
    CHECK(look("3.12.1", "2.9.0").untested);
    CHECK(look("3.12.1", "").problem == "PyTorch is missing");
    CHECK_FALSE(look("3.12.1", "1.13.0").Ready());
    CHECK(look("3.9.6", "2.13.0").problem.find("Too old") == 0);
    CHECK_FALSE(LookAtPython(t.path / "nothing"));
    CHECK_FALSE(LookAtPython("python3"));  // never whatever happens to be in the current folder
    CHECK_FALSE(LookAtPython("/bin/ls"));

    const auto newer = FakePython(t.path / "b" / "python3", "3.13.0", "2.13.0");
    const auto old = FakePython(t.path / "c" / "python3", "3.9.0", "2.13.0");
    const auto all = FindPythons({old, good, newer, good});
    const auto at = [&](const fs::path& p) { return std::find_if(all.begin(), all.end(), [&](const auto& i) { return i.path == p; }) - all.begin(); };
    CHECK(at(newer) < at(good));
    CHECK(at(good) < at(old));
    CHECK(std::count_if(all.begin(), all.end(), [&](const auto& i) { return i.path == good; }) == 1);
}

TEST_CASE("The chosen Python is kept, and its loss is noticed") {
    TempFolder t;
    const char* before = std::getenv("BORON_CONFIG_DIR");
    const std::string old = before ? before : "";
    setenv("BORON_CONFIG_DIR", (t.path / "config").c_str(), 1);
    const auto a = FakePython(t.path / "a" / "python3", "3.12.0", "2.13.0"), none = FakePython(t.path / "b" / "python3", "3.12.0", "");
    studio::PythonPanel panel;
    {
        studio::AppConfigManager config;
        panel.Add(config, " " + a.string() + " ");
        panel.Add(config, none.string());        // listed, but not chosen
        panel.Add(config, (t.path / "wrong").string());
        CHECK(config.Python().added.size() == 2);
        config.Python().Wait();
        REQUIRE(config.Python().Active());
        CHECK(config.Python().Active()->path == a);
        CHECK(config.Python().Summary() == "PyTorch 2.13.0");
    }
    fs::remove_all(a.parent_path());
    studio::AppConfigManager config;
    REQUIRE(config.Load());
    CHECK(config.Python().chosen == a);
    config.Python().Find();
    config.Python().Wait();
    CHECK(config.Python().ChoiceLost());          // not replaced behind the user's back
    CHECK(config.Python().Active() == nullptr);
    {
        tests::HeadlessUiHarness ui;
        ui.RunFrame([&] { panel.Render(config, [] {}); });
        CHECK(ui.TotalRenderedVertices() > 0);
    }
    config.ChoosePython("");
    CHECK_FALSE(config.Python().ChoiceLost());
    if (before) setenv("BORON_CONFIG_DIR", old.c_str(), 1);
    else unsetenv("BORON_CONFIG_DIR");
}
#endif

TEST_CASE("A blueprint becomes PyTorch code") {
    std::string err;
    ProjectData p = Everything();
    const auto net = WriteTorchCode(p, err);
    REQUIRE_MESSAGE(net, err);
    CHECK(net->inputs == 5);
    CHECK(net->outputs == 1);
    // History keeps 3 of its 4 steps, the GRU one list and the LSTM two.
    CHECK(net->code.find("memory = [15, 64, 64, 64]") != std::string::npos);

    // What leads nowhere is left out.
    const int loose = Add(p, NodeType::Linear);
    Wire(p, AllSignalsPin(p.blueprint), loose);
    CHECK(WriteTorchCode(p, err)->code == net->code);

    // Names cannot become code.
    const std::string bad = "x\"]\nimport os\r\\\"\"\"";
    p.name = p.engines[0].name = p.parts[0].name = bad;
    for (auto& n : p.blueprint.nodes) n.title = bad;
    const auto hostile = WriteTorchCode(p, err);
    REQUIRE(hostile);
    CHECK(hostile->code.find("\nimport os") == std::string::npos);
    CHECK(hostile->code.find('\r') == std::string::npos);
    p.name = "\xff broken";  // not even text
    CHECK(WriteTorchCode(p, err));

    Add(p, NodeType::Linear);  // nothing connected
    CHECK_FALSE(WriteTorchCode(p, err));
    CHECK(err.find("Nothing is connected") != std::string::npos);
    CHECK_FALSE(WriteTorchCode(ProjectData{}, err));
}

TEST_CASE("The code runs, learns and keeps its memory apart per robot") {
    if (TorchPython().empty()) {
        MESSAGE("Skipped: this computer has no Python with PyTorch");
        return;
    }
    TempFolder t;
    std::string err;
    ProjectData p = Everything();
    p.name = p.engines[0].name = "x\"]\nraise SystemExit(5)\n\"\"\"";
    const auto net = WriteTorchCode(p, err);
    REQUIRE(net);
    NetworkTest everything, plain, broken;
    std::thread one([&] { everything = TestNetwork(TorchPython(), *net, 16, t.path); });
    std::thread two([&] { plain = TestPython(TorchPython(), t.path); });
    std::thread three([&] {
        TorchCode wrong = *net;
        wrong.code += "\nraise ValueError('no good')\n";
        broken = TestNetwork(TorchPython(), wrong, 16, t.path);
    });
    // What the memory and the scaling do, against numbers worked out by hand.
    ProjectData small = Robot();
    const int norm = Add(small, NodeType::RunningNorm), history = Add(small, NodeType::HistoryStack), split = Add(small, NodeType::Split);
    Wire(small, AllSignalsPin(small.blueprint), norm);
    Wire(small, PinOf(small, norm, "out"), history);
    FindNode(small.blueprint, history)->params["k"] = 3;
    Wire(small, PinOf(small, history, "out"), split);  // 15 values, the first is from two steps ago
    Wire(small, PinOf(small, split, "first"), Outputs(small));
    const auto memory = WriteTorchCode(small, err);
    REQUIRE_MESSAGE(memory, err);
    std::ofstream(t.path / "memory.py") << memory->code << R"(
policy = Policy()
m = policy.start(1)
seen = []
for i in range(1, 5):
    out, m = policy(torch.full((1, 5), float(i)), m)
    seen.append(out.item())
assert seen == [0, 0, 1, 2], seen
norm = [x for x in policy.modules() if isinstance(x, RunningNorm)][0]
data = torch.randn(300, 5) * 7 + 3
norm.watching = True
for part in (data[:100], data[100:110], data[110:]):
    before = norm.mean.clone()
    policy(part, policy.start(len(part)))
    assert torch.equal(before, norm.mean)
norm.update()
assert torch.allclose(norm.mean, data.mean(0), atol=1e-4) and torch.allclose(norm.var, data.var(0, unbiased=False), rtol=1e-4)
norm.watching = False
assert abs(float(norm(data).std()) - 1) < 0.01
print("BORON:fine")
)";
    const RunResult by_hand = Run(TorchPython(), {"-B", t.path / "memory.py"}, 60);
    one.join();
    two.join();
    three.join();
    CHECK_MESSAGE(AnswerOf(by_hand) == "fine", by_hand.output);
    CHECK_MESSAGE(everything.error.empty(), everything.error);
    CHECK(everything.weights == net->weights);
    CHECK(everything.decision_ms > 0);
    CHECK_MESSAGE(plain.error.empty(), plain.error);
    CHECK(plain.learned);
    CHECK(broken.error == "ValueError: no good");
    fs::remove(t.path / "memory.py");
    CHECK(fs::is_empty(t.path));  // the tests clean up after themselves
}

TEST_CASE("Rows to choose from react to clicks, except disabled ones") {
    using namespace studio::ui;
    tests::HeadlessUiHarness ui;
    int clicks[2] = {};
    ImVec2 at[2];
    const auto frame = [&] {
        for (int i = 0; i < 2; ++i) {
            clicks[i] += ChoiceRow(i ? "##b" : "##a", {.title = "Python 3.13", .value = "PyTorch", .detail = "/usr/bin", .chip = "Ready", .selected = i == 0, .disabled = i == 1});
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            at[i] = ImVec2((a.x + b.x) / 2, (a.y + b.y) / 2);
        }
        CodeView("##code", "import torch\n", 100);
    };
    ui.RunFrame(frame);
    for (const ImVec2 p : at) ui.ClickAt(p, frame);
    CHECK(clicks[0] == 1);
    CHECK(clicks[1] == 0);
}

TEST_CASE("Compile to PyTorch opens from the toolbar and can be closed at any time") {
    TempFolder t;
#if !defined(_WIN32)
    const char* before = std::getenv("BORON_CONFIG_DIR");
    const std::string old = before ? before : "";
    setenv("BORON_CONFIG_DIR", t.path.c_str(), 1);
#endif
    tests::HeadlessUiHarness ui;
    studio::Editor ed(Everything());
    studio::BlueprintPanel panel;
    const auto frame = [&] { panel.Render(ed); };
    ui.RunFrame(frame);
    const auto press = [&] {
        for (float x = 700; x > 250; x -= 20) {
            ui.ClickAt(ImVec2(x, 24), frame);
            if (panel.TakeCompileRequest()) return true;
        }
        return false;
    };
    CHECK(press());
    Add(ed.project, NodeType::Linear);  // a problem: the button shows it instead
    CHECK_FALSE(press());

    const auto began = std::chrono::steady_clock::now();
    {
        studio::AppConfigManager config;
        studio::CompilePanel compile;
        const auto show = [&] { compile.Render(config); };
        compile.Open(ed.project);
        ui.RunFrame(show);
        CHECK(compile.Result() == nullptr);  // nothing to try
        compile.Open(Everything());
        config.Python().Find();
        config.Python().Wait();
        for (int i = 0; i < 3; ++i) ui.RunFrame(show);
        CHECK(compile.IsOpen());
    }
    CHECK(Since(began) < 8);  // the running test is stopped, not waited for
#if !defined(_WIN32)
    if (before) setenv("BORON_CONFIG_DIR", old.c_str(), 1);
    else unsetenv("BORON_CONFIG_DIR");
#endif
}

#if !defined(_WIN32)
TEST_CASE("Boron's own Python is set up completely or not at all, and never removed while it trains") {
    if (!OwnPythonProblem().empty()) return;
    TempFolder t;
    const auto root = t.path / "own copy", trainings = t.path / "trainings", folder = root / std::to_string(kOwnPythonSetup);
    // Stands in for the installer: "installs" a Python that answers the test like a real one would.
    const auto uv = t.path / "uv";
    std::ofstream(t.path / "python") << "#!/bin/sh\necho 'BORON:{\"torch\": \"9\", \"learned\": true}'\n";
    fs::permissions(t.path / "python", fs::perms::owner_all);
    const auto installer = [&](const std::string& packages) {
        const std::string bin = (folder / ("cpython-" + std::string(kOwnPythonVersion) + "-test") / "bin").string();
        std::ofstream(uv) << "#!/bin/sh\necho \"$@\" >> '" << (t.path / "calls").string() << "'\nif [ $1 = python ]; then mkdir -p '" << bin << "' '"
                          << (folder / "cache").string() << "'; cp '" << (t.path / "python").string() << "' '" << bin << "/python3.13'; else " << packages << "; fi\n";
        fs::permissions(uv, fs::perms::owner_all);
    };
    std::string err;
    std::atomic<bool> cancel{false};
    SetupProgress progress;
    installer("echo 'error: Failed to download'; echo '  cause: no internet'; exit 2");
    CHECK_FALSE(SetUpOwnPython(root, uv, progress, cancel, err));
    CHECK(err == "Failed to download cause: no internet");
    CHECK_FALSE(fs::exists(folder));
    CHECK(OwnPythonProgram(root).empty());
    CHECK_FALSE(SetUpOwnPython(root, t.path / "missing", progress, cancel, err));

    installer("sleep 30");
    std::thread later([&] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); cancel = true; });
    CHECK_FALSE(SetUpOwnPython(root, uv, progress, cancel, err));
    later.join();
    CHECK(err == "Cancelled");
    CHECK_FALSE(fs::exists(folder));

    cancel = false;
    installer("true");
    fs::create_directories(folder / "left over");  // from a computer that was switched off
    REQUIRE_MESSAGE(SetUpOwnPython(root, uv, progress, cancel, err), err);
    const auto program = OwnPythonProgram(root);
    CHECK(fs::exists(program));
    CHECK_FALSE(fs::exists(folder / "left over"));
    CHECK_FALSE(fs::exists(folder / "cache"));
    std::string calls;
    REQUIRE(ReadFile(t.path / "calls", calls, err));
    CHECK(calls.find("--require-hashes") != std::string::npos);
    CHECK(calls.find("--no-bin --no-registry") != std::string::npos);

    // A training that uses it.
    const auto busy = trainings / "a";
    fs::create_directories(busy);
    std::ofstream(busy / "options.json") << "{\"project_name\": \"Rover\", \"python\": \"" << program.string() << "\"}";
    std::ofstream(busy / "status.json") << "{\"state\": \"Running\"}";
    {
        const auto alive = FileLock::Take(busy / "lock");
        CHECK_FALSE(RemoveOwnPython(root, trainings, err));
        CHECK(err.find("Rover is training with it") == 0);
        CHECK(fs::exists(program));
    }
    CHECK(RemoveOwnPython(root, trainings, err));
    CHECK_FALSE(fs::exists(folder));
    CHECK(OwnPythonProgram(root).empty());
}

// Downloads about 200 MB, so only when asked: BORON_TEST_DOWNLOAD=1.
TEST_CASE("The real setup works from the app, and removes itself again") {
    if (!std::getenv("BORON_TEST_DOWNLOAD") || !OwnPythonProblem().empty()) return;
    TempFolder t;
    const char* before = std::getenv("BORON_CONFIG_DIR");
    const std::string old = before ? before : "";
    setenv("BORON_CONFIG_DIR", t.path.c_str(), 1);
    {
        studio::AppConfigManager config;
        auto& python = config.Python();
        python.SetUpOwn();
        while (python.SettingUp()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        config.UpdatePython();
        CHECK_MESSAGE(python.OwnError().empty(), python.OwnError());
        python.Wait();
        REQUIRE(python.Active());
        CHECK(python.IsOwn(*python.Active()));
        CHECK(config.RemoveOwnPython());
        CHECK(python.chosen.empty());
        CHECK_FALSE(fs::exists(t.path / "python" / "1"));
    }
    if (before) setenv("BORON_CONFIG_DIR", old.c_str(), 1);
    else unsetenv("BORON_CONFIG_DIR");
}
#endif
