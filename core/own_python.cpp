#include "core/own_python.h"

#include "core/device.h"
#include "core/file_io.h"
#include "core/process.h"
#include "core/torch_code.h"
#include "core/training.h"
#include "own_python_data.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <thread>

namespace boron::core {

namespace fs = std::filesystem;

namespace {

fs::path Folder(const fs::path& root) { return root / std::to_string(kOwnPythonSetup); }

uint64_t SizeOf(const fs::path& folder) {
    uint64_t bytes = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code gone;  // files come and go while it is set up
        if (it->is_regular_file(gone) && !it->is_symlink(gone)) {
            const auto size = it->file_size(gone);
            if (!gone) bytes += size;
        }
    }
    return bytes;
}

// The installer names the folder after the version and the system.
fs::path FindProgram(const fs::path& folder) {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        std::error_code ignored;
        if (!entry.is_directory(ignored) || entry.is_symlink(ignored)) continue;
        if (!entry.path().filename().string().starts_with(std::string("cpython-") + kOwnPythonVersion)) continue;
#if defined(_WIN32)
        const fs::path program = entry.path() / "python.exe";
#else
        const fs::path program = entry.path() / "bin" / "python3.13";
#endif
        if (fs::exists(program, ignored)) return program;
    }
    return {};
}

// "error: Failed to download ...", with its cause, out of everything the installer prints.
std::string Reason(const RunResult& run) {
    if (run.timed_out) return "It took too long. Check the internet connection and try again.";
    const size_t at = run.output.rfind("error:");
    std::string text = at == std::string::npos ? LastLine(run.output) : run.output.substr(at + 6);
    std::string out;
    for (const char c : text) {  // one line, single spaces
        const bool space = c == ' ' || c == '\n' || c == '\r' || c == '\t';
        if (!space) out += c;
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.size() > 400) out = out.substr(0, 400) + "...";
    return out.empty() ? "The installer stopped without a message (code " + std::to_string(run.exit_code) + ")" : out;
}

}  // namespace

std::string OwnPythonProblem() {
    return sizeof(kOwnPythonPackages) > 1 ? "" : "PyTorch " + std::string(kOwnTorchVersion) + " does not exist for this kind of computer";
}

fs::path OwnPythonProgram(const fs::path& root) {
    std::string text, error;
    if (!ReadFile(Folder(root) / "ready.json", text, error)) return {};
    return FindProgram(Folder(root));
}

bool SetUpOwnPython(const fs::path& root, const fs::path& uv, SetupProgress& progress, const std::atomic<bool>& cancel, std::string& out_error) {
    out_error = OwnPythonProblem();
    if (!out_error.empty()) return false;
    std::error_code ec;
    if (!fs::exists(uv, ec)) {
        out_error = "The installer that belongs to Boron is missing: " + uv.string();
        return false;
    }
    fs::create_directories(root, ec);
    const auto lock = FileLock::Take(root / "lock");
    if (!lock) {
        out_error = ec ? "Could not create " + root.string() + ": " + ec.message() : "Another Boron window is setting it up.";
        return false;
    }
    if (!OwnPythonProgram(root).empty()) return true;
    if (const auto free = ReadDevice(root).disk_free; free && free < 2'000'000'000) {
        out_error = "It needs 2 GB of free disk space for a moment.";
        return false;
    }
    const fs::path folder = Folder(root);
    fs::remove_all(folder, ec);  // what an interrupted setup left
    fs::create_directories(folder, ec);

    std::atomic<bool> done{false};
    std::thread counter([&] {
        for (int i = 0; !done; ++i) {
            if (i % 10 == 0) progress.bytes = SizeOf(folder);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    const auto work = [&]() -> bool {
        // Settings of the user's own uv must not reach this one.
        const std::vector<fs::path> common = {"--no-config", "--no-progress", "--cache-dir", folder / "cache"};
        const auto install = [&](std::vector<fs::path> args) {
            args.insert(args.end(), common.begin(), common.end());
            const RunResult run = Run(uv, args, 3600, &cancel);
            if (run.exit_code != 0) out_error = run.cancelled ? "Cancelled" : Reason(run);
            return run.exit_code == 0;
        };
        progress.stage = SetupStage::Python;
        // Not into the search path, and not into the Windows registry.
        if (!install({"python", "install", kOwnPythonVersion, "--install-dir", folder, "--no-bin", "--no-registry"})) return false;
        const fs::path python = FindProgram(folder);
        if (python.empty()) {
            out_error = "The downloaded Python is not complete.";
            return false;
        }
        progress.stage = SetupStage::Packages;
        const fs::path list = folder / "packages.txt";
        if (!ReplaceFile(list, kOwnPythonPackages, out_error)) return false;
        std::vector<fs::path> args = {"pip", "install", "--python", python, "--break-system-packages", "--require-hashes", "--only-binary", ":all:",
                                      "--compile-bytecode", "-r", list};
#if !defined(__APPLE__)
        args.insert(args.end(), {"--torch-backend", "cpu"});  // without gigabytes for graphics cards
#endif
        if (!install(args)) return false;
        progress.stage = SetupStage::Testing;
        const NetworkTest test = TestPython(python, folder, &cancel);
        if (!test.error.empty()) {
            out_error = cancel ? "Cancelled" : "It was set up, but does not work: " + test.error;
            return false;
        }
        std::error_code ignored;
        fs::remove_all(folder / "cache", ignored);
        const nlohmann::json ready = {{"python", kOwnPythonVersion}, {"torch", test.torch}};
        return ReplaceFile(folder / "ready.json", ready.dump(2), out_error);
    };
    bool ok = false;
    try {
        ok = work();
    } catch (const std::exception& ex) {
        out_error = ex.what();
    }
    done = true;
    counter.join();
    if (!ok) fs::remove_all(folder, ec);
    return ok;
}

bool RemoveOwnPython(const fs::path& root, const fs::path& trainings, std::string& out_error) {
    const fs::path folder = Folder(root);
    const auto lock = FileLock::Take(root / "lock");
    if (!lock) {
        out_error = "Another Boron window is using it.";
        return false;
    }
    for (const auto& t : FindTrainings(trainings)) {
        const fs::path used = fs::path(t.options.python).lexically_relative(folder);
        if (t.Active() && !used.empty() && *used.begin() != "..") {
            out_error = t.options.project_name + " is training with it. Stop that training first.";
            return false;
        }
    }
    std::error_code ec;
    fs::remove(folder / "ready.json", ec);  // first, so half of it is never used
    fs::remove_all(folder, ec);
    if (ec) out_error = "Some files could not be deleted: " + ec.message();
    return !ec;
}

}  // namespace boron::core
