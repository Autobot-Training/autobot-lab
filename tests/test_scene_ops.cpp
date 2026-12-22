#include "core/scene_ops.h"

#include <doctest/doctest.h>

using namespace autobot::core;

TEST_CASE("Euler, matrix and quaternion conversions agree") {
    for (const Vec3 deg : {Vec3{10, 20, 30}, Vec3{-170, 45, 120}, Vec3{0, 90, 0}, Vec3{180, 0, 0}}) {
        const Mat3 m = MatFromEulerDeg(deg);
        const Mat3 back = MatFromEulerDeg(EulerDegFromMat(m));
        for (size_t i = 0; i < 3; ++i)
            for (size_t j = 0; j < 3; ++j) CHECK(back[i][j] == doctest::Approx(m[i][j]).epsilon(1e-3));
        const auto q = QuatFromMat(m);
        CHECK(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3] == doctest::Approx(1.0));
    }
}

TEST_CASE("Mirroring reflects pose, keeps hinges symmetric and syncs specs") {
    ProjectData p;
    const auto root = AddPart(p, "");
    const auto wing = AddPart(p, root);
    FindPart(p, wing)->transform.pos = {0.1f, 0.5f, 0.0f};
    FindPart(p, wing)->transform.rot_deg = {5, 0, 10};
    CHECK(MirrorEntity(p, root, 1).empty());
    const auto twin = MirrorEntity(p, wing, 1);
    REQUIRE(!twin.empty());
    CHECK(FindPart(p, twin)->transform.pos[1] == doctest::Approx(-0.5));
    CHECK(FindPart(p, twin)->transform.rot_deg[2] == doctest::Approx(-10));

    const auto thr = AddEngine(p, EngineKind::Thruster, root);
    p.engines[0].pos = {0, 0.3f, 0};
    p.engines[0].axis = {0, 1, 0};
    const auto hinge = AddEngine(p, EngineKind::Hinge, wing);
    MirrorEntity(p, thr, 1);
    MirrorEntity(p, hinge, 1);
    CHECK(p.engines[2].pos[1] == doctest::Approx(-0.3));
    CHECK(p.engines[2].axis[1] == doctest::Approx(-1));
    CHECK(p.engines[3].part_id == twin);
    CHECK(p.engines[3].axis[1] == doctest::Approx(1));

    p.engines[0].max_force = 77;
    SyncPartner(p, thr, 1);
    CHECK(p.engines[2].max_force == 77);
}

TEST_CASE("Removing a part removes its children, mounts and blueprint nodes") {
    ProjectData p;
    const auto root = AddPart(p, "");
    const auto child = AddPart(p, root);
    const auto eng = AddEngine(p, EngineKind::Hinge, child);
    AddSensor(p, SensorKind::RayFan, root);
    p.blueprint.nodes.push_back({.id = 1, .type = NodeType::EngineOutput, .source_entity_id = eng});
    p.blueprint.pins.push_back({2, 1, "in", PinKind::Input, {1}, 0});
    p.blueprint.links.push_back({3, 9, 2});
    CHECK(RemoveEntity(p, child));
    CHECK(p.parts.size() == 1);
    CHECK(p.engines.empty());
    CHECK(p.sensors.size() == 1);
    CHECK(p.blueprint.nodes.empty());
    CHECK(p.blueprint.links.empty());
    CHECK(!RemoveEntity(p, "nope"));
}
