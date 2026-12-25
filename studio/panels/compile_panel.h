#pragma once

#include "core/torch_code.h"
#include "studio/app_config.h"
#include "studio/panels/python_panel.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace boron::studio {

// "Compile to PyTorch": turns the blueprint into code and tries it with the chosen Python.
class CompilePanel {
public:
    ~CompilePanel();
    void Open(const core::ProjectData& p);
    bool IsOpen() const noexcept { return open_; }
    void Render(AppConfigManager& config);
    // False too when nothing can be tried: a problem in the blueprint, or no Python.
    bool Running() const { return job_ && !job_->done; }
    // The finished test, or null.
    const core::NetworkTest* Result() const { return job_ && job_->done ? &job_->result : nullptr; }

private:
    struct Job {
        std::atomic<bool> cancel{false}, done{false};
        core::NetworkTest result;
        std::thread thread;
        ~Job();
    };
    void Start(const std::filesystem::path& python, const std::filesystem::path& folder);

    bool open_ = false;
    uint32_t robots_ = 1;
    std::optional<core::TorchCode> net_;
    std::string error_;
    std::filesystem::path python_;  // the one the job runs with
    std::unique_ptr<Job> job_;
    PythonPanel pythons_;           // shown when none is ready
};

}  // namespace boron::studio
