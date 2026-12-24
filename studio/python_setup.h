#pragma once

#include "core/python_env.h"
#include "core/torch_code.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace boron::studio {

// The Pythons on this computer, and the one that trains. It belongs to the computer, not to a project.
// Looking for them and testing one happens beside the caller.
class PythonSetup {
public:
    explicit PythonSetup(std::filesystem::path folder) : folder_(std::move(folder)) {}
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

    const std::filesystem::path& Folder() const noexcept { return folder_; }  // for short-lived files

    std::string chosen;                  // kept by AppConfigManager; empty = the best one
    std::vector<std::string> added;      // places the user pointed to

private:
    struct Job {
        std::atomic<bool> cancel{false}, done{false};
        std::vector<core::PythonInfo> found;
        std::filesystem::path python;
        core::NetworkTest test;
        std::thread thread;
        ~Job();
    };
    static std::unique_ptr<Job> Begin(std::function<void(Job&)> work);

    std::filesystem::path folder_;
    std::unique_ptr<Job> find_, test_;
    std::vector<core::PythonInfo> found_;
    bool taken_ = false;                 // found_ has the result of find_
};

}  // namespace boron::studio
