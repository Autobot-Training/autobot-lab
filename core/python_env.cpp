#include "core/python_env.h"

#include "core/process.h"
#include "core/thread_pool.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <regex>
#include <set>
#include <tuple>

namespace boron::core {

namespace fs = std::filesystem;

namespace {

constexpr int kOldestPython = 10;              // 3.10
constexpr int kTestedTorch[] = {13};           // 2.13

// The first line keeps Python from loading modules out of the folder the studio happens to run in.
constexpr const char* kAsk = R"(import sys
sys.path = [p for p in sys.path if p not in ("", ".")]
import json
from importlib import metadata
def version(name):
    try:
        return metadata.version(name) or ""
    except Exception:
        return ""
print("BORON:" + json.dumps({"version": "%d.%d.%d" % sys.version_info[:3], "path": sys.executable, "home": sys.prefix, "torch": version("torch")}))
)";

struct Answer {
    PythonInfo info;
    std::string home;  // two programs with the same one are the same Python
};

fs::path FromUtf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

std::optional<Answer> Ask(fs::path program, const std::atomic<bool>* cancel) {
    std::error_code ec;
    if (fs::is_directory(program, ec)) {
#if defined(_WIN32)
        program = fs::exists(program / "Scripts" / "python.exe", ec) ? program / "Scripts" / "python.exe" : program / "python.exe";
#else
        program = program / "bin" / "python3";
#endif
    }
    if (!program.is_absolute()) return std::nullopt;
    const RunResult run = Run(program, {"-B", "-c", kAsk}, 15, cancel);
    const std::string answer = AnswerOf(run);
    if (run.exit_code != 0 || answer.empty()) return std::nullopt;
    const auto j = nlohmann::json::parse(answer, nullptr, false);
    if (!j.is_object()) return std::nullopt;
    Answer out;
    try {
        out.info.version = j.at("version").get<std::string>();
        out.info.torch = j.at("torch").get<std::string>();
        out.info.path = FromUtf8(j.at("path").get<std::string>());
        out.home = j.at("home").get<std::string>();
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
    if (out.info.path.empty()) out.info.path = program;
    JudgePython(out.info);
    return out;
}

// The folders in `parent`, newest name first.
std::vector<fs::path> FoldersIn(const fs::path& parent) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator it(parent, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ignored;
        if (it->is_directory(ignored)) out.push_back(it->path());
    }
    std::sort(out.rbegin(), out.rend());
    return out;
}

fs::path FromEnvironment(const char* name) {
    const char* text = std::getenv(name);
    return text ? fs::path(text) : fs::path();
}

std::pair<int, int> Numbers(const std::string& version) {
    int major = 0, minor = 0;
    std::sscanf(version.c_str(), "%d.%d", &major, &minor);
    return {major, minor};
}

}  // namespace

int CompareVersion(const std::string& version, int major, int minor) {
    const auto have = Numbers(version), want = std::pair(major, minor);
    return have < want ? -1 : have > want ? 1 : 0;
}

void JudgePython(PythonInfo& info) {
    info.problem.clear();
    info.untested = false;
    if (CompareVersion(info.version, 3, kOldestPython) < 0) info.problem = "Too old, needs Python 3." + std::to_string(kOldestPython) + " or newer";
    else if (info.torch.empty()) info.problem = "PyTorch is missing";
    else if (Numbers(info.torch).first != 2) info.problem = "Needs PyTorch 2, has " + info.torch;
    else info.untested = std::none_of(std::begin(kTestedTorch), std::end(kTestedTorch), [&](int minor) { return CompareVersion(info.torch, 2, minor) == 0; });
}

std::optional<PythonInfo> LookAtPython(const fs::path& program, const std::atomic<bool>* cancel) {
    auto answer = Ask(program, cancel);
    if (!answer) return std::nullopt;
    return std::move(answer->info);
}

std::vector<fs::path> PythonPlaces() {
    std::vector<fs::path> folders;
#if defined(_WIN32)
    const fs::path home = FromEnvironment("USERPROFILE");
    constexpr char kSeparator = ';';
    const char* const bin = "";
#else
    const fs::path home = FromEnvironment("HOME");
    constexpr char kSeparator = ':';
    const char* const bin = "bin";
#endif
    if (const auto env = FromEnvironment("VIRTUAL_ENV"); !env.empty()) {
#if defined(_WIN32)
        folders.push_back(env / "Scripts");
#else
        folders.push_back(env / "bin");
#endif
    }
    if (const auto env = FromEnvironment("CONDA_PREFIX"); !env.empty()) folders.push_back(env / bin);
    if (const char* path = std::getenv("PATH")) {
        std::string rest = path;
        for (size_t end; !rest.empty(); rest.erase(0, end == std::string::npos ? end : end + 1)) {
            end = rest.find(kSeparator);
            folders.emplace_back(rest.substr(0, end));
        }
    }
    // An app that is not started from a terminal gets a short search path, so the usual places come on top.
#if defined(_WIN32)
    for (const auto& root : {FromEnvironment("LOCALAPPDATA") / "Programs" / "Python", FromEnvironment("ProgramFiles"), fs::path("C:/"),
                             home / ".pyenv" / "pyenv-win" / "versions", FromEnvironment("APPDATA") / "uv" / "python"}) {
        const bool only_python = root.filename() == "Program Files" || root == fs::path("C:/");
        for (const auto& f : FoldersIn(root)) if (!only_python || f.filename().string().starts_with("Python3")) folders.push_back(f);
    }
#else
    for (const char* f : {"/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin", "/usr/bin"}) folders.emplace_back(f);
#if defined(__APPLE__)
    for (const auto& f : FoldersIn("/Library/Frameworks/Python.framework/Versions")) folders.push_back(f / "bin");
    folders.emplace_back("/Library/Developer/CommandLineTools/usr/bin");
    folders.emplace_back("/Applications/Xcode.app/Contents/Developer/usr/bin");
#endif
    if (!home.empty()) {
        folders.push_back(home / ".local" / "bin");
        for (const auto& root : {home / ".pyenv" / "versions", home / ".local" / "share" / "uv" / "python"}) {
            for (const auto& f : FoldersIn(root)) folders.push_back(f / "bin");
        }
    }
#endif
    std::vector<fs::path> condas;
    for (const char* name : {"miniconda3", "anaconda3", "miniforge3", "mambaforge"}) {
        if (!home.empty()) condas.push_back(home / name);
#if !defined(_WIN32)
        condas.push_back(fs::path("/opt") / name);
#endif
    }
    if (!home.empty()) condas.push_back(home / ".conda");
    for (const auto& conda : condas) {
        folders.push_back(conda / bin);
        for (const auto& env : FoldersIn(conda / "envs")) folders.push_back(env / bin);
    }

    // The most exact name first: "python3.13" stays the same one when a newer Python is installed.
    static const std::regex kName(R"(python(3(\.\d+)?)?(\.exe)?)");
    std::vector<fs::path> out;
    std::set<fs::path> seen;
    for (const auto& folder : folders) {
        if (!folder.is_absolute()) continue;
#if defined(__APPLE__)
        // Without Apple's developer tools this one only opens a window that offers to install them.
        if (folder.lexically_normal() == "/usr/bin") continue;
#endif
        std::vector<fs::path> here;
        std::error_code ec;
        for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            if (std::regex_match(it->path().filename().string(), kName)) here.push_back(it->path());
        }
        std::sort(here.begin(), here.end(), [](const fs::path& a, const fs::path& b) {
            const auto x = a.filename().string(), y = b.filename().string();
            return x.size() != y.size() ? x.size() > y.size() : x > y;
        });
        for (const auto& f : here) if (seen.insert(f.lexically_normal()).second) out.push_back(f);
    }
    return out;
}

std::vector<PythonInfo> FindPythons(const std::vector<fs::path>& added, const std::atomic<bool>* cancel) {
    std::vector<fs::path> places = added;
    for (auto& p : PythonPlaces()) places.push_back(std::move(p));
    std::vector<std::optional<Answer>> answers(places.size());
    ThreadPool pool(std::clamp<size_t>(places.size(), 1, 6));  // each waits for a program, mostly for the disk
    pool.ForEach(places.size(), [&](size_t i) {
        try {
            if (!cancel || !*cancel) answers[i] = Ask(places[i], cancel);
        } catch (const std::exception&) {}
    });
    std::vector<PythonInfo> out;
    std::set<std::string> homes;
    for (auto& a : answers) if (a && homes.insert(a->home).second) out.push_back(std::move(a->info));
    const auto rank = [](const PythonInfo& i) {
        return std::tuple(i.Ready(), !i.untested, !i.torch.empty(), Numbers(i.torch), Numbers(i.version));
    };
    std::stable_sort(out.begin(), out.end(), [&](const auto& a, const auto& b) { return rank(a) > rank(b); });
    return out;
}

}  // namespace boron::core
