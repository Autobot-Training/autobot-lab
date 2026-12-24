#pragma once

#include <atomic>
#include <filesystem>
#include <string>

// Boron's own Python with PyTorch, for users who have none that fits. A complete Python in a folder of its own:
// it needs no other Python, and nothing outside the folder knows about it.
//   <root>/1/cpython-.../     Python and its packages
//   <root>/1/ready.json       written last, so an unfinished setup is never used
//   <root>/lock               held while it is set up or removed
// The exact packages and their fingerprints are in assets/python. Change kOwnPythonSetup when they change.
namespace boron::core {

inline constexpr int kOwnPythonSetup = 1;
inline constexpr const char* kOwnPythonVersion = "3.13.18";
inline constexpr const char* kOwnTorchVersion = "2.13.0";
inline constexpr const char* kOwnPythonDownload = "about 200 MB", *kOwnPythonDisk = "about 1 GB";

// Empty when it can be set up on this system, otherwise why not.
std::string OwnPythonProblem();
// The program, or an empty path when it is not set up.
std::filesystem::path OwnPythonProgram(const std::filesystem::path& root);

enum class SetupStage { Python, Packages, Testing };
struct SetupProgress {
    std::atomic<SetupStage> stage{SetupStage::Python};
    std::atomic<uint64_t> bytes{0};     // on the disk so far
};
// Downloads everything with `uv`, the installer that comes with Boron, and tries it out. Takes a minute or a few.
// After a failure or `cancel`, nothing is left behind.
bool SetUpOwnPython(const std::filesystem::path& root, const std::filesystem::path& uv, SetupProgress& progress,
                    const std::atomic<bool>& cancel, std::string& out_error);
// Deletes it. Refuses while a training in `trainings` runs with it.
bool RemoveOwnPython(const std::filesystem::path& root, const std::filesystem::path& trainings, std::string& out_error);

}  // namespace boron::core
