#pragma once

#include "core/brain.h"
#include "core/scene_data.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace boron::core {

// A trained brain as a folder that runs without Boron:
//   policy.py, weights.pt    the network for PyTorch
//   policy.onnx              the same for programs without PyTorch
//   io_manifest.json         what it reads and controls, in order, with units and limits
//   run_brain.py             an example that runs it, keeps its limits and falls back to the safe powers
//   test_values.json         some decisions, to check it anywhere
//   README.md
struct BrainExport {
    uint64_t disk_free = 0;  // after it, 0 = not known
    std::filesystem::path folder;
    enum class Onnx : uint8_t {
        Checked,               // it decides like the original
        Unchecked,             // written, but this Python has nothing to run it with
        Missing,               // it could not be written, or decided differently
    } onnx = Onnx::Missing;
};

// io_manifest.json for the robot of `p`. Fails like WriteTorchCode().
std::optional<std::string> WriteManifest(const ProjectData& p, std::string& out_error);

// Writes a new folder in the project's "exports". It only appears once the exported files have decided like the
// brain in `file`. `p` is the robot of `net`. Takes a few seconds.
std::optional<BrainExport> ExportBrain(const ProjectData& p, const std::filesystem::path& python, const std::filesystem::path& file, const BrainNet& net,
                                       const std::atomic<bool>& cancel, std::string& out_error);

// Does it beside the caller.
class BrainExporter {
public:
    ~BrainExporter() { Cancel(); }
    void Start(const ProjectData& p, const std::filesystem::path& python, const std::filesystem::path& file, const BrainNet& net);
    void Cancel();             // also forgets the last result
    bool Running() const { return job_ && !job_->done; }
    const BrainExport* Result() const { return job_ && job_->done && job_->result ? &*job_->result : nullptr; }
    std::string Error() const { return job_ && job_->done ? job_->error : std::string(); }

private:
    struct Job {
        std::atomic<bool> cancel{false}, done{false};
        std::optional<BrainExport> result;
        std::string error;
        std::thread thread;
    };
    std::unique_ptr<Job> job_;
};

}  // namespace boron::core
