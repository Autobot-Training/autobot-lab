#include "core/simulation.h"

#include "core/scene_ops.h"

#include <mujoco/mujoco.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

namespace boron::core {

namespace {

constexpr uint32_t kMaxRays = 1024;
constexpr double kRadToDeg = 180 / mjPI;

Vec3 ToVec(const mjtNum* v) { return {static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])}; }

Rigid BodyPose(const mjData* d, int body) {
    Rigid r;
    for (size_t i = 0; i < 3; ++i) r.rot[i] = ToVec(d->xmat + 9 * body + 3 * i);
    r.pos = ToVec(d->xpos + 3 * body);
    return r;
}

// Velocity of the point of a body that is now at `at`.
Vec3 PointVelocity(const mjModel* m, const mjData* d, int body, const Vec3& at) {
    mjtNum v[6];  // rotation, then movement, in world directions
    mj_objectVelocity(m, d, mjOBJ_XBODY, body, v, 0);
    return ToVec(v + 3) + Cross(ToVec(v), at - ToVec(d->xpos + 3 * body));
}

}  // namespace

std::vector<Vec3> SensorRays(const SensorMount& s) {
    const uint32_t n = std::clamp(s.num_rays, 1u, kMaxRays);
    const float fov = std::clamp(s.fov_deg, 0.0f, 360.0f) * kDegToRad;
    std::vector<Vec3> out;
    if (s.kind == SensorKind::Altimeter || n == 1) {
        out.push_back({1, 0, 0});
    } else if (s.kind == SensorKind::ConeSonar) {
        // Evenly spread over the cone, starting at its middle.
        for (uint32_t i = 0; i < n; ++i) {
            const float off = 0.5f * fov * std::sqrt(static_cast<float>(i) / static_cast<float>(n - 1));
            const float around = 2.39996323f * static_cast<float>(i);
            out.push_back({std::cos(off), std::sin(off) * std::cos(around), std::sin(off) * std::sin(around)});
        }
    } else {
        // Over a full circle the last ray must not land on the first.
        const bool circle = fov > 359.9f * kDegToRad;
        const float step = fov / static_cast<float>(circle ? n : n - 1);
        for (uint32_t i = 0; i < n; ++i) {
            const float a = -0.5f * fov + step * static_cast<float>(i);
            out.push_back({std::cos(a), std::sin(a), 0});
        }
    }
    return out;
}

struct Simulation::State {
    struct FreeData { void operator()(mjData* d) const { mj_deleteData(d); } };
    struct Mount {
        int body = -1;               // -1 = not on the robot
        Rigid local;
        std::vector<Vec3> dirs;      // in that body
        double next_update = 0;
    };

    std::shared_ptr<const PreparedScene> scene;
    std::unique_ptr<mjData, FreeData> data;
    std::vector<Mount> mounts;
    std::mt19937 random;
    // Reused by every reading.
    std::vector<mjtNum> dirs, distances;
    std::vector<int> geoms;
};

Simulation::Simulation() : s_(std::make_unique<State>()) {}
Simulation::~Simulation() = default;

std::shared_ptr<const PreparedScene> PrepareScene(const ProjectData& p, Driver driver, std::string& out_error) {
    auto scene = std::make_shared<PreparedScene>();
    scene->project = p;
    if (!CompileScene(p, driver, scene->compiled, out_error)) return nullptr;
    return scene;
}

std::unique_ptr<Simulation> Simulation::Create(const ProjectData& p, Driver driver, std::string& out_error) {
    auto scene = PrepareScene(p, driver, out_error);
    return scene ? Create(std::move(scene), out_error) : nullptr;
}

std::unique_ptr<Simulation> Simulation::Create(std::shared_ptr<const PreparedScene> scene, std::string& out_error) {
    std::unique_ptr<Simulation> sim(new Simulation());
    State& s = *sim->s_;
    s.scene = std::move(scene);
    const ProjectData& p = s.scene->project;
    s.data.reset(mj_makeData(s.scene->compiled.model.get()));
    if (!s.data) {
        out_error = "not enough memory";
        return nullptr;
    }
    for (const auto& sensor : p.sensors) {
        auto& mount = s.mounts.emplace_back();
        Rigid offset;
        if (const auto* part = OwningPart(p, sensor.id, &offset)) {
            mount.body = s.scene->compiled.parts[static_cast<size_t>(part - p.parts.data())];
            mount.local = offset * Rigid{MatFromEulerDeg(sensor.rot_deg), sensor.pos};
            for (const Vec3& dir : SensorRays(sensor)) mount.dirs.push_back(mount.local.rot * dir);
        }
        sim->readings_.emplace_back();
    }
    sim->Reset();
    return sim;
}

void Simulation::Reset(uint32_t seed) {
    const mjModel* m = s_->scene->compiled.model.get();
    mj_resetDataKeyframe(m, s_->data.get(), 0);
    mj_forward(m, s_->data.get());
    s_->random.seed(seed);
    UpdateSensors(true);
}

bool Simulation::Step() {
    mjData* d = s_->data.get();
    mj_step(s_->scene->compiled.model.get(), d);
    // MuJoCo starts over by itself after an impossible number, and counts it here.
    for (const int w : {mjWARN_BADQPOS, mjWARN_BADQVEL, mjWARN_BADQACC, mjWARN_BADCTRL}) {
        if (d->warning[w].number > 0) {
            Reset();
            return false;
        }
    }
    UpdateSensors(false);
    return true;
}

const PreparedScene& Simulation::Scene() const { return *s_->scene; }
double Simulation::Time() const { return s_->data->time; }
uint64_t Simulation::Memory() const { return s_->data->nbuffer + s_->data->narena; }
double Simulation::TimeStep() const { return s_->scene->compiled.model->opt.timestep; }

Rigid Simulation::PartPose(size_t i) const { return BodyPose(s_->data.get(), s_->scene->compiled.parts[i]); }

Rigid Simulation::ObstaclePose(size_t i) const {
    const auto& at = s_->scene->compiled.obstacles[i];
    return BodyPose(s_->data.get(), at.body) * at.local;
}

void Simulation::SetCommand(size_t i, float value) {
    const auto& engine = s_->scene->compiled.engines[i];
    if (engine.actuator < 0 || !std::isfinite(value)) return;
    const bool hinge = s_->scene->project.engines[i].kind == EngineKind::Hinge;
    const double unit = engine.control == EngineControl::Power ? 100 : hinge ? kRadToDeg : 1;
    const mjtNum* range = s_->scene->compiled.model->actuator_ctrlrange + 2 * engine.actuator;
    s_->data->ctrl[engine.actuator] = std::clamp(static_cast<double>(value) / unit, range[0], range[1]);
}

void Simulation::ReleaseEngines() {
    const mjModel* m = s_->scene->compiled.model.get();
    std::copy_n(m->key_ctrl, m->nu, s_->data->ctrl);
}

EngineState Simulation::Engine(size_t i) const {
    const mjModel* m = s_->scene->compiled.model.get();
    const mjData* d = s_->data.get();
    const auto& engine = s_->scene->compiled.engines[i];
    EngineState out;
    out.control = engine.control;
    if (engine.actuator < 0) return out;
    out.works = true;
    const double turn = s_->scene->project.engines[i].kind == EngineKind::Hinge ? kRadToDeg : 1;
    const double unit = engine.control == EngineControl::Power ? 100 : turn;
    out.command = static_cast<float>(d->ctrl[engine.actuator] * unit);
    out.lowest = static_cast<float>(m->actuator_ctrlrange[2 * engine.actuator] * unit);
    out.highest = static_cast<float>(m->actuator_ctrlrange[2 * engine.actuator + 1] * unit);
    out.force = static_cast<float>(d->actuator_force[engine.actuator]);
    if (engine.joint >= 0) {
        out.position = static_cast<float>(d->qpos[m->jnt_qposadr[engine.joint]] * turn);
        out.speed = static_cast<float>(d->qvel[m->jnt_dofadr[engine.joint]] * turn);
    }
    return out;
}

PartState Simulation::Part(size_t i) const {
    const mjModel* m = s_->scene->compiled.model.get();
    const mjData* d = s_->data.get();
    const int body = s_->scene->compiled.parts[i];
    const Vec3 at = ToVec(d->xpos + 3 * body);
    PartState out;
    out.speed = Length(PointVelocity(m, d, body, at));
    out.height = at[2] - TerrainHeightAt(s_->scene->project, at[0], at[1]);
    if (const int joint = s_->scene->compiled.rollers[i]; joint >= 0) {
        const mjtNum* v = d->qvel + m->jnt_dofadr[joint];
        out.spin = static_cast<float>((m->jnt_type[joint] == mjJNT_BALL ? mju_norm3(v) : std::abs(v[0])) * kRadToDeg);
    }
    for (int c = 0; c < d->ncon; ++c) {
        const mjContact& contact = d->contact[c];
        if (contact.geom[0] < 0 || contact.geom[1] < 0 || contact.efc_address < 0) continue;
        const int a = m->geom_bodyid[contact.geom[0]], b = m->geom_bodyid[contact.geom[1]];
        if ((a != body && b != body) || m->body_rootid[a] == m->body_rootid[b]) continue;
        mjtNum force[6];
        mj_contactForce(m, d, c, force);
        out.touching = true;
        out.contact_force += static_cast<float>(mju_norm3(force));
    }
    return out;
}

void Simulation::UpdateSensors(bool all) {
    const double now = s_->data->time;
    for (size_t i = 0; i < s_->mounts.size(); ++i) {
        auto& mount = s_->mounts[i];
        if (all) mount.next_update = 0;
        // Half a step of slack, so that rounding never delays an update by a whole step.
        if (mount.body < 0 || now + 0.5 * TimeStep() < mount.next_update) continue;
        Read(i);
        const double every = 1.0 / std::max(1u, s_->scene->project.sensors[i].update_hz);
        mount.next_update = std::max(mount.next_update + every, now);
    }
}

void Simulation::Read(size_t i) {
    const mjModel* m = s_->scene->compiled.model.get();
    mjData* d = s_->data.get();
    const SensorMount& spec = s_->scene->project.sensors[i];
    const auto& mount = s_->mounts[i];
    SensorReading& out = readings_[i];

    const Rigid body = BodyPose(d, mount.body);
    out.origin = body.Apply(mount.local.pos);
    out.rays.resize(mount.dirs.size());
    s_->dirs.resize(3 * mount.dirs.size());
    s_->distances.resize(mount.dirs.size());
    s_->geoms.resize(mount.dirs.size());
    for (size_t r = 0; r < mount.dirs.size(); ++r) {
        out.rays[r].dir = Normalized(body.rot * mount.dirs[r]);
        for (size_t k = 0; k < 3; ++k) s_->dirs[3 * r + k] = out.rays[r].dir[k];
    }
    mjtByte groups[mjNGROUP];
    for (int g = 0; g < mjNGROUP; ++g) groups[g] = spec.geomgroup_mask >> g & 1;
    const mjtNum origin[3] = {out.origin[0], out.origin[1], out.origin[2]};
    mj_multiRay(m, d, origin, s_->dirs.data(), groups, 1, mount.body, s_->geoms.data(), s_->distances.data(), nullptr,
                static_cast<int>(out.rays.size()), spec.max_range);

    const Vec3 own_velocity = PointVelocity(m, d, mount.body, out.origin);
    std::normal_distribution<float> noise(0, 1);
    std::uniform_real_distribution<float> chance(0, 1);
    out.nearest = spec.max_range;
    for (size_t r = 0; r < out.rays.size(); ++r) {
        auto& ray = out.rays[r];
        const float distance = static_cast<float>(s_->distances[r]);
        // Closer than the blind zone, the sensor sees nothing.
        ray.hit = s_->geoms[r] >= 0 && distance >= spec.min_range && distance <= spec.max_range;
        if (ray.hit && spec.dropout > 0 && chance(s_->random) < spec.dropout) ray.hit = false;
        ray.distance = spec.max_range;
        ray.closing = 0;
        if (!ray.hit) continue;
        ray.distance = distance;
        if (spec.noise_std > 0) ray.distance = std::clamp(distance + spec.noise_std * noise(s_->random), spec.min_range, spec.max_range);
        if (spec.kind == SensorKind::DopplerRadar) {
            const Vec3 at = out.origin + ray.dir * distance;
            ray.closing = Dot(own_velocity - PointVelocity(m, d, m->geom_bodyid[s_->geoms[r]], at), ray.dir);
        }
        out.nearest = std::min(out.nearest, ray.distance);
    }
}

}  // namespace boron::core
