#pragma once

#include "core/math3d.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace boron::core {

enum class EpisodeEnd : uint8_t { TimeUp, Unstable, Goal, HitObject, HitGround, KillZone, Fell };
inline bool IsCrash(EpisodeEnd e) { return e != EpisodeEnd::TimeUp && e != EpisodeEnd::Goal; }

// Besides a robot's ID, these can be watched: the episodes with the highest and the lowest score lately.
inline constexpr uint32_t kBestEpisode = 0xFFFFFFFF, kWorstEpisode = 0xFFFFFFFE;

// The movements of one robot from start to end, to watch later at any speed.
struct Episode {
    uint32_t robot = 0;                 // its ID, from 1
    uint64_t number = 0;                // of this robot, from 1
    EpisodeEnd end = EpisodeEnd::TimeUp;
    float score = 0;
    float frame_seconds = 0;            // simulated time between two frames
    uint32_t parts = 0;                 // poses per frame: first every part of the robot ...
    std::vector<uint32_t> objects;      // ... then these obstacles, the ones that can move
    std::vector<float> poses;           // 7 numbers each: position, then rotation as w, x, y, z

    size_t PerFrame() const { return parts + objects.size(); }
    size_t Frames() const { return PerFrame() ? poses.size() / (7 * PerFrame()) : 0; }
    double Seconds() const { return Frames() > 1 ? static_cast<double>(frame_seconds) * static_cast<double>(Frames() - 1) : 0; }
    Rigid Pose(size_t frame, size_t item) const;
    Rigid PoseAt(double seconds, size_t item) const;  // smooth between two frames; stays at the first and last one
    void Add(const Rigid& pose);
};

// Replaces the file in one go, so a reader never sees half an episode.
bool SaveEpisode(const Episode& e, const std::filesystem::path& file, std::string& out_error);
bool LoadEpisode(const std::filesystem::path& file, Episode& out, std::string& out_error);

}  // namespace boron::core
