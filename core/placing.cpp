#include "core/placing.h"

#include "core/scene_ops.h"

#include <algorithm>
#include <cmath>

namespace boron::core {

namespace {

Mat3 RobotAxes(const ProjectData& p) { return RigidFrom(p.robot_pose).rot; }

Mat3 FromColumns(const Vec3& x, const Vec3& y, const Vec3& z) { return Transposed({x, y, z}); }

// Looks along `dir` without leaning to a side. Straight up or down, its left is the robot's left.
Mat3 Level(const Vec3& dir) {
    const Vec3 x = Normalized(dir, {1, 0, 0});
    const Vec3 y = std::abs(x[2]) > 0.9999f ? Vec3{0, 1, 0} : Normalized(Cross({0, 0, 1}, x));
    const Vec3 across = Normalized(y - x * Dot(x, y));
    return FromColumns(x, across, Cross(x, across));
}

// `rot` is in the robot's axes.
void SetAxes(ProjectData& p, std::string_view id, const Mat3& rot) {
    if (auto frame = EntityFrame(p, id)) SetEntityFrame(p, id, {RobotAxes(p) * rot, frame->pos});
}

std::optional<Mat3> AxesOf(const ProjectData& p, std::string_view id) {
    const auto frame = EntityFrame(p, id);
    if (!frame) return std::nullopt;
    return Transposed(RobotAxes(p)) * frame->rot;
}

Mat3 RollBy(float rad) {
    const float c = std::cos(rad), s = std::sin(rad);
    return {{{1, 0, 0}, {0, c, -s}, {0, s, c}}};
}

// Without the last digits that come from calculating, and without -0.
float Tidy(float deg) {
    const float out = std::round(deg * 100) / 100;
    return out == 0 || out == -180 ? std::abs(out) : out;
}

}  // namespace

Vec3 VectorOf(Direction d) {
    static constexpr Vec3 kAll[] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {-1, 0, 0}, {0, -1, 0}, {0, 0, -1}};
    return kAll[static_cast<size_t>(d)];
}

void PointAlong(ProjectData& p, std::string_view id, const Vec3& dir) { SetAxes(p, id, Level(dir)); }

void TurnAround(ProjectData& p, std::string_view id) {
    if (const auto axes = AxesOf(p, id)) SetAxes(p, id, *axes * Mat3{{{-1, 0, 0}, {0, -1, 0}, {0, 0, 1}}});
}

Vec3 PointsAlong(const ProjectData& p, std::string_view id) {
    const auto axes = AxesOf(p, id);
    return axes ? *axes * Vec3{1, 0, 0} : Vec3{1, 0, 0};
}

std::optional<Direction> DirectionOf(const ProjectData& p, std::string_view id) {
    const Vec3 at = PointsAlong(p, id);
    for (int i = 0; i < 6; ++i) {
        const auto d = static_cast<Direction>(i);
        if (Length(at - VectorOf(d)) < 1e-3f) return d;
    }
    return std::nullopt;
}

TurnTilt AnglesOf(const ProjectData& p, std::string_view id) {
    const Vec3 at = PointsAlong(p, id);
    TurnTilt out;
    out.tilt = Tidy(std::asin(std::clamp(at[2], -1.0f, 1.0f)) / kDegToRad);
    if (std::hypot(at[0], at[1]) > 1e-3f) out.turn = Tidy(std::atan2(at[1], at[0]) / kDegToRad);
    return out;
}

void SetAngles(ProjectData& p, std::string_view id, const TurnTilt& angles) {
    const auto axes = AxesOf(p, id);
    if (!axes) return;
    const Mat3 lean = Transposed(Level(*axes * Vec3{1, 0, 0})) * *axes;
    const float turn = angles.turn * kDegToRad, tilt = angles.tilt * kDegToRad;
    SetAxes(p, id, Level({std::cos(tilt) * std::cos(turn), std::cos(tilt) * std::sin(turn), std::sin(tilt)}) * RollBy(std::atan2(lean[2][1], lean[1][1])));
}

void PlaceOnSurface(ProjectData& p, std::string_view id, const Vec3& point, const Vec3& normal, bool turn) {
    const auto frame = EntityFrame(p, id);
    if (!frame) return;
    SetEntityFrame(p, id, {frame->rot, point});
    if (turn) PointAlong(p, id, Transposed(RobotAxes(p)) * Normalized(normal));
}

void MoveByEngine(const ProjectData& p, std::string_view engine_id, float value, std::vector<Rigid>& parts) {
    const auto ref = FindEntity(p, engine_id);
    const RobotPart* moved = ref && ref->kind == EntityKind::Engine ? OwningPart(p, engine_id) : nullptr;
    if (!moved || p.engines[ref->index].kind == EngineKind::Thruster) return;
    const Rigid frame = *EntityFrame(p, engine_id);
    Rigid step;
    if (p.engines[ref->index].kind == EngineKind::Hinge) step.rot = RollBy(value * kDegToRad);
    else step.pos = {value, 0, 0};
    const Rigid motion = frame * step * Inverse(frame);
    for (size_t i = 0; i < p.parts.size() && i < parts.size(); ++i) {
        if (IsWithin(p, p.parts[i].id, moved->id)) parts[i] = motion * parts[i];
    }
}

}  // namespace boron::core
