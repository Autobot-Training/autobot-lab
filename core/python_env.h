#pragma once

#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// The Pythons on the user's computer. Boron only reads and runs them; it never installs anything into them.
namespace boron::core {

struct PythonInfo {
    std::filesystem::path path;
    std::string version;       // "3.13.0"
    std::string torch;         // "2.13.0", empty without PyTorch
    std::string problem;       // why it cannot train, empty = ready
    bool untested = false;     // ready, but nobody tried Boron with this PyTorch yet
    bool Ready() const noexcept { return problem.empty(); }
};

// Compares "2.13.0+cpu" with 2, 9 by number: below 0, 0 or above 0. Everything after the second number is ignored.
int CompareVersion(const std::string& version, int major, int minor);
// Fills in `problem` and `untested` from the versions.
void JudgePython(PythonInfo& info);

// Asks one Python about itself. Also takes the folder of a virtual environment. Nothing when it does not run.
std::optional<PythonInfo> LookAtPython(const std::filesystem::path& program, const std::atomic<bool>* cancel = nullptr);
// The programs worth asking: from the search path and the usual places of this system.
std::vector<std::filesystem::path> PythonPlaces();
// Every different Python that runs, the best one first. `added` are places the user chose.
std::vector<PythonInfo> FindPythons(const std::vector<std::filesystem::path>& added, const std::atomic<bool>* cancel = nullptr);

}  // namespace boron::core
