#pragma once

#include "core/process.h"
#include "core/training.h"
#include "studio/serializer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

namespace boron::tests {

using namespace boron::core;
namespace fs = std::filesystem;

// Removes itself, and stops whatever still trains in it.
struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("boron_train_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempFolder() { fs::create_directories(path); }
    ~TempFolder() {
        std::string err;
        const auto all = [&] {
            auto found = FindTrainings(Trainings());
            for (auto& t : FindTrainings(path / "config" / "trainings")) found.push_back(std::move(t));  // started by the app
            return found;
        };
        for (const auto& t : all()) SendCommand(t.folder, TrainingCommand::Stop, err);
        for (int i = 0; i < 500; ++i) {
            const auto left = all();
            if (std::none_of(left.begin(), left.end(), [](const Training& t) { return IsLocked(t.folder / "lock"); })) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path Trainings() const { return path / u8"trainings \u00e4"; }  // as awkward as a user's folder can be
};

inline ProjectData Rover(const fs::path& dir, float episode_seconds) {
    ProjectData p;
    std::string err;
    REQUIRE_MESSAGE(studio::CreateNewProjectOnDisk(dir, "Rover", ProjectTemplateKind::GroundRoverMaze, 2, p, err), err);
    p.sim.max_episode_sec = episode_seconds;
    return p;
}

inline bool WaitFor(const std::function<bool()>& what, int seconds = 15) {
    for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds); std::chrono::steady_clock::now() < end;) {
        if (what()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return what();
}

}  // namespace boron::tests
