#pragma once

#include "core/simulation.h"

#include <optional>

namespace boron::core {

uint32_t StepsPerDecision(const SimulationSettings& s);     // physics steps between two decisions of the brain
uint32_t DecisionsPerEpisode(const SimulationSettings& s);  // until the time is up

// What each reward setting has given or taken.
struct Points {
    float progress = 0, goal = 0, alive = 0, time = 0, attitude = 0, effort = 0, smoothness = 0, clearance = 0, touch = 0, crash = 0;
    float Total() const { return progress + goal + alive + time + attitude + effort + smoothness + clearance + touch + crash; }
    Points& operator+=(const Points& b);
};

// Follows one episode: gives points with the project's reward settings and says when it is over.
//   Progress     per metre closer to the nearest goal, straight or around objects, taken back when it moves away
//   Goal Bonus   once, for touching the goal
//   Alive        per decision
//   Crash        once
//   Touch Pen    per second, for every part that touches something its rule takes points for
//   Clearance    per decision, up to its full value the closer an object is, from one robot length on
//   Attitude     per decision, for leaning over (1 = upside down) and spinning (1 = 10 rad/s)
//   Effort       per decision, for the squared share of every engine's power
//   Smoothness   per decision, for the squared change of that share
//   Time         per decision
class Judge {
public:
    void Start(const Simulation& sim);
    void Look(const Simulation& sim);  // after every physics step, so that nothing short is missed
    // After the last step of a decision, or after the step that ended the episode. `stable` is what
    // Step() returned. Gives the points of this decision, and nothing once the episode is over.
    Points Decide(const Simulation& sim, bool stable = true);

    // From Look() on, so a caller can stop stepping. It counts once Decide() was called.
    const std::optional<RobotEvent>& Event() const noexcept { return event_; }
    bool Over() const noexcept { return over_; }
    const Points& Sum() const noexcept { return sum_; }
    uint32_t Decisions() const noexcept { return decisions_; }

private:
    std::optional<RobotEvent> event_;
    Points sum_;
    std::optional<float> goal_distance_;
    std::vector<float> commands_;
    std::vector<char> driven_;  // by engine: whether the network controls it
    double touch_seconds_ = 0;  // since the last decision, of all parts together
    uint32_t decisions_ = 0;
    bool over_ = false;
};

// "Chassis hit Tree_3"
std::string EventText(const RobotEvent& e);

// What happens to the robot right after the start when nobody drives. Empty when it does not crash within a second.
std::string CrashWithoutDriving(const ProjectData& p);

}  // namespace boron::core
