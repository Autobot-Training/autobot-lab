#include "studio/python_setup.h"

#include <algorithm>

namespace boron::studio {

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
            j.test.error = ex.what();
        }
        j.done = true;
    });
    return job;
}

void PythonSetup::Find() {
    std::vector<std::filesystem::path> places;
    if (!chosen.empty()) places.emplace_back(chosen);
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

std::string PythonSetup::Summary() {
    if (const auto* active = Active()) return "PyTorch " + active->torch;
    if (Finding()) return "Looking...";
    return Found().empty() ? "No Python" : ChoiceLost() ? "Choose a Python" : "No PyTorch";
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
