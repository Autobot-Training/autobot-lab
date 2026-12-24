#pragma once

#include "studio/view/mesh.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace boron::studio {

// Z-up orbit camera.
struct OrbitCamera {
    glm::vec3 target{0.0f, 0.0f, 2.0f};
    float yaw = -2.2f;     // rad
    float pitch = 0.45f;   // rad above the horizon
    float distance = 40.0f;

    glm::vec3 Eye() const {
        return target + distance * glm::vec3(std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch));
    }
    glm::mat4 View() const { return glm::lookAt(Eye(), target, glm::vec3(0, 0, 1)); }
    glm::mat4 Projection(float aspect) const {
        return glm::perspectiveRH_ZO(glm::radians(50.0f), aspect, std::max(0.01f, distance * 0.01f), distance * 20.0f + 500.0f);
    }

    void Orbit(float dx, float dy) {
        yaw -= dx * 0.006f;
        pitch = std::clamp(pitch + dy * 0.006f, -1.5f, 1.5f);
    }
    void Pan(float dx, float dy, float view_height) {
        const glm::mat4 v = View();
        const glm::vec3 right(v[0][0], v[1][0], v[2][0]), up(v[0][1], v[1][1], v[2][1]);
        const float per_px = 2.0f * distance * std::tan(glm::radians(25.0f)) / std::max(1.0f, view_height);
        target += (-dx * right + dy * up) * per_px;
    }
    void Zoom(float wheel) { distance = std::clamp(distance * std::pow(0.88f, wheel), 0.2f, 800.0f); }

    // `ndc` is (-1..1, -1..1) with +Y up.
    Ray RayAt(glm::vec2 ndc, float aspect) const {
        const glm::mat4 inv = glm::inverse(Projection(aspect) * View());
        const glm::vec4 a = inv * glm::vec4(ndc, 0, 1), b = inv * glm::vec4(ndc, 1, 1);
        const glm::vec3 p0 = glm::vec3(a) / a.w, p1 = glm::vec3(b) / b.w;
        return {p0, glm::normalize(p1 - p0)};
    }
};

// A short move from one view to another: fast at first, then settling.
class CameraGlide {
public:
    static constexpr float kSeconds = 0.25f;

    void Start(const OrbitCamera& from, const OrbitCamera& to) {
        from_ = from;
        to_ = to;
        // Turn the short way round.
        from_.yaw = to.yaw + std::remainder(from.yaw - to.yaw, glm::two_pi<float>());
        time_ = 0;
    }
    void Stop() { time_ = kSeconds; }
    // Moves the whole glide, when what it follows moved.
    void Shift(const glm::vec3& by) {
        from_.target += by;
        to_.target += by;
    }
    bool Active() const { return time_ < kSeconds; }

    void Step(OrbitCamera& camera, float dt) {
        if (!Active()) return;
        time_ += dt;
        if (!Active()) {
            camera = to_;
            return;
        }
        const float left = 1.0f - time_ / kSeconds;
        const float t = 1.0f - left * left * left;
        camera.target = glm::mix(from_.target, to_.target, t);
        camera.yaw = glm::mix(from_.yaw, to_.yaw, t);
        camera.pitch = glm::mix(from_.pitch, to_.pitch, t);
        camera.distance = from_.distance * std::pow(to_.distance / from_.distance, t);  // even zoom speed
    }

private:
    OrbitCamera from_, to_;
    float time_ = kSeconds;
};

}  // namespace boron::studio
