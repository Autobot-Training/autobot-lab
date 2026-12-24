#include "core/air.h"

#include "core/scene_ops.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace boron::core {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kInducedDrag = 0.066f;   // of a wing 6 times as long as wide: 1 / (pi * 0.8 * 6)
constexpr float kStillAir = 0.1f;        // m/s; slower, the angles only jitter
constexpr float kBoxDrag = 1.05f, kRoundDrag = 0.47f, kSideDrag = 1.0f, kFlatEndDrag = 1.0f;

// 0 well below the stall angle, 1 well beyond it, from both sides.
float Stalled(float attack, float stall) {
    constexpr float kSharpness = 50;     // most of the change happens within 3 degrees
    const float below = std::exp(std::min(60.0f, -kSharpness * (attack - stall))), above = std::exp(std::min(60.0f, kSharpness * (attack + stall)));
    return std::clamp((1 + below + above) / ((1 + below) * (1 + above)), 0.0f, 1.0f);
}

}  // namespace

float AirDensity(float celsius, float height) {
    constexpr float kPressure = 101325, kGas = 287.05f, kGravity = 9.80665f;
    const float kelvin = std::max(1.0f, celsius + 273.15f);
    return kPressure * std::exp(-kGravity * height / (kGas * kelvin)) / (kGas * kelvin);
}

Gusts::Gusts(uint32_t seed, float amplitude) {
    // Slow and strong to quick and weak. Together the axes never exceed 1.
    constexpr std::array kStrength = {0.4f, 0.3f, 0.2f, 0.1f}, kSeconds = {9.0f, 3.7f, 1.6f, 0.6f};
    constexpr std::array kAxis = {0.7f, 0.65f, 0.29f};  // gusts are mostly level
    std::mt19937 random(seed ^ 0x57a9e11u);  // not the numbers that the sensors use
    const auto share = [&] { return static_cast<float>(random()) / 4294967296.0f; };  // the same on every system
    for (size_t axis = 0; axis < 3; ++axis) {
        for (size_t i = 0; i < 4; ++i) {
            const float rate = 2 * kPi / kSeconds[i] * (0.75f + 0.5f * share());
            waves_[axis][i] = {std::max(0.0f, amplitude) * kAxis[axis] * kStrength[i], rate, 2 * kPi * share()};
        }
    }
}

Vec3 Gusts::At(double seconds) const {
    Vec3 out = {0, 0, 0};
    for (size_t axis = 0; axis < 3; ++axis) {
        for (const Wave& w : waves_[axis]) if (w.strength > 0) out[axis] += w.strength * static_cast<float>(std::sin(w.rate * seconds + w.phase));
    }
    return out;
}

bool HasWingDirections(const AeroSurface& wing) {
    const Vec3 side = Cross(wing.normal_dir, wing.chord_dir);
    return Length(side) > 0.01f * Length(wing.normal_dir) * Length(wing.chord_dir) && Length(side) > 1e-9f;
}

AirForce WingForce(const AeroSurface& wing, const Vec3& flow, float density) {
    AirForce out;
    out.at = wing.center;
    out.flow = flow;
    const float speed = Length(flow);
    out.pressure = 0.5f * density * speed * speed;
    if (!HasWingDirections(wing)) return out;
    const Vec3 ahead = Normalized(wing.chord_dir), side = Normalized(Cross(wing.normal_dir, ahead)), up = Cross(ahead, side);
    // How the wing moves through the air. Air along the wing's length makes no lift.
    const float x = -Dot(flow, ahead), z = -Dot(flow, up);
    const float across = std::sqrt(x * x + z * z);
    if (speed > kStillAir) {
        out.attack = std::atan2(-z, x);
        out.sideslip = std::asin(std::clamp(-Dot(flow, side) / speed, -1.0f, 1.0f));
    }
    if (across < 1e-4f) return out;
    const float angle = std::atan2(-z, x), stall = std::clamp(wing.stall_deg, 1.0f, 90.0f) * kPi / 180;
    const float plate = Stalled(angle, stall);
    out.stalled = speed > kStillAir && std::abs(angle) > stall;
    const float cl = wing.cl0 + wing.cl_alpha * angle, sine = std::sin(angle);
    // Far beyond the stall `cl` is meaningless, and its share is 0.
    const float lift = plate > 0.9999f ? std::sin(2 * angle) : (1 - plate) * cl + plate * std::sin(2 * angle);
    const float drag = std::max(0.0f, wing.cd0) + (plate > 0.9999f ? 2 * sine * sine : (1 - plate) * kInducedDrag * cl * cl + plate * 2 * sine * sine);
    const float force = 0.5f * density * across * across * std::max(0.0f, wing.area);
    const Vec3 moving = ahead * (x / across) + up * (z / across);
    out.lift = (ahead * (-z / across) + up * (x / across)) * (force * lift);
    out.drag = moving * (-force * drag);
    return out;
}

Vec3 ShapeDrag(ProxyShape shape, const Vec3& half, const Vec3& flow, float density) {
    const float q = 0.5f * density;
    if (shape == ProxyShape::Sphere) return flow * (q * kRoundDrag * kPi * half[0] * half[0] * Length(flow));
    if (shape == ProxyShape::Box) {
        const auto one = [&](size_t i, size_t j, size_t k) { return q * kBoxDrag * 4 * half[j] * half[k] * std::abs(flow[i]) * flow[i]; };
        return {one(0, 1, 2), one(1, 0, 2), one(2, 0, 1)};
    }
    const bool capsule = shape == ProxyShape::Capsule;
    const float r = half[0], sideways = std::sqrt(flow[0] * flow[0] + flow[1] * flow[1]);
    const float side = q * kSideDrag * (4 * r * half[2] + (capsule ? kPi * r * r : 0)) * sideways;
    const float end = q * (capsule ? kRoundDrag : kFlatEndDrag) * kPi * r * r * std::abs(flow[2]);
    return {side * flow[0], side * flow[1], end * flow[2]};
}

Vec3 ShapeTurnDrag(ProxyShape shape, const Vec3& half, const Vec3& spin, float density) {
    if (shape == ProxyShape::Sphere) return {0, 0, 0};
    Vec3 size = half * 2.0f;
    if (shape != ProxyShape::Box) size = {2 * half[0], 2 * half[0], 2 * half[2] + (shape == ProxyShape::Capsule ? 2 * half[0] : 0)};
    const auto one = [&](size_t i, size_t j, size_t k) {
        const auto fourth = [](float v) { return v * v * v * v; };
        return -density / 64 * size[i] * (fourth(size[j]) + fourth(size[k])) * std::abs(spin[i]) * spin[i];
    };
    // Something round turns around its own middle without pushing any air.
    return {one(0, 1, 2), one(1, 0, 2), shape == ProxyShape::Box ? one(2, 0, 1) : 0.0f};
}

AeroSurface WingOfShape(const RobotPart& part) {
    AeroSurface out;
    if (part.shape != ProxyShape::Box) return out;
    Vec3 half, center;
    for (size_t i = 0; i < 3; ++i) {
        half[i] = std::abs(part.half_extents[i] * part.transform.scale[i]);
        center[i] = part.proxy_center[i] * part.transform.scale[i];
    }
    // Of equally thin sides, the one that points up.
    size_t thin = 2;
    for (const size_t i : {size_t{1}, size_t{0}}) if (half[i] < 0.99f * half[thin]) thin = i;
    const size_t chord = thin == 0 ? 2 : 0;
    out.normal_dir = out.chord_dir = {0, 0, 0};
    out.normal_dir[thin] = 1;
    out.chord_dir[chord] = 1;
    out.area = 4 * half[(thin + 1) % 3] * half[(thin + 2) % 3];
    out.center = center;
    return out;
}

}  // namespace boron::core
