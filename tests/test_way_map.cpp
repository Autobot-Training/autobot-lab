#include "core/way_map.h"
#include "core/scoring.h"
#include "tests/training_helpers.h"

#include <doctest/doctest.h>

#include <cmath>

using namespace boron;
using namespace boron::core;
using doctest::Approx;

namespace {

// The rover on flat ground at -5, the goal's edge at 4, and a wall 6 m wide at x = 0 between them.
ProjectData OneWall() {
    const tests::TempFolder dir;
    ProjectData p;
    std::string err;
    REQUIRE_MESSAGE(studio::CreateNewProjectOnDisk(dir.path / "p", "Way", ProjectTemplateKind::GroundRoverMaze, 8, p, err), err);
    p.terrain_heights.assign(p.terrain_heights.size(), 0.0f);
    p.obstacles.resize(1);
    p.obstacles[0].parent_id.clear();
    p.obstacles[0].transform = {.pos = {0, 0, 0.5f}};
    p.obstacles[0].half_extents = {0.1f, 3, 0.5f};
    p.obstacles[0].proxy_center = {0, 0, 0};
    p.obstacles[0].shape = ProxyShape::Box;
    p.obstacles[0].mass = 0;
    p.triggers[0].pos = {-5, 0, 0.3f};
    p.triggers[1].pos = {5, 0, 0.5f};
    p.triggers[1].half_extents = {1, 1, 0.5f};
    return p;
}

float Way(const ProjectData& p, Vec3 at = {-5, 0, 0}) {
    const auto map = WayMap::Build(p);
    REQUIRE(map);
    const auto d = map->Distance(at);
    REQUIRE(d);
    return *d;
}

}  // namespace

TEST_CASE("The way to the goal goes around fixed objects") {
    ProjectData p = OneWall();
    const float around = Way(p);
    CHECK(around > 10.3f);  // past the end of the wall, where straight is 9 m
    CHECK(around < 12.5f);
    CHECK(Way(p, {-1, 0, 0}) > Way(p, {-1, 3, 0}));  // close to the wall it is shorter to be at its end
    CHECK(!WayMap::Build(p)->Distance({500, 0, 0}));

    SUBCASE("What the robot can move, or drive under, is not in the way") {
        p.obstacles[0].mass = 1;
        CHECK(Way(p) == Approx(9).epsilon(0.05));
        p.obstacles[0].mass = 0;
        p.obstacles[0].transform.pos[2] = 5;
        CHECK(Way(p) == Approx(9).epsilon(0.05));
    }
    SUBCASE("A slanted way is hardly longer than it is") {
        p.obstacles.clear();
        CHECK(Way(p, {-5, 6, 0}) == Approx(std::hypot(9.0f, 5.0f)).epsilon(0.05));
    }
    SUBCASE("Kill zones are in the way") {
        p.obstacles.clear();
        TriggerVolume kill = p.triggers[1];
        kill.id = "kill";
        kill.kind = TriggerKind::KillZone;
        kill.pos = {0, 0, 0.5f};
        kill.half_extents = {0.2f, 3, 0.5f};
        p.triggers.push_back(kill);
        CHECK(Way(p) > 10.3f);
    }
    SUBCASE("A gap counts only when the robot fits through") {
        Obstacle second = p.obstacles[0];
        second.id = "second";
        p.obstacles[0].half_extents[1] = second.half_extents[1] = 20;
        p.obstacles[0].transform.pos[1] = -20.75f;
        second.transform.pos[1] = 20.75f;
        p.obstacles.push_back(second);
        CHECK(Way(p) == Approx(9).epsilon(0.05));
        p.obstacles[0].transform.pos[1] = -20.2f;
        p.obstacles[1].transform.pos[1] = 20.2f;
        CHECK(Way(p) > 40);
    }
    SUBCASE("No way, no goal or no robot") {
        p.obstacles[0].half_extents[1] = 500;
        CHECK(!WayMap::Build(p));
        p = OneWall();
        p.triggers.pop_back();
        CHECK(!WayMap::Build(p));
        p = OneWall();
        p.parts.clear();
        CHECK(!WayMap::Build(p));
    }
}

TEST_CASE("Progress counts the way around objects when that is chosen") {
    ProjectData p = OneWall();
    std::string err;
    const auto measure = [&] {
        const auto sim = Simulation::Create(p, Driver::Network, err);
        REQUIRE_MESSAGE(sim, err);
        const auto way = sim->WayToGoal();
        REQUIRE(way);
        return std::pair(*way, *sim->GoalDistance());
    };
    p.rewards.progress_around = false;
    CHECK(measure().first == measure().second);
    p.rewards.progress_around = true;
    CHECK(measure().first > 10);
    // Without a way it is measured straight.
    p.obstacles[0].half_extents[1] = 500;
    CHECK(measure().first == measure().second);
}
