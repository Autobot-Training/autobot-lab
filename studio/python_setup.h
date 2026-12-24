#pragma once

#include "core/own_python.h"
#include "core/python_env.h"
#include "core/torch_code.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace boron::studio {

// A program that comes with Boron, next to the studio.
std::filesystem::path ProgramFile(const char* name);

// The Pythons on this computer, and the one that trains. It belongs to the computer, not to a project.
// Looking for them and testing one happens beside the caller.
class PythonSetup {
public:
    // `folder` is for short-lived files, `own` for Boron's own copy.
    PythonSetup(std::filesystem::path folder, std::filesystem::path own) : folder_(std::move(folder)), own_(std::move(own)) {}
    ~PythonSetup();

    void Find();                         // look through the computer again
    bool Finding() const { return find_ && !find_->done; }
    void Wait() { if (find_ && find_->thread.joinable()) find_->thread.join(); }
    // The best one first. Empty until the first search is done.
    const std::vector<core::PythonInfo>& Found();
    // The one the user chose, or the best one without a choice. Null when that one cannot train.
    const core::PythonInfo* Active();
    // The user's choice is no longer on this computer, or can no longer train.
    bool ChoiceLost();
    // "PyTorch 2.13.0", "No PyTorch", for status bars.
    std::string Summary();

    // Trains a small network with one of them.
    void Test(const std::filesystem::path& python);
    bool Testing() const { return test_ && !test_->done; }
    const core::NetworkTest* TestOf(const std::filesystem::path& python) const;  // the last result

    // Boron's own copy. Setting it up chooses it once it is done; call Update() to notice that.
    void SetUpOwn();
    void CancelSetUp() { if (own_job_) own_job_->cancel = true; }
    bool SettingUp() const { return own_job_ && !own_job_->done; }
    const core::SetupProgress* Progress() const { return SettingUp() ? &own_job_->progress : nullptr; }
    bool RemoveOwn(const std::filesystem::path& trainings);
    bool IsOwn(const core::PythonInfo& info) const;
    const std::string& OwnError() const noexcept { return own_error_; }
    // True once, when a setup has just succeeded; `chosen` is then set.
    bool Update();

    const std::filesystem::path& Folder() const noexcept { return folder_; }  // for short-lived files

    std::string chosen;                  // kept by AppConfigManager; empty = the best one
    std::vector<std::string> added;      // places the user pointed to

private:
    struct Job {
        std::atomic<bool> cancel{false}, done{false};
        std::vector<core::PythonInfo> found;
        std::filesystem::path python;
        core::NetworkTest test;
        core::SetupProgress progress;
        std::string error;
        std::thread thread;
        ~Job();
    };
    static std::unique_ptr<Job> Begin(std::function<void(Job&)> work);

    std::filesystem::path folder_, own_;
    std::string own_error_;
    std::unique_ptr<Job> find_, test_, own_job_;
    std::vector<core::PythonInfo> found_;
    bool taken_ = false;                 // found_ has the result of find_
};

}  // namespace boron::studio
