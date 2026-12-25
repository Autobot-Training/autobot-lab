#include "studio/view/mounts.h"

#include "core/graph.h"
#include "core/placing.h"
#include "core/text.h"
#include "studio/view/shapes.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace boron::studio {

using core::Say;
using core::operator*;
using core::operator+;

namespace {

constexpr float kShareOfRobot = 0.05f;
constexpr float kFar = 0.25f;  // of the robot: further from its part than this is a likely mistake

glm::vec3 NormalOf(core::ProxyShape shape, const core::Vec3& half, const glm::vec3& at) {
    const float r = half[0], hz = half[2];
    switch (shape) {
        case core::ProxyShape::Sphere: return at;
        case core::ProxyShape::Box: {
            int axis = 0;
            float most = -1;
            for (int i = 0; i < 3; ++i) {
                const float share = std::abs(at[i]) / std::max(half[static_cast<size_t>(i)], 1e-9f);
                if (share > most) {
                    most = share;
                    axis = i;
                }
            }
            glm::vec3 n(0.0f);
            n[axis] = std::copysign(1.0f, at[axis]);
            return n;
        }
        case core::ProxyShape::Capsule: return at - glm::vec3(0, 0, std::clamp(at.z, -hz, hz));
        case core::ProxyShape::Cylinder: break;
    }
    // The end or the side, whichever is nearer.
    if (hz - std::abs(at.z) < r - glm::length(glm::vec2(at))) return {0, 0, std::copysign(1.0f, at.z)};
    return {at.x, at.y, 0};
}

float RobotSize(const core::ProjectData& p, std::span<const core::Rigid> parts) {
    float out = 0;
    for (size_t i = 0; i < p.parts.size() && i < parts.size(); ++i) {
        const auto& part = p.parts[i];
        const glm::vec3 from_first = ToGlm(parts[i].pos) - ToGlm(parts[0].pos);
        out = std::max(out, glm::length(from_first) + core::Length(ScaledExtents(part.half_extents, part.transform.scale)));
    }
    return out > 0 ? 2 * out : 1;
}

}  // namespace

std::vector<Mount> MountsOf(const core::ProjectData& p, std::span<const core::Rigid> parts) {
    std::vector<Mount> out;
    const auto add = [&](core::EntityKind kind, size_t index, const auto& e, const core::Mat3& rot) {
        core::Rigid offset;  // it may sit in a container, which moves with the part above it
        const core::RobotPart* part = core::OwningPart(p, e.part_id, &offset);
        const size_t i = part ? static_cast<size_t>(part - p.parts.data()) : parts.size();
        if (i < parts.size()) out.push_back({e.id, kind, index, parts[i] * offset * core::Rigid{rot, e.pos}});
    };
    for (size_t i = 0; i < p.engines.size(); ++i) add(core::EntityKind::Engine, i, p.engines[i], core::BasisFromX(p.engines[i].axis));
    for (size_t i = 0; i < p.sensors.size(); ++i) add(core::EntityKind::Sensor, i, p.sensors[i], core::MatFromEulerDeg(p.sensors[i].rot_deg));
    return out;
}

float MountSize(const core::ProjectData& p, std::span<const core::Rigid> parts) { return RobotSize(p, parts) * kShareOfRobot; }

SurfaceHit RaycastPart(const core::ProjectData& p, size_t i, const core::Rigid& pose, const Ray& ray, ModelCache* models) {
    const auto& part = p.parts[i];
    SurfaceHit out;
    if (const auto mesh = models && !part.glb_relpath.empty() ? models->Get(p.project_dir, part.glb_relpath) : nullptr) {
        out.distance = RaycastModel(*mesh, part.glb_node, glm::inverse(MeshModel(part, pose)), ray, &out.normal);
    } else {
        const core::Vec3 half = ScaledExtents(part.half_extents, part.transform.scale);
        const glm::mat4 to_local = glm::inverse(ShapeModel(part, pose));
        out.distance = RaycastShape(part.shape, half, to_local, ray);
        const glm::vec3 at(to_local * glm::vec4(ray.origin + ray.dir * out.distance, 1));
        out.normal = glm::transpose(glm::mat3(to_local)) * NormalOf(part.shape, half, at);
    }
    if (out.distance < 0) return {};
    const float length = glm::length(out.normal);
    out.normal = length > 1e-12f ? out.normal / length : -ray.dir;
    if (glm::dot(out.normal, ray.dir) > 0) out.normal = -out.normal;
    return out;
}

namespace {

struct OnPart {
    size_t index;
    core::Rigid pose;
    glm::vec3 middle;
};
std::optional<OnPart> PartOf(const core::ProjectData& p, const std::string& id) {
    const auto* part = core::OwningPart(p, id);
    if (!part) return std::nullopt;
    const core::Rigid pose = *core::EntityFrame(p, part->id);
    return OnPart{static_cast<size_t>(part - p.parts.data()), pose, glm::vec3(ShapeModel(*part, pose)[3])};
}

}  // namespace

bool PutOnSurface(core::ProjectData& p, const std::string& id, ModelCache* models) {
    const auto on = PartOf(p, id);
    const auto frame = core::EntityFrame(p, id);
    const auto ref = core::FindEntity(p, id);
    if (!on || !frame) return false;
    const auto& part = p.parts[on->index];
    const glm::vec3 now = ToGlm(frame->pos), out = ToGlm(frame->rot * core::Vec3{1, 0, 0});
    const float far = glm::length(now - on->middle) + 2 * core::Length(ScaledExtents(part.half_extents, part.transform.scale)) + 1e-3f;
    std::optional<glm::vec3> best;
    for (const glm::vec3& through : {now, on->middle}) {
        for (const float side : {1.0f, -1.0f}) {
            if (side < 0 && ref->kind == core::EntityKind::Sensor) continue;
            const Ray back{through + out * (far * side), -out * side};  // from outside, towards the part
            const SurfaceHit hit = RaycastPart(p, on->index, on->pose, back, models);
            if (hit.distance < 0) continue;
            const glm::vec3 at = back.origin + back.dir * hit.distance;
            if (!best || glm::length(at - now) < glm::length(*best - now)) best = at;
        }
        if (best) break;
    }
    if (!best || glm::length(*best - now) < 1e-4f) return false;
    core::SetEntityFrame(p, id, {frame->rot, FromGlm(*best)});
    return true;
}

void StartOnSurface(core::ProjectData& p, const std::string& sensor_id) {
    const auto on = PartOf(p, sensor_id);
    const auto frame = core::EntityFrame(p, sensor_id);
    if (!on || !frame) return;
    core::SetEntityFrame(p, sensor_id, {frame->rot, FromGlm(on->middle)});
    PutOnSurface(p, sensor_id, nullptr);
}

std::optional<core::Vec3> TargetPlace(const core::ProjectData& p, const core::SensorMount& s, std::span<const core::Rigid> obstacles, std::span<const core::Vec3> triggers) {
    const auto target = core::TargetOf(p, s);
    if (!target) return std::nullopt;
    const size_t i = target->index;
    if (target->kind == core::EntityKind::Trigger) return i < triggers.size() ? std::optional(triggers[i]) : std::nullopt;
    if (i >= obstacles.size()) return std::nullopt;
    const auto& o = p.obstacles[i];
    core::Vec3 middle = o.proxy_center;
    for (size_t k = 0; k < 3; ++k) middle[k] *= o.transform.scale[k];
    return obstacles[i].Apply(middle);
}

core::SensorReading LookAround(const core::ProjectData& p, std::span<const core::Rigid> parts, std::span<const core::Rigid> obstacles,
                               std::span<const core::Vec3> triggers, const Mount& sensor) {
    core::SensorMount s = p.sensors[sensor.index];
    if (s.kind == core::SensorKind::ObjectTracker) return core::TrackerReading(s, sensor.pose, TargetPlace(p, s, obstacles, triggers));
    s.num_rays = std::min(s.num_rays, s.kind == core::SensorKind::DepthGrid ? kEditGridSide : kEditRays);
    s.rows = std::min(s.rows, kEditGridSide);
    const core::RobotPart* own = core::OwningPart(p, s.part_id);
    const auto sees = [&](int group) { return (s.geomgroup_mask >> group & 1) != 0; };

    std::vector<glm::mat4> to_object;
    for (size_t i = 0; i < p.obstacles.size() && i < obstacles.size(); ++i) to_object.push_back(glm::inverse(ShapeModel(p.obstacles[i], obstacles[i])));

    core::SensorReading out;
    out.origin = sensor.pose.pos;
    out.nearest = s.max_range;
    for (const auto& dir : core::SensorRays(s)) {
        core::SensorReading::Ray r;
        r.dir = core::Normalized(sensor.pose.rot * dir);
        const Ray ray{ToGlm(out.origin), ToGlm(r.dir)};
        float best = -1;
        const auto keep = [&](float t) { if (t >= 0 && (best < 0 || t < best)) best = t; };
        if (sees(core::kGeomGroupTerrain)) keep(RaycastTerrain(p, ray, s.max_range));
        for (size_t i = 0; i < to_object.size(); ++i) {
            const auto& o = p.obstacles[i];
            if (sees(o.geomgroup)) keep(RaycastShape(o.shape, ScaledExtents(o.half_extents, o.transform.scale), to_object[i], ray));
        }
        for (size_t i = 0; sees(core::kGeomGroupRobot) && i < p.parts.size() && i < parts.size(); ++i) {
            if (&p.parts[i] != own) keep(RaycastPart(p, i, parts[i], ray, nullptr).distance);
        }
        for (size_t i = 0; sees(core::kGeomGroupTrigger) && i < p.triggers.size() && i < triggers.size(); ++i) {
            keep(RaycastShape(core::ProxyShape::Box, p.triggers[i].half_extents, glm::translate(glm::mat4(1.0f), -ToGlm(triggers[i])), ray));
        }
        r.hit = best >= s.min_range && best >= 0 && best <= s.max_range;
        r.distance = r.hit ? best : s.max_range;
        out.nearest = std::min(out.nearest, r.distance);
        out.rays.push_back(r);
    }
    return out;
}

std::map<std::string, std::string> MountProblems(const core::ProjectData& p, std::span<const core::Rigid> parts, ModelCache* models) {
    std::map<std::string, std::string> out;
    const float robot = RobotSize(p, parts);
    for (const auto& m : MountsOf(p, parts)) {
        const bool sensor = m.kind == core::EntityKind::Sensor;
        const std::string& name = sensor ? p.sensors[m.index].name : p.engines[m.index].name;
        const core::RobotPart* own = core::OwningPart(p, m.id);
        const size_t at = static_cast<size_t>(own - p.parts.data());
        // The pivot of a hinge or piston may well be beside what it moves.
        if (sensor || p.engines[m.index].kind == core::EngineKind::Thruster) {
            const glm::vec3 local(glm::inverse(ShapeModel(*own, parts[at])) * glm::vec4(ToGlm(m.pose.pos), 1));
            const glm::vec3 half = ToGlm(ScaledExtents(own->half_extents, own->transform.scale));
            // The half extents of round shapes are a radius and a half height.
            const bool box = own->shape == core::ProxyShape::Box;
            const glm::vec3 reach = box ? half : own->shape == core::ProxyShape::Sphere ? glm::vec3(half.x)
                                  : glm::vec3(half.x, half.x, half.z + (own->shape == core::ProxyShape::Capsule ? half.x : 0));
            const float away = glm::length(glm::max(glm::abs(local) - reach, glm::vec3(0)));
            if (away > kFar * robot) {
                char text[32];
                std::snprintf(text, sizeof(text), "%.2f", away);
                out[m.id] = Say("mount.far_away", {{"name", name}, {"distance", text}, {"part", own->name}});
                continue;
            }
        }
        if (!sensor || p.sensors[m.index].kind == core::SensorKind::ObjectTracker) continue;  // nothing blocks that one
        const glm::vec3 dir = ToGlm(m.pose.rot * core::Vec3{1, 0, 0});
        const Ray ray{ToGlm(m.pose.pos) + dir * (1e-3f * robot), dir};
        size_t blocked = parts.size();
        float nearest = p.sensors[m.index].max_range;
        for (size_t i = 0; i < p.parts.size() && i < parts.size(); ++i) {
            const float t = RaycastPart(p, i, parts[i], ray, models).distance;
            if (t < 0 || t >= nearest) continue;
            nearest = t;
            blocked = i;
        }
        if (blocked < parts.size()) out[m.id] = Say("mount.looks_into", {{"name", name}, {"part", p.parts[blocked].name}});
    }
    return out;
}

}  // namespace boron::studio
