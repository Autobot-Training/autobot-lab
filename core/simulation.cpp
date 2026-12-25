#include "core/simulation.h"

#include "core/graph.h"
#include "core/scene_ops.h"
#include "core/text.h"
#include "core/touch_rules.h"

#include <mujoco/mujoco.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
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

using Input = PreparedScene::Input;

Input::Kind KindOf(const Signal& s, EntityKind source) {
    static const std::map<std::string, Input::Kind, std::less<>> kKinds = {
        {"goal_dir", Input::Kind::GoalDirection}, {"goal_dist", Input::Kind::GoalDistance}, {"velocity", Input::Kind::Velocity},
        {"gyro", Input::Kind::TurnRate}, {"accel", Input::Kind::Acceleration}, {"gravity_dir", Input::Kind::Gravity},
        {"altitude", Input::Kind::Altitude}, {"contact", Input::Kind::Contact}, {"contact_force", Input::Kind::ContactForce},
        {"airflow", Input::Kind::Airflow}, {"attack_angle", Input::Kind::AttackAngle}, {"sideslip", Input::Kind::Sideslip},
        {"dynamic_pressure", Input::Kind::Pressure}, {"force", Input::Kind::EngineForce}, {"position", Input::Kind::EnginePosition},
        {"speed", Input::Kind::EngineSpeed}};
    return source == EntityKind::Sensor ? Input::Kind::Reading : kKinds.at(s.key);
}

}  // namespace

std::vector<Vec3> SensorRays(const SensorMount& s) {
    const uint32_t n = std::clamp(s.num_rays, 1u, kMaxRays);
    const float fov = std::clamp(s.fov_deg, 0.0f, 360.0f) * kDegToRad;
    std::vector<Vec3> out;
    if (s.kind == SensorKind::DepthGrid) {
        const auto [columns, rows] = GridOf(s);
        const float up = std::clamp(s.fov_up_deg, 0.0f, 180.0f) * kDegToRad;
        const auto at = [](uint32_t i, uint32_t count, float angle) { return count == 1 ? 0.0f : angle * (static_cast<float>(i) / static_cast<float>(count - 1) - 0.5f); };
        for (uint32_t r = 0; r < rows; ++r) {
            const float pitch = -at(r, rows, up);
            for (uint32_t c = 0; c < columns; ++c) {
                const float yaw = at(c, columns, fov);
                out.push_back({std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)});
            }
        }
    } else if (s.kind == SensorKind::Altimeter || s.kind == SensorKind::ObjectTracker || n == 1) {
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

SensorReading TrackerReading(const SensorMount& s, const Rigid& at, const std::optional<Vec3>& target) {
    SensorReading out;
    out.origin = at.pos;
    out.nearest = s.max_range;
    auto& ray = out.rays.emplace_back();
    ray.dir = at.rot * Vec3{1, 0, 0};
    ray.distance = s.max_range;
    if (!target) return out;
    const Vec3 way = *target - at.pos;
    const float distance = Length(way);
    const Vec3 dir = distance > 1e-6f ? way * (1 / distance) : ray.dir;
    const float angle = std::acos(std::clamp(Dot(dir, ray.dir), -1.0f, 1.0f));
    ray.dir = dir;
    if (distance < s.min_range || distance > s.max_range || angle > 0.5f * std::clamp(s.fov_deg, 0.0f, 360.0f) * kDegToRad + 1e-3f) return out;
    ray.hit = true;
    ray.distance = out.nearest = distance;
    out.toward = Transposed(at.rot) * dir;
    return out;
}

struct Simulation::State {
    struct FreeData { void operator()(mjData* d) const { mj_deleteData(d); } };
    struct Mount {
        int body = -1;               // -1 = not on the robot
        Rigid local;
        std::vector<Vec3> dirs;      // in that body
        double next_update = 0;
        std::optional<EntityRef> target;  // of an ObjectTracker
    };

    std::shared_ptr<const PreparedScene> scene;
    std::unique_ptr<mjData, FreeData> data;
    std::vector<Mount> mounts;
    std::mt19937 random;
    std::vector<int> robot_geoms, object_geoms, goal_geoms, kill_geoms;
    std::vector<int> wary_geoms;     // of the robot, that should not touch objects
    std::vector<TouchRules> touch;   // by part
    std::vector<int> part_of_body;   // -1 = not one of the robot
    bool touches_cost = false;
    int terrain_geom = -1;
    Vec3 up = {0, 0, 1};             // the world's up when the robot stands, seen from the robot
    float robot_size = 0, lowest_ground = 0;
    // Things the air pushes: the parts of the robot in their order, then the objects that can move.
    struct InAir {
        int body = 0;
        Rigid local;                 // of the part or object, in that body
        Vec3 center;                 // of its shape, in the part
        ProxyShape shape = ProxyShape::Box;
        Vec3 half;
        float drag = 1;
        const AeroSurface* wing = nullptr;
    };
    std::vector<InAir> in_air;
    Gusts gusts;

    struct Follower { size_t engine; float share; };
    std::vector<std::vector<Follower>> followers;  // by engine

    // Between what MuJoCo is told and a command of -1 to 1.
    double ControlFor(size_t i, float command) const {
        const EngineMount& e = scene->project.engines[i];
        if (scene->compiled.engines[i].control == EngineControl::Power) return static_cast<double>(command);
        return static_cast<double>(PositionFor(e, command)) / (e.kind == EngineKind::Hinge ? kRadToDeg : 1);
    }
    float CommandOf(size_t i) const {
        const EngineMount& e = scene->project.engines[i];
        const double now = data->ctrl[scene->compiled.engines[i].actuator];
        if (scene->compiled.engines[i].control == EngineControl::Power) return static_cast<float>(now);
        return CommandFor(e, static_cast<float>(now * (e.kind == EngineKind::Hinge ? kRadToDeg : 1)));
    }
    void SetControl(size_t i, double value) {
        const int a = scene->compiled.engines[i].actuator;
        if (a < 0 || !std::isfinite(value)) return;
        const mjtNum* range = scene->compiled.model->actuator_ctrlrange + 2 * a;
        data->ctrl[a] = std::clamp(value, range[0], range[1]);
    }

    Vec3 Wind() const {
        const auto& steady = scene->project.sim.base_wind;
        return Vec3{steady[0], steady[1], steady[2]} + gusts.At(data->time);
    }
    // In world directions.
    AirForce Air(const InAir& a, const Vec3& wind) const {
        const mjModel* m = scene->compiled.model.get();
        const Rigid pose = BodyPose(data.get(), a.body) * a.local;
        const Vec3 at = pose.Apply(a.wing ? a.wing->center : a.center);
        const float density = AirDensity(scene->project.sim.ambient_temp_celsius, at[2]);
        const Mat3 in = Transposed(pose.rot);
        const Vec3 flow = in * (wind - PointVelocity(m, data.get(), a.body, at));
        AirForce out;
        if (a.wing) {
            out = WingForce(*a.wing, flow, density);
        } else {
            out.flow = flow;
            out.pressure = 0.5f * density * Dot(flow, flow);
            out.drag = ShapeDrag(a.shape, a.half, flow, density) * a.drag;
        }
        out.at = at;
        out.lift = pose.rot * out.lift;
        out.drag = pose.rot * out.drag;
        out.flow = pose.rot * out.flow;
        return out;
    }

    // Reused by every reading.
    std::vector<mjtNum> dirs, distances;
    std::vector<int> geoms;
    std::vector<char> costly;        // by part

    const TouchRules* RulesOf(int geom) const {
        const int part = part_of_body[static_cast<size_t>(scene->compiled.model->geom_bodyid[geom])];
        return part < 0 ? nullptr : &touch[static_cast<size_t>(part)];
    }
    // Every contact of the robot with something else: fn(its geom, the other one, the rule for it).
    void EachTouch(const auto& fn) const {
        for (int c = 0; c < data->ncon; ++c) {
            const mjContact& contact = data->contact[c];
            if (contact.geom[0] < 0 || contact.geom[1] < 0 || contact.dist > 0) continue;
            int mine = contact.geom[0], other = contact.geom[1];
            if (!RulesOf(mine)) std::swap(mine, other);
            const TouchRules* rules = RulesOf(mine);
            if (!rules || RulesOf(other)) continue;
            fn(mine, other, other == terrain_geom ? rules->ground : rules->objects);
        }
    }
};

Simulation::Simulation() : s_(std::make_unique<State>()) {}
Simulation::~Simulation() = default;

std::shared_ptr<const PreparedScene> PrepareScene(const ProjectData& all, Driver driver, std::string& out_error) {
    auto scene = std::make_shared<PreparedScene>();
    scene->project = WithoutHidden(all);
    const ProjectData& p = scene->project;
    if (!CompileScene(p, driver, scene->compiled, out_error)) return nullptr;
    if (p.rewards.progress_around && p.rewards.progress != 0) scene->ways = WayMap::Build(p);
    for (const Signal& s : ChosenSignals(p)) {
        const auto ref = FindEntity(p, s.source_id);
        size_t size = 1;
        for (const int n : s.shape) size *= static_cast<size_t>(n);
        scene->inputs.push_back({KindOf(s, ref->kind), ref->index, size});
    }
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
        out_error = Say("error.no_memory");
        return nullptr;
    }
    for (const auto& sensor : p.sensors) {
        auto& mount = s.mounts.emplace_back();
        Rigid offset;
        if (const auto* part = OwningPart(p, sensor.id, &offset)) {
            mount.body = s.scene->compiled.parts[static_cast<size_t>(part - p.parts.data())];
            mount.local = offset * Rigid{MatFromEulerDeg(sensor.rot_deg), sensor.pos};
            mount.target = TargetOf(p, sensor);
            for (const Vec3& dir : SensorRays(sensor)) mount.dirs.push_back(mount.local.rot * dir);
        }
        sim->readings_.emplace_back();
    }
    const mjModel* m = s.scene->compiled.model.get();
    const int robot = s.scene->compiled.robot;
    s.terrain_geom = mj_name2id(m, mjOBJ_GEOM, "Terrain");
    for (int g = 0; g < m->ngeom; ++g) {
        if (robot >= 0 && m->body_rootid[m->geom_bodyid[g]] == robot) s.robot_geoms.push_back(g);
        else if (g != s.terrain_geom && (m->geom_contype[g] || m->geom_conaffinity[g])) s.object_geoms.push_back(g);
    }
    for (const auto& t : p.triggers) {
        // Triggers come right after the terrain, in the project's order.
        const int g = s.terrain_geom + 1 + static_cast<int>(&t - p.triggers.data());
        if (t.kind == TriggerKind::GoalZone) s.goal_geoms.push_back(g);
        if (t.kind == TriggerKind::KillZone) s.kill_geoms.push_back(g);
    }
    const auto shaped = [](const auto& e, int body, const Rigid& local) {
        State::InAir a{.body = body, .local = local, .shape = e.shape};
        const Vec3& scale = e.transform.scale;
        for (size_t i = 0; i < 3; ++i) {
            a.half[i] = std::abs(e.half_extents[i] * scale[i]);
            a.center[i] = e.proxy_center[i] * scale[i];
        }
        return a;
    };
    if (robot >= 0) {
        for (size_t i = 0; i < p.parts.size(); ++i) {
            auto& a = s.in_air.emplace_back(shaped(p.parts[i], s.scene->compiled.parts[i], {}));
            a.drag = std::max(0.0f, p.parts[i].air_drag);
            if (p.parts[i].aero.enabled) a.wing = &p.parts[i].aero;
        }
    }
    for (size_t i = 0; i < p.obstacles.size(); ++i) {
        const auto& at = s.scene->compiled.obstacles[i];
        if (at.body != 0) s.in_air.push_back(shaped(p.obstacles[i], at.body, at.local));
    }
    s.followers.resize(p.engines.size());
    for (size_t i = 0; i < p.engines.size(); ++i) {
        if (const auto* leader = LeaderOf(p, p.engines[i])) s.followers[static_cast<size_t>(leader - p.engines.data())].push_back({i, p.engines[i].follow_share / 100});
    }
    s.touch = TouchRulesOf(p);
    s.touches_cost = UsesTouchPenalty(p);
    s.part_of_body.assign(static_cast<size_t>(m->nbody), -1);
    if (robot >= 0) for (size_t i = 0; i < p.parts.size(); ++i) s.part_of_body[static_cast<size_t>(s.scene->compiled.parts[i])] = static_cast<int>(i);
    for (const int g : s.robot_geoms) {
        const auto* rules = s.RulesOf(g);
        if (rules && rules->objects != TouchRule::Allowed) s.wary_geoms.push_back(g);
    }
    if (!p.terrain_heights.empty()) s.lowest_ground = *std::min_element(p.terrain_heights.begin(), p.terrain_heights.end());
    sim->Reset();
    if (robot >= 0) {
        s.up = Transposed(BodyPose(s.data.get(), robot).rot) * Vec3{0, 0, 1};
        const Vec3 at = ToVec(s.data->xpos + 3 * robot);
        for (const int g : s.robot_geoms) s.robot_size = std::max(s.robot_size, 2 * (Length(ToVec(s.data->geom_xpos + 3 * g) - at) + static_cast<float>(m->geom_rbound[g])));
    }
    return sim;
}

void Simulation::Reset(uint32_t seed) {
    const mjModel* m = s_->scene->compiled.model.get();
    mjData* d = s_->data.get();
    s_->random.seed(seed);
    s_->gusts = Gusts(seed, s_->scene->project.sim.wind_gust_amplitude);
    // A start inside an object would end the episode at once.
    for (int attempt = 0; attempt < 20; ++attempt) {
        mj_resetDataKeyframe(m, d, 0);
        if (seed != 0) ScatterStart();
        mj_forward(m, d);
        const auto event = seed != 0 ? Event() : std::nullopt;
        if (!event || event->end != EpisodeEnd::HitObject) break;
    }
    ApplyAir();
    mj_forward(m, d);  // so that the first reading of an accelerometer has it too
    UpdateSensors(true);
}

void Simulation::ContinueFrom(const Simulation& other) {
    const mjModel* m = s_->scene->compiled.model.get();
    const mjModel* from = other.s_->scene->compiled.model.get();
    mjData* d = s_->data.get();
    const mjData* o = other.s_->data.get();
    if (m->nq != from->nq || m->nv != from->nv || m->nu != from->nu || m->na != from->na) return;
    mj_resetData(m, d);
    d->time = o->time;
    std::copy_n(o->qpos, m->nq, d->qpos);
    std::copy_n(o->qvel, m->nv, d->qvel);
    std::copy_n(o->qacc_warmstart, m->nv, d->qacc_warmstart);
    std::copy_n(o->ctrl, m->nu, d->ctrl);
    std::copy_n(o->act, m->na, d->act);
    for (size_t i = 0; i < s_->scene->compiled.engines.size(); ++i) {
        const auto& engine = s_->scene->compiled.engines[i];
        if (engine.actuator < 0 || engine.control == other.s_->scene->compiled.engines[i].control) continue;
        const float most = s_->scene->project.engines[i].max_force;
        const double value = engine.control == EngineControl::Position ? o->qpos[m->jnt_qposadr[engine.joint]]
                             : most > 0                                ? o->actuator_force[engine.actuator] / static_cast<double>(most) : 0.0;
        const mjtNum* range = m->actuator_ctrlrange + 2 * engine.actuator;
        d->ctrl[engine.actuator] = std::clamp(value, range[0], range[1]);
        if (const int act = m->actuator_actadr[engine.actuator]; act >= 0) d->act[act] = d->ctrl[engine.actuator];
    }
    s_->gusts = other.s_->gusts;
    mj_forward(m, d);
    ApplyAir();
    mj_forward(m, d);
    s_->random = other.s_->random;
    for (size_t i = 0; i < s_->mounts.size(); ++i) s_->mounts[i].next_update = other.s_->mounts[i].next_update;
    readings_ = other.readings_;
}

void Simulation::ScatterStart() {
    const ProjectData& p = s_->scene->project;
    const mjModel* m = s_->scene->compiled.model.get();
    mjData* d = s_->data.get();
    const int robot = s_->scene->compiled.robot;
    const auto spawn = std::find_if(p.triggers.begin(), p.triggers.end(), [](const auto& t) { return t.kind == TriggerKind::SpawnPoint; });
    if (robot < 0 || spawn == p.triggers.end()) return;
    // Not std::uniform_real_distribution, which differs between systems.
    const auto spread = [&](float most) { return most * (static_cast<float>(s_->random()) / 2147483647.5f - 1.0f); };
    Rigid start = SpawnPose(p);
    for (size_t i = 0; i < 3; ++i) start.pos[i] += spread(std::abs(spawn->half_extents[i]));
    const Mat3 turn = MatFromEulerDeg({0, 0, spread(spawn->yaw_jitter_deg)});
    start.rot = turn * start.rot;
    start = ClearOfGround(p, start);
    const int joint = m->body_jntadr[robot];
    mjtNum* q = d->qpos + m->jnt_qposadr[joint];
    const auto quat = QuatFromMat(start.rot);
    std::copy(start.pos.begin(), start.pos.end(), q);
    std::copy(quat.begin(), quat.end(), q + 3);
    mjtNum* v = d->qvel + m->jnt_dofadr[joint];
    const Vec3 speed = turn * ToVec(v);
    std::copy(speed.begin(), speed.end(), v);
}

void Simulation::ApplyAir() {
    const mjModel* m = s_->scene->compiled.model.get();
    mjData* d = s_->data.get();
    mju_zero(d->xfrc_applied, 6 * m->nbody);
    const Vec3 wind = s_->Wind();
    const float step = static_cast<float>(m->opt.timestep);
    for (const auto& a : s_->in_air) {
        const AirForce air = s_->Air(a, wind);
        const float speed = Length(air.flow);
        // The air on something light and large can stop it within one step, and more would throw it back, faster
        // each time. The force is cut before that; at speeds a robot reaches this changes nothing.
        const auto calm = [&](float force_per_speed, mjtNum lightness) { return std::min(1.0f, 0.5f / std::max(1e-9f, step * force_per_speed * static_cast<float>(lightness))); };
        const float per_speed = speed < 1e-4f ? 0.0f : a.wing ? air.pressure / speed * a.wing->area * std::max(4.0f, a.wing->cl_alpha) * 2 : 2 * Length(air.drag) / speed;
        const Vec3 force = (air.lift + air.drag) * calm(per_speed, m->body_invweight0[2 * a.body]);
        mjtNum v[6];
        mj_objectVelocity(m, d, mjOBJ_XBODY, a.body, v, 0);
        Vec3 torque = Cross(air.at - ToVec(d->xipos + 3 * a.body), force);
        if (!a.wing) {
            const Mat3 rot = BodyPose(d, a.body).rot * a.local.rot;
            const Vec3 spin = Transposed(rot) * ToVec(v);
            const Vec3 slow = ShapeTurnDrag(a.shape, a.half, spin, AirDensity(s_->scene->project.sim.ambient_temp_celsius, air.at[2])) * a.drag;
            const float turning = Length(spin);
            torque = torque + rot * (slow * (turning < 1e-4f ? 0.0f : calm(2 * Length(slow) / turning, m->body_invweight0[2 * a.body + 1])));
        }
        mjtNum* out = d->xfrc_applied + 6 * a.body;
        for (size_t k = 0; k < 3; ++k) {
            if (std::isfinite(force[k])) out[k] += force[k];
            if (std::isfinite(torque[k])) out[3 + k] += torque[k];
        }
    }
}

Vec3 Simulation::Wind() const { return s_->Wind(); }

AirForce Simulation::Air(size_t part) const { return part < s_->scene->project.parts.size() && s_->scene->compiled.robot >= 0 ? s_->Air(s_->in_air[part], s_->Wind()) : AirForce{}; }

bool Simulation::Step() {
    const mjModel* m = s_->scene->compiled.model.get();
    mjData* d = s_->data.get();
    // The two halves of mj_step(): where everything is now decides what the air does.
    mj_step1(m, d);
    ApplyAir();
    mj_step2(m, d);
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
    s_->SetControl(i, static_cast<double>(value) / unit);
    const float command = s_->CommandOf(i);
    for (const auto& f : s_->followers[i]) s_->SetControl(f.engine, s_->ControlFor(f.engine, command * f.share));
}

void Simulation::SetAction(size_t i, float value) {
    if (!std::isfinite(value)) return;
    const float command = std::clamp(value, -1.0f, 1.0f);
    s_->SetControl(i, s_->ControlFor(i, command));
    for (const auto& f : s_->followers[i]) s_->SetControl(f.engine, s_->ControlFor(f.engine, command * f.share));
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
    double force = d->actuator_force[engine.actuator];
    for (const int g : engine.governor) if (g >= 0) force += d->actuator_force[g];  // what is left of it at its top speed
    out.force = static_cast<float>(force);
    if (engine.joint >= 0) {
        out.position = static_cast<float>(d->qpos[m->jnt_qposadr[engine.joint]] * turn);
        out.speed = static_cast<float>(d->qvel[m->jnt_dofadr[engine.joint]] * turn);
    }
    return out;
}

Simulation::Share Simulation::PowerShare(size_t i) const {
    const EngineState now = Engine(i);
    if (!now.works) return {};
    const float most = s_->scene->project.engines[i].max_force;
    return {s_->CommandOf(i), most > 0 ? now.force / most : 0.0f};
}

std::optional<RobotEvent> Simulation::Event() const {
    const mjModel* m = s_->scene->compiled.model.get();
    mjData* d = s_->data.get();
    const int robot = s_->scene->compiled.robot;
    if (robot < 0) return std::nullopt;
    const auto name = [&](int geom) {
        const char* text = mj_id2name(m, mjOBJ_GEOM, geom);
        return std::string(text ? text : "");
    };
    const auto touched = [&](const std::vector<int>& zones) -> std::optional<std::pair<int, int>> {
        for (const int zone : zones) {
            for (const int g : s_->robot_geoms) {
                const float apart = Length(ToVec(d->geom_xpos + 3 * zone) - ToVec(d->geom_xpos + 3 * g));
                if (static_cast<double>(apart) > m->geom_rbound[zone] + m->geom_rbound[g]) continue;
                if (mj_geomDistance(m, d, g, zone, 0.001, nullptr) <= 0) return std::pair(g, zone);
            }
        }
        return std::nullopt;
    };
    if (const auto hit = touched(s_->kill_geoms)) return RobotEvent{EpisodeEnd::KillZone, name(hit->first), name(hit->second)};
    std::optional<RobotEvent> crash;
    s_->EachTouch([&](int mine, int other, TouchRule rule) {
        if (crash || rule != TouchRule::Crash) return;
        const bool ground = other == s_->terrain_geom;
        crash = RobotEvent{ground ? EpisodeEnd::HitGround : EpisodeEnd::HitObject, name(mine), ground ? "" : name(other)};
    });
    if (crash) return crash;
    if (ToVec(d->xpos + 3 * robot)[2] < s_->lowest_ground - 1) return RobotEvent{EpisodeEnd::Fell};
    if (const auto hit = touched(s_->goal_geoms)) return RobotEvent{EpisodeEnd::Goal, name(hit->first), name(hit->second)};
    return std::nullopt;
}

int Simulation::CostlyTouches() const {
    if (!s_->touches_cost) return 0;
    s_->costly.assign(s_->touch.size(), 0);
    s_->EachTouch([&](int mine, int, TouchRule rule) {
        if (rule == TouchRule::LosePoints) s_->costly[static_cast<size_t>(s_->part_of_body[static_cast<size_t>(s_->scene->compiled.model->geom_bodyid[mine])])] = 1;
    });
    return static_cast<int>(std::count(s_->costly.begin(), s_->costly.end(), 1));
}

std::optional<float> Simulation::GoalDistance() const {
    const auto& scene = s_->scene->compiled;
    if (scene.robot < 0 || s_->goal_geoms.empty()) return std::nullopt;
    const Vec3 at = ToVec(s_->data->xpos + 3 * scene.parts[0]);
    float nearest = INFINITY;
    for (const int g : s_->goal_geoms) nearest = std::min(nearest, Length(ToVec(s_->data->geom_xpos + 3 * g) - at));
    return nearest;
}

std::optional<float> Simulation::WayToGoal() const {
    const auto& ways = s_->scene->ways;
    return ways ? ways->Distance(PartPose(0).pos) : GoalDistance();
}

RobotMotion Simulation::Motion() const {
    const int robot = s_->scene->compiled.robot;
    if (robot < 0) return {};
    mjtNum v[6];
    mj_objectVelocity(s_->scene->compiled.model.get(), s_->data.get(), mjOBJ_XBODY, robot, v, 0);
    const Vec3 up = BodyPose(s_->data.get(), robot).rot * s_->up;
    return {std::clamp(0.5f * (1 - up[2]), 0.0f, 1.0f), Length(ToVec(v))};
}

float Simulation::Crowding() const {
    const mjModel* m = s_->scene->compiled.model.get();
    mjData* d = s_->data.get();
    double nearest = s_->robot_size;
    if (nearest <= 0) return 0;
    for (const int g : s_->wary_geoms) {
        for (const int o : s_->object_geoms) {
            const float apart = Length(ToVec(d->geom_xpos + 3 * o) - ToVec(d->geom_xpos + 3 * g));
            if (static_cast<double>(apart) > m->geom_rbound[o] + m->geom_rbound[g] + nearest) continue;
            nearest = std::min(nearest, std::max(0.0, mj_geomDistance(m, d, g, o, nearest, nullptr)));
        }
    }
    return 1 - static_cast<float>(nearest) / s_->robot_size;
}

size_t Simulation::ObservationSize() const {
    size_t n = 0;
    for (const auto& input : s_->scene->inputs) n += input.size;
    return n;
}

void Simulation::Observe(std::span<float> out) const {
    const ProjectData& p = s_->scene->project;
    const auto& compiled = s_->scene->compiled;
    const mjModel* m = compiled.model.get();
    mjData* d = s_->data.get();
    const auto& inputs = s_->scene->inputs;
    if (std::any_of(inputs.begin(), inputs.end(), [](const Input& i) { return i.kind == Input::Kind::Acceleration; })) mj_rnePostConstraint(m, d);
    size_t at = 0;
    for (const Input& input : inputs) {
        const auto write = [&](std::initializer_list<float> values) { std::copy(values.begin(), values.end(), out.begin() + static_cast<std::ptrdiff_t>(at)); };
        const auto write_vec = [&](const Vec3& v) { write({v[0], v[1], v[2]}); };
        const size_t i = input.index;
        // Of the part, in its own directions.
        const auto pose = [&] { return PartPose(i); };
        const auto inward = [&](const Vec3& v) { return Transposed(pose().rot) * v; };
        const auto velocity = [&] { return inward(PointVelocity(m, d, compiled.parts[i], pose().pos)); };
        switch (input.kind) {
            case Input::Kind::GoalDirection:
            case Input::Kind::GoalDistance: {
                const Rigid robot = PartPose(0);
                Vec3 to = {0, 0, 0};
                float nearest = INFINITY;
                for (const int g : s_->goal_geoms) {
                    const Vec3 way = ToVec(d->geom_xpos + 3 * g) - robot.pos;
                    if (Length(way) < nearest) {
                        nearest = Length(way);
                        to = way;
                    }
                }
                if (input.kind == Input::Kind::GoalDistance) write({s_->goal_geoms.empty() ? 0.0f : nearest});
                else write_vec(Length(to) > 1e-6f ? Transposed(robot.rot) * Normalized(to) : Vec3{0, 0, 0});
                break;
            }
            case Input::Kind::Velocity: write_vec(velocity()); break;
            case Input::Kind::TurnRate: {
                mjtNum v[6];
                mj_objectVelocity(m, d, mjOBJ_XBODY, compiled.parts[i], v, 0);
                write_vec(inward(ToVec(v)));
                break;
            }
            case Input::Kind::Acceleration: {
                mjtNum a[6];
                mj_objectAcceleration(m, d, mjOBJ_XBODY, compiled.parts[i], a, 0);
                write_vec(inward(ToVec(a + 3)));
                break;
            }
            case Input::Kind::Gravity: {
                const Vec3 g = ToVec(m->opt.gravity);
                write_vec(Length(g) > 1e-6f ? inward(Normalized(g)) : Vec3{0, 0, 0});
                break;
            }
            case Input::Kind::Altitude: {
                const Vec3 here = pose().pos;
                write({here[2] - TerrainHeightAt(p, here[0], here[1]), here[2]});
                break;
            }
            case Input::Kind::Contact: write({Part(i).touching ? 1.0f : 0.0f}); break;
            case Input::Kind::ContactForce: {
                const float weight = static_cast<float>(m->body_subtreemass[compiled.robot]) * 9.81f;
                write({weight > 0 ? Part(i).contact_force / weight : 0.0f});
                break;
            }
            case Input::Kind::Airflow: write_vec(inward(Air(i).flow)); break;
            case Input::Kind::AttackAngle: write({Air(i).attack}); break;
            case Input::Kind::Sideslip: write({Air(i).sideslip}); break;
            case Input::Kind::Pressure: write({Air(i).pressure / 1000}); break;
            case Input::Kind::EngineForce: write({PowerShare(i).force}); break;
            case Input::Kind::EnginePosition:
            case Input::Kind::EngineSpeed: {
                const EngineState e = Engine(i);
                const bool turns = p.engines[i].kind == EngineKind::Hinge;
                const float value = (input.kind == Input::Kind::EnginePosition ? e.position : e.speed) * (turns ? kDegToRad : 1.0f);
                const int joint = compiled.engines[i].joint;
                const bool endless = turns && input.kind == Input::Kind::EnginePosition && joint >= 0 && !m->jnt_limited[joint];
                write({endless ? std::remainder(value, static_cast<float>(2 * mjPI)) : value});
                break;
            }
            case Input::Kind::Reading: {
                const SensorMount& spec = p.sensors[i];
                const SensorReading& reading = readings_[i];
                const float range = std::max(spec.max_range, 1e-6f);
                if (spec.kind == SensorKind::RayFan || spec.kind == SensorKind::DopplerRadar) {
                    const size_t each = spec.kind == SensorKind::DopplerRadar ? 2 : 1;
                    for (size_t r = 0; r * each < input.size; ++r) {
                        const bool known = r < reading.rays.size();
                        out[at + r * each] = known ? reading.rays[r].distance / range : 1.0f;
                        if (each == 2) out[at + r * each + 1] = known ? reading.rays[r].closing : 0.0f;
                    }
                } else if (spec.kind == SensorKind::DepthGrid) {
                    for (size_t r = 0; r < input.size; ++r) out[at + r] = r < reading.rays.size() ? reading.rays[r].distance / range : 1.0f;
                } else if (spec.kind == SensorKind::ObjectTracker) {
                    write({reading.toward[0], reading.toward[1], reading.toward[2], reading.rays.empty() ? 1.0f : reading.nearest / range});
                } else {
                    write({reading.nearest / range});
                }
                break;
            }
        }
        at += input.size;
    }
    for (float& v : out) if (!std::isfinite(v)) v = 0;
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
    std::normal_distribution<float> noise(0, 1);
    std::uniform_real_distribution<float> chance(0, 1);
    if (spec.kind == SensorKind::ObjectTracker) {
        const ProjectData& p = s_->scene->project;
        std::optional<Vec3> target;
        if (mount.target && mount.target->kind == EntityKind::Trigger) {
            target = ToVec(d->geom_xpos + 3 * (s_->terrain_geom + 1 + static_cast<int>(mount.target->index)));
        } else if (mount.target) {
            const Obstacle& o = p.obstacles[mount.target->index];
            Vec3 middle = o.proxy_center;
            for (size_t k = 0; k < 3; ++k) middle[k] *= o.transform.scale[k];
            target = ObstaclePose(mount.target->index).Apply(middle);
        }
        if (target && spec.dropout > 0 && chance(s_->random) < spec.dropout) target.reset();
        out = TrackerReading(spec, body * mount.local, target);
        if (out.rays[0].hit && spec.noise_std > 0) {
            out.nearest = out.rays[0].distance = std::clamp(out.nearest + spec.noise_std * noise(s_->random), spec.min_range, spec.max_range);
        }
        return;
    }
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
