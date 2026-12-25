#include "studio/python_setup.h"

#include "core/text.h"

#include <SDL3/SDL.h>

#include <algorithm>

namespace boron::studio {

using core::Word;

PythonSetup::Job::~Job() {
    cancel = true;
    if (thread.joinable()) thread.join();
}

PythonSetup::~PythonSetup() = default;

std::unique_ptr<PythonSetup::Job> PythonSetup::Begin(std::function<void(Job&)> work) {
    auto job = std::make_unique<Job>();
    job->thread = std::thread([&j = *job, work = std::move(work)] {
        try {
            work(j);
        } catch (const std::exception& ex) {
            j.test.error = j.error = ex.what();
        }
        j.done = true;
    });
    return job;
}

void PythonSetup::Find() {
    std::vector<std::filesystem::path> places;
    if (!chosen.empty()) places.emplace_back(chosen);
    if (const auto own = core::OwnPythonProgram(own_); !own.empty()) places.push_back(own);
    places.insert(places.end(), added.begin(), added.end());
    taken_ = false;
    find_.reset();  // ends a search that still runs
    find_ = Begin([places](Job& job) { job.found = core::FindPythons(places, &job.cancel); });
}

const std::vector<core::PythonInfo>& PythonSetup::Found() {
    if (find_ && find_->done && !taken_) {
        found_ = std::move(find_->found);
        taken_ = true;
    }
    return found_;
}

const core::PythonInfo* PythonSetup::Active() {
    const auto& all = Found();
    const auto it = chosen.empty() ? all.begin() : std::find_if(all.begin(), all.end(), [&](const auto& i) { return i.path == chosen; });
    return it != all.end() && it->Ready() ? &*it : nullptr;
}

bool PythonSetup::ChoiceLost() { return !chosen.empty() && find_ && !Finding() && !Active(); }

bool PythonSetup::IsOwn(const core::PythonInfo& info) const {
    const auto inside = info.path.lexically_relative(own_);
    return !inside.empty() && *inside.begin() != "..";
}

std::filesystem::path ProgramFile(const char* name) {
    const char* base = SDL_GetBasePath();
    const std::filesystem::path folder(reinterpret_cast<const char8_t*>(base ? base : ""));
#if defined(_WIN32)
    return folder / (std::string(name) + ".exe");
#else
    // In a macOS app, SDL gives the folder for resources. The programs are in the one beside it.
    std::error_code ec;
    if (const auto in_app = folder / ".." / "MacOS" / name; std::filesystem::exists(in_app, ec)) return in_app.lexically_normal();
    return folder / name;
#endif
}

void PythonSetup::SetUpOwn() {
    if (SettingUp()) return;
    own_error_.clear();
    own_job_.reset();
    own_job_ = Begin([root = own_, uv = ProgramFile("uv")](Job& job) { core::SetUpOwnPython(root, uv, job.progress, job.cancel, job.error); });
}

bool PythonSetup::RemoveOwn(const std::filesystem::path& trainings) {
    if (SettingUp() || Testing()) return false;
    own_error_.clear();
    if (!core::RemoveOwnPython(own_, trainings, own_error_)) return false;
    if (IsOwn({.path = chosen})) chosen.clear();
    Find();
    return true;
}

bool PythonSetup::Update() {
    if (!own_job_ || !own_job_->done) return false;
    own_error_ = own_job_->cancel ? "" : own_job_->error;
    own_job_.reset();
    const auto program = core::OwnPythonProgram(own_);
    if (!own_error_.empty() || program.empty()) return false;
    chosen = program.string();
    Find();
    return true;
}

std::string PythonSetup::Summary() {
    if (const auto* active = Active()) return "PyTorch " + active->torch;
    if (Finding()) return Word("python_setup.looking");
    return Found().empty() ? Word("python_setup.none") : ChoiceLost() ? Word("python_setup.choose") : Word("python_setup.no_torch");
}

void PythonSetup::Test(const std::filesystem::path& python) {
    test_.reset();
    test_ = Begin([python, folder = folder_](Job& job) {
        job.python = python;
        job.test = core::TestPython(python, folder, &job.cancel);
    });
}

const core::NetworkTest* PythonSetup::TestOf(const std::filesystem::path& python) const {
    return test_ && test_->done && test_->python == python ? &test_->test : nullptr;
}

}  // namespace boron::studio
