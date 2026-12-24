#pragma once

#include "core/scene_data.h"

#include <array>
#include <cmath>

// Small rigid-transform helpers so core/ needs no graphics math library.
namespace boron::core {

inline constexpr float kDegToRad = 0.017453292519943295f;

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec3 operator*(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline float Dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline float Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
inline Vec3 Normalized(const Vec3& a, const Vec3& fallback = {0, 0, 1}) {
    const float n = Length(a);
    return n > 1e-9f ? a * (1.0f / n) : fallback;
}

using Mat3 = std::array<Vec3, 3>;  // rows

inline Vec3 operator*(const Mat3& m, const Vec3& v) { return {Dot(m[0], v), Dot(m[1], v), Dot(m[2], v)}; }
inline Mat3 Transposed(const Mat3& m) {
    return {{{m[0][0], m[1][0], m[2][0]}, {m[0][1], m[1][1], m[2][1]}, {m[0][2], m[1][2], m[2][2]}}};
}
inline Mat3 operator*(const Mat3& a, const Mat3& b) {
    const Mat3 t = Transposed(b);
    Mat3 r{};
    for (size_t i = 0; i < 3; ++i) r[i] = {Dot(a[i], t[0]), Dot(a[i], t[1]), Dot(a[i], t[2])};
    return r;
}

// R = Rz * Ry * Rx
inline Mat3 MatFromEulerDeg(const Vec3& deg) {
    const float cx = std::cos(deg[0] * kDegToRad), sx = std::sin(deg[0] * kDegToRad);
    const float cy = std::cos(deg[1] * kDegToRad), sy = std::sin(deg[1] * kDegToRad);
    const float cz = std::cos(deg[2] * kDegToRad), sz = std::sin(deg[2] * kDegToRad);
    return {{{cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx},
             {sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx},
             {-sy, cy * sx, cy * cx}}};
}

inline Vec3 EulerDegFromMat(const Mat3& m) {
    const float sy = -m[2][0];
    Vec3 r{};
    if (std::abs(sy) < 0.99999f) {
        r = {std::atan2(m[2][1], m[2][2]), std::asin(sy), std::atan2(m[1][0], m[0][0])};
    } else {  // gimbal lock: put everything in Z
        r = {0.0f, std::copysign(1.57079633f, sy), std::atan2(-m[0][1], m[1][1])};
    }
    return r * (1.0f / kDegToRad);
}

// (w, x, y, z), as MuJoCo expects
inline std::array<float, 4> QuatFromMat(const Mat3& m) {
    std::array<float, 4> q{};
    const float tr = m[0][0] + m[1][1] + m[2][2];
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.0f) * 2;
        q = {0.25f * s, (m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s};
    } else {
        size_t i = m[1][1] > m[0][0] ? 1 : 0;
        if (m[2][2] > m[i][i]) i = 2;
        const size_t j = (i + 1) % 3, k = (i + 2) % 3;
        const float s = std::sqrt(1.0f + m[i][i] - m[j][j] - m[k][k]) * 2;
        q[0] = (m[k][j] - m[j][k]) / s;
        q[i + 1] = 0.25f * s;
        q[j + 1] = (m[j][i] + m[i][j]) / s;
        q[k + 1] = (m[k][i] + m[i][k]) / s;
    }
    return q;
}

inline Mat3 MatFromQuat(const std::array<float, 4>& q) {
    const auto [w, x, y, z] = q;
    return {{{1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
             {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
             {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)}}};
}

struct Rigid {
    Mat3 rot = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    Vec3 pos = {0, 0, 0};

    Vec3 Apply(const Vec3& p) const { return rot * p + pos; }
    Vec3 ApplyInverse(const Vec3& p) const { return Transposed(rot) * (p - pos); }
    Rigid operator*(const Rigid& b) const { return {rot * b.rot, Apply(b.pos)}; }
};

inline Rigid Inverse(const Rigid& r) {
    const Mat3 t = Transposed(r.rot);
    return {t, t * (r.pos * -1.0f)};
}

// A rotation whose +X is `x`.
inline Mat3 BasisFromX(const Vec3& x) {
    const Vec3 a = Normalized(x, {1, 0, 0});
    const Vec3 b = Normalized(Cross(std::abs(a[2]) < 0.9f ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, a));
    const Vec3 c = Cross(a, b);
    return {{{a[0], b[0], c[0]}, {a[1], b[1], c[1]}, {a[2], b[2], c[2]}}};
}

inline Rigid RigidFrom(const Transform& t) { return {MatFromEulerDeg(t.rot_deg), t.pos}; }

}  // namespace boron::core
