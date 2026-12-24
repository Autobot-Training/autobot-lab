#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace boron::core {

// How a training went over time: progress.csv next to its checkpoints, one line each time it learned.
struct ProgressPoint {
    uint64_t episodes = 0;
    float score = 0;         // average of the last episodes
    float goals = 0;         // share of them that reached the goal, 0 to 1
    float value_loss = 0;    // how far off its guesses of the coming score are
    float exploration = 0;
};

// Reads such a file while it grows, each line once. Lines from before the first episode ended say nothing yet.
class ProgressReader {
public:
    // Another file starts over. True when the points are not the same as before.
    bool Update(const std::filesystem::path& file);
    const std::vector<ProgressPoint>& Points() const noexcept { return points_; }  // oldest first

    // One value of all points, for a plot: at most `count` averages of neighbours.
    std::vector<float> Curve(float ProgressPoint::* value, size_t count) const;

private:
    std::filesystem::path file_;
    uint64_t read_ = 0;      // bytes
    std::vector<ProgressPoint> points_;
};

}  // namespace boron::core
