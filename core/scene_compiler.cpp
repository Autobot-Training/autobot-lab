#include "core/scene_compiler.h"

#include "core/air.h"
#include "core/disk_check.h"
#include "core/graph.h"
#include "core/scene_ops.h"
#include "core/text.h"

#include <mujoco/mujoco.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace boron::core {

namespace {

constexpr float kMinExtent = 0.0005f;       // MuJoCo rejects shapes without a size
constexpr double kMotorAcceleration = 2000; // rad/s^2 or m/s^2 of an engine with nothing attached
constexpr float kTerrainThickness = 1.0f;   // below its lowest point

bool Moves(const EngineMount& e) { return e.kind != EngineKind::Thruster; }
bool Limited(const EngineMount& e) { return e.range_min < e.range_max; }

EngineControl ControlOf(const ProjectData& p, const EngineMount& e, Driver driver) {
    if (!Moves(e)) return EngineControl::Power;
    return !InNetwork(p, e) || GoesToPosition(e) || (driver == Driver::Hand && Limited(e)) ? EngineControl::Position : EngineControl::Power;
}

// Degrees in the project, radians here.
double ToPhysics(const EngineMount& e, float value) {
    return e.kind == EngineKind::Hinge ? static_cast<double>(value) * mjPI / 180 : static_cast<double>(value);
}

double StartPosition(const ProjectData& p, const EngineMount& e) {
    return ToPhysics(e, InNetwork(p, e) ? (Limited(e) ? std::clamp(0.0f, e.range_min, e.range_max) : 0.0f) : HoldValue(p, e));
}

void SetVec(double out[3], const Vec3& v) { for (size_t i = 0; i < 3; ++i) out[i] = v[i]; }
void SetPose(double pos[3], double quat[4], const Rigid& r) {
    SetVec(pos, r.pos);
    const auto q = QuatFromMat(r.rot);
    std::copy(q.begin(), q.end(), quat);
}

Vec3 Scaled(const Vec3& v, const Vec3& s) { return {v[0] * s[0], v[1] * s[1], v[2] * s[2]}; }
// `e` is a part or an object.
Vec3 HalfExtents(const auto& e) {
    Vec3 half = Scaled(e.half_extents, e.transform.scale);
    for (float& h : half) h = std::max(std::abs(h), kMinExtent);
    return half;
}
// The box around its collision shape, as half extents.
Vec3 HalfBox(const auto& e) {
    const Vec3 h = HalfExtents(e);
    switch (e.shape) {
        case ProxyShape::Sphere: return {h[0], h[0], h[0]};
        case ProxyShape::Capsule: return {h[0], h[0], h[2] + h[0]};
        case ProxyShape::Cylinder: return {h[0], h[0], h[2]};
        case ProxyShape::Box: break;
    }
    return h;
}

// Which engines move a part of their own. When everything in the robot would be moved by one, nothing is
// left for them to push against, so the first part stays fixed.
struct Joints {
    std::map<std::string, std::vector<size_t>> of_part;  // engine indices
    std::vector<size_t> idle;                            // hinges and pistons that cannot move anything
    std::set<std::string> rolling;                       // parts that turn freely
    const RobotPart* stuck = nullptr;                    // would roll, but has to stay fixed

    bool Moves(const ProjectData& p, const RobotPart& part) const {
        for (const RobotPart* at = &part; at; at = OwningPart(p, at->parent_id)) if (of_part.contains(at->id) || rolling.contains(at->id)) return true;
        return false;
    }
};
Joints FindJoints(const ProjectData& p) {
    Joints out;
    for (size_t i = 0; i < p.engines.size(); ++i) {
        const EngineMount& e = p.engines[i];
        if (!Moves(e)) continue;
        if (const auto* part = OwningPart(p, e.id)) out.of_part[part->id].push_back(i);
        else out.idle.push_back(i);
    }
    for (const auto& part : p.parts) if (part.roll != RollKind::None && !TurnedByHinge(p, part)) out.rolling.insert(part.id);
    if (!p.parts.empty() && std::all_of(p.parts.begin(), p.parts.end(), [&](const auto& part) { return out.Moves(p, part); })) {
        const auto top = std::find_if(p.parts.begin(), p.parts.end(), [&](const auto& part) { return !OwningPart(p, part.parent_id); });
        if (top != p.parts.end()) {
            auto& moved = out.of_part[top->id];
            out.idle.insert(out.idle.end(), moved.begin(), moved.end());
            out.of_part.erase(top->id);
            if (out.rolling.erase(top->id)) out.stuck = &*top;
        }
    }
    return out;
}

const RobotPart* ParentPart(const ProjectData& p, const RobotPart& part) { return OwningPart(p, part.parent_id); }

const Obstacle* FindObstacle(const ProjectData& p, const std::string& id) {
    const auto it = std::find_if(p.obstacles.begin(), p.obstacles.end(), [&](const auto& o) { return o.id == id; });
    return it == p.obstacles.end() ? nullptr : &*it;
}
// The object with mass that `o` is or hangs on. Null when it is fixed to the world.
const Obstacle* Mover(const ProjectData& p, const Obstacle& o) {
    for (std::string at = o.id; !at.empty(); at = ParentOf(p, at)) {
        const Obstacle* found = FindObstacle(p, at);
        if (found && found->mass > 0) return found;
    }
    return nullptr;
}

// Builds the spec. The passes that need a compiled model come after it.
class Builder {
public:
    Builder(const ProjectData& p, Driver driver, CompiledScene& out) : p_(p), driver_(driver), out_(out), joints_(FindJoints(p)) {}

    bool Build(std::string& err) {
        out_ = {};
        out_.spec.reset(mj_makeSpec());
        spec_ = out_.spec.get();
        mjs_setString(spec_->modelname, p_.name.c_str());
        spec_->compiler.degree = 0;
        spec_->option.timestep = 1.0 / std::max(1u, p_.sim.physics_hz);
        spec_->option.integrator = mjINT_IMPLICITFAST;
        SetVec(spec_->option.gravity, p_.sim.gravity);
        world_ = mjs_findBody(spec_, "world");
        AddTerrain();
        AddTriggers();
        AddObstacles();
        AddRobot();
        AddEngines();
        if (!Compile(err)) return false;
        Settle();
        return Compile(err);
    }

private:
    std::string Unique(int type, const std::string& wanted) {
        const std::string base = wanted.empty() ? "Unnamed" : wanted;
        std::string name = base;
        for (int n = 2; !names_.emplace(type, name).second; ++n) name = base + "_" + std::to_string(n);
        return name;
    }
    std::string Name(mjsElement* element, int type, const std::string& wanted) {
        const std::string name = Unique(type, wanted);
        mjs_setName(element, name.c_str());
        return name;
    }

    mjsGeom* AddShape(mjsBody* body, const std::string& name, ProxyShape shape, const Vec3& half, const Rigid& at, float mass, int group) {
        mjsGeom* g = mjs_addGeom(body, nullptr);
        Name(g->element, mjOBJ_GEOM, name);
        SetPose(g->pos, g->quat, at);
        g->mass = mass;
        g->group = std::clamp(group, 0, mjNGROUP - 1);
        switch (shape) {
            case ProxyShape::Box: g->type = mjGEOM_BOX; SetVec(g->size, half); break;
            case ProxyShape::Sphere: g->type = mjGEOM_SPHERE; g->size[0] = half[0]; break;
            case ProxyShape::Capsule:
            case ProxyShape::Cylinder:
                g->type = shape == ProxyShape::Capsule ? mjGEOM_CAPSULE : mjGEOM_CYLINDER;
                g->size[0] = half[0];
                g->size[1] = half[2];
                break;
        }
        return g;
    }
    mjsGeom* AddEntityShape(mjsBody* body, const auto& e, Rigid at, int group) {
        at.pos = at.Apply(Scaled(e.proxy_center, e.transform.scale));
        mjsGeom* g = AddShape(body, e.name, e.shape, HalfExtents(e), at, std::max(0.0f, e.mass), group);
        // MuJoCo takes the grip of the shape with the higher priority. The terrain has 0, so it never decides;
        // among the others the most slippery one does.
        const float grip = std::clamp(e.grip, 0.0f, kMaxGrip);
        g->friction[0] = grip;
        g->priority = 1 + static_cast<int>(std::lround((kMaxGrip - grip) * 1000));
        return g;
    }
    static void Paint(mjsGeom* g, float r, float green, float b, float a = 1) {
        g->rgba[0] = r;
        g->rgba[1] = green;
        g->rgba[2] = b;
        g->rgba[3] = a;
    }

    void AddTerrain() {
        const size_t w = p_.terrain_width, h = p_.terrain_height;
        const auto& z = p_.terrain_heights;
        const bool valid = w >= 2 && h >= 2 && z.size() == w * h;
        const float half_x = 0.5f * static_cast<float>(std::max<size_t>(w, 2) - 1) * p_.terrain_cell_size;
        const float half_y = 0.5f * static_cast<float>(std::max<size_t>(h, 2) - 1) * p_.terrain_cell_size;
        const float lo = valid ? *std::min_element(z.begin(), z.end()) : 0.0f, hi = valid ? *std::max_element(z.begin(), z.end()) : 0.0f;
        mjsGeom* g;
        if (hi - lo < 1e-4f) {  // a box is faster, and wheels roll over it without bumps
            g = AddShape(world_, "Terrain", ProxyShape::Box, {half_x, half_y, 0.5f * kTerrainThickness},
                         {{}, {0, 0, lo - 0.5f * kTerrainThickness}}, 0, kGeomGroupTerrain);
        } else {
            mjsHField* field = mjs_addHField(spec_);
            mjs_setName(field->element, "Terrain");
            field->nrow = static_cast<int>(h);
            field->ncol = static_cast<int>(w);
            field->size[0] = half_x;
            field->size[1] = half_y;
            field->size[2] = hi - lo;
            field->size[3] = kTerrainThickness;
            mjs_setFloat(field->userdata, z.data(), static_cast<int>(z.size()));
            g = mjs_addGeom(world_, nullptr);
            Name(g->element, mjOBJ_GEOM, "Terrain");
            g->type = mjGEOM_HFIELD;
            mjs_setString(g->hfieldname, "Terrain");
            g->pos[2] = lo;
            g->group = kGeomGroupTerrain;
        }
        Paint(g, 0.28f, 0.33f, 0.40f);
    }

    void AddTriggers() {
        for (const auto& t : p_.triggers) {
            Vec3 half = t.half_extents;
            for (float& v : half) v = std::max(std::abs(v), kMinExtent);
            mjsGeom* g = AddShape(world_, t.name, ProxyShape::Box, half, {{}, EntityFrame(p_, t.id)->pos}, 0, kGeomGroupTrigger);
            g->contype = g->conaffinity = 0;
            const bool goal = t.kind == TriggerKind::GoalZone, kill = t.kind == TriggerKind::KillZone;
            Paint(g, kill ? 0.9f : 0.2f, goal ? 0.8f : kill ? 0.3f : 0.7f, goal ? 0.5f : kill ? 0.3f : 0.8f, 0.2f);
        }
    }

    void AddObstacles() {
        std::map<const Obstacle*, std::pair<mjsBody*, Rigid>> movers;
        for (const auto& o : p_.obstacles) {
            if (!(o.mass > 0)) continue;
            mjsBody* body = mjs_addBody(world_, nullptr);
            Name(body->element, mjOBJ_BODY, o.name);
            const Rigid frame = *EntityFrame(p_, o.id);
            SetPose(body->pos, body->quat, frame);
            mjsJoint* joint = mjs_addFreeJoint(body);
            joint->align = mjALIGNFREE_FALSE;
            movers[&o] = {body, frame};
        }
        for (const auto& o : p_.obstacles) {
            const Obstacle* mover = Mover(p_, o);
            mjsBody* body = mover ? movers.at(mover).first : world_;
            const Rigid local = mover ? Inverse(movers.at(mover).second) * *EntityFrame(p_, o.id) : *EntityFrame(p_, o.id);
            mjsGeom* g = AddEntityShape(body, o, local, o.geomgroup);
            if (mover) {
                Paint(g, 0.35f, 0.65f, 0.48f);
                // Rolling friction, so that round things come to rest.
                g->condim = 6;
                g->friction[2] = 0.002;
            } else {
                Paint(g, 0.33f, 0.38f, 0.45f);
            }
            obstacle_bodies_.push_back(body);
            out_.obstacles.push_back({0, local});
        }
    }

    void AddPart(mjsBody* parent, const RobotPart& part, const Rigid& local) {
        mjsBody* body = mjs_addBody(parent, nullptr);
        Name(body->element, mjOBJ_BODY, part.name);
        SetPose(body->pos, body->quat, local);
        bodies_[part.id] = body;
        if (const auto it = joints_.of_part.find(part.id); it != joints_.of_part.end()) {
            for (const size_t i : it->second) {
                const EngineMount& e = p_.engines[i];
                Rigid offset;
                (void)OwningPart(p_, e.id, &offset);
                mjsJoint* joint = mjs_addJoint(body, nullptr);
                joint_names_[i] = Name(joint->element, mjOBJ_JOINT, e.name);
                joint_specs_[i] = joint;
                joint->type = e.kind == EngineKind::Hinge ? mjJNT_HINGE : mjJNT_SLIDE;
                SetVec(joint->pos, offset.Apply(e.pos));
                SetVec(joint->axis, Normalized(offset.rot * e.axis, {1, 0, 0}));
                joint->limited = Limited(e) ? mjLIMITED_TRUE : mjLIMITED_FALSE;
                joint->range[0] = ToPhysics(e, e.range_min);
                joint->range[1] = ToPhysics(e, e.range_max);
                joint->damping[0] = std::max(0.0f, e.damping);
                joint->frictionloss = std::max(0.0f, e.friction);
                // The weight of the engine's own moving parts. Without it a strong engine on a tiny
                // flap would turn it faster than the physics can follow.
                joint->armature = std::max(1e-6, static_cast<double>(e.max_force) / kMotorAcceleration);
            }
        }
        if (joints_.rolling.contains(part.id)) {  // after a piston, which then keeps its direction
            mjsJoint* joint = mjs_addJoint(body, nullptr);
            Name(joint->element, mjOBJ_JOINT, part.name + " Roll");
            joint->type = part.roll == RollKind::Free ? mjJNT_BALL : mjJNT_HINGE;
            SetVec(joint->pos, Scaled(part.proxy_center, part.transform.scale));
            SetVec(joint->axis, {part.roll == RollKind::X ? 1.0f : 0.0f, part.roll == RollKind::Y ? 1.0f : 0.0f, part.roll == RollKind::Z ? 1.0f : 0.0f});
            joint->limited = mjLIMITED_FALSE;
            joint->frictionloss = std::max(0.0f, part.roll_friction);
            joint->armature = 1e-6;
            rollers_[part.id] = joint;
        }
        Paint(AddEntityShape(body, part, {}, kGeomGroupRobot), 0.90f, 0.92f, 0.94f);
        for (const auto& child : p_.parts) {
            if (ParentPart(p_, child) != &part) continue;
            AddPart(body, child, Inverse(PartInRoot(p_, part)) * PartInRoot(p_, child));
        }
    }

    void AddRobot() {
        if (!p_.has_robot || p_.parts.empty()) return;
        robot_ = mjs_addBody(world_, nullptr);
        Name(robot_->element, mjOBJ_BODY, p_.robot_name);
        start_ = ClearOfGround(p_, SpawnPose(p_));
        SetPose(robot_->pos, robot_->quat, start_);
        robot_joint_ = mjs_addFreeJoint(robot_);
        robot_joint_->align = mjALIGNFREE_FALSE;
        for (const auto& part : p_.parts) if (!ParentPart(p_, part)) AddPart(robot_, part, PartInRoot(p_, part));
    }

    void AddEngines() {
        for (size_t i = 0; i < p_.engines.size(); ++i) {
            const EngineMount& e = p_.engines[i];
            const EngineControl control = ControlOf(p_, e, driver_);
            out_.engines.emplace_back().control = control;
            actuators_.push_back(nullptr);
            Rigid offset;
            const RobotPart* part = OwningPart(p_, e.id, &offset);
            if (!part || !bodies_.contains(part->id) || (Moves(e) && !joint_names_.contains(i))) continue;

            mjsActuator* a = mjs_addActuator(spec_, nullptr);
            Name(a->element, mjOBJ_ACTUATOR, e.name);
            actuators_[i] = a;
            a->forcelimited = a->ctrllimited = mjLIMITED_TRUE;
            a->forcerange[0] = -e.max_force;
            a->forcerange[1] = e.max_force;
            if (e.lag_alpha > 0) {
                a->dyntype = mjDYN_FILTEREXACT;
                a->dynprm[0] = e.lag_alpha;
            }
            a->gaintype = mjGAIN_FIXED;
            if (control == EngineControl::Power) {
                a->gainprm[0] = e.max_force;
                const auto [lo, hi] = PowerLimits(e);
                a->ctrlrange[0] = static_cast<double>(lo) / 100;
                a->ctrlrange[1] = static_cast<double>(hi) / 100;
            } else {
                const auto [lo, hi] = HoldLimits(e);
                a->biastype = mjBIAS_AFFINE;  // its strength is set in Settle()
                a->ctrlrange[0] = ToPhysics(e, lo);
                a->ctrlrange[1] = ToPhysics(e, hi);
            }
            if (Moves(e)) {
                a->trntype = mjTRN_JOINT;
                mjs_setString(a->target, joint_names_[i].c_str());
            } else {
                mjsSite* site = mjs_addSite(bodies_[part->id], nullptr);
                const std::string name = Name(site->element, mjOBJ_SITE, e.name);
                SetPose(site->pos, site->quat, {offset.rot * BasisFromX(e.axis), offset.Apply(e.pos)});
                a->trntype = mjTRN_SITE;
                mjs_setString(a->target, name.c_str());
                a->gear[0] = 1;  // along its +X, which is the engine's axis
            }
        }
        for (size_t i = 0; i < p_.engines.size(); ++i) if (actuators_[i] && out_.engines[i].control == EngineControl::Power) AddGovernor(i);
    }

    // A motor turns no faster than its top speed: near it, its force fades, and beyond it holds back with up to its max
    // force, as a real one does when something else turns it. Two more actuators do that, one for each way. MuJoCo
    // works out such a speed-dependent force together with the movement, so it cannot make a light wheel shake.
    void AddGovernor(size_t i) {
        const EngineMount& e = p_.engines[i];
        const double top = static_cast<double>(TopSpeed(e)) * 2 * mjPI / 60;
        if (top <= 0) return;
        constexpr double kFade = 0.02;  // the share of the top speed over which it takes hold
        const double strength = static_cast<double>(e.max_force) / (kFade * top);
        for (size_t way = 0; way < 2; ++way) {
            const double sign = way == 0 ? 1 : -1;
            mjsActuator* a = mjs_addActuator(spec_, nullptr);
            Name(a->element, mjOBJ_ACTUATOR, e.name + " Top Speed");
            a->trntype = mjTRN_JOINT;
            mjs_setString(a->target, joint_names_[i].c_str());
            a->gaintype = mjGAIN_FIXED;
            a->gainprm[0] = 0;  // nobody tells it anything
            a->biastype = mjBIAS_AFFINE;
            a->biasprm[0] = sign * strength * (1 - kFade) * top;
            a->biasprm[2] = -strength;
            a->forcelimited = mjLIMITED_TRUE;
            a->forcerange[way] = -sign * static_cast<double>(e.max_force);  // it only holds back
            a->forcerange[1 - way] = 0;
            governors_.push_back({i, way, a});
        }
    }

    bool Compile(std::string& err) {
        out_.model.reset(mj_compile(spec_, nullptr));
        if (!out_.model) {
            const char* text = mjs_getError(spec_);
            err = text ? text : Say("error.unknown");
            return false;
        }
        for (size_t i = 0; i < obstacle_bodies_.size(); ++i) out_.obstacles[i].body = mjs_getId(obstacle_bodies_[i]->element);
        out_.robot = robot_ ? mjs_getId(robot_->element) : -1;
        out_.parts.clear();
        out_.rollers.clear();
        for (const auto& part : p_.parts) {
            out_.parts.push_back(bodies_.contains(part.id) ? mjs_getId(bodies_[part.id]->element) : 0);
            out_.rollers.push_back(rollers_.contains(part.id) ? mjs_getId(rollers_[part.id]->element) : -1);
        }
        for (size_t i = 0; i < p_.engines.size(); ++i) {
            if (!actuators_[i]) continue;
            out_.engines[i].actuator = mjs_getId(actuators_[i]->element);
            if (joint_specs_.contains(i)) out_.engines[i].joint = mjs_getId(joint_specs_[i]->element);
        }
        for (const auto& g : governors_) out_.engines[g.engine].governor[g.way] = mjs_getId(g.actuator->element);
        return true;
    }

    // What can only be worked out from a first compiled model.
    void Settle() {
        const mjModel* m = out_.model.get();
        struct FreeData { void operator()(mjData* d) const { mj_deleteData(d); } };
        const std::unique_ptr<mjData, FreeData> d(mj_makeData(m));

        for (size_t i = 0; i < p_.engines.size(); ++i) {
            const EngineMount& e = p_.engines[i];
            const auto& engine = out_.engines[i];
            if (engine.actuator < 0) continue;
            const auto [lo, hi] = PowerLimits(e);  // off, unless it may not be
            double command = static_cast<double>(InNetwork(p_, e) ? std::clamp(0.0f, lo, hi) : HoldValue(p_, e)) / 100;
            if (engine.joint >= 0) {
                const double start = StartPosition(p_, e);
                d->qpos[m->jnt_qposadr[engine.joint]] = start;
                if (engine.control == EngineControl::Position) {
                    command = start;
                    // Full force when it is off by 5 degrees or 1 cm, softer if the time step could not keep up.
                    const double inertia = m->dof_M0[m->jnt_dofadr[engine.joint]];
                    const double off = e.kind == EngineKind::Hinge ? 5 * mjPI / 180 : 0.01;
                    const double limit = 0.4 / m->opt.timestep;
                    const double kp = std::min(e.max_force / off, inertia * limit * limit);
                    actuators_[i]->gainprm[0] = kp;
                    actuators_[i]->biasprm[1] = -kp;
                    actuators_[i]->biasprm[2] = -4 * std::sqrt(kp * inertia);  // enough for a few times the load
                }
            }
            d->ctrl[engine.actuator] = command;
            if (const int act = m->actuator_actadr[engine.actuator]; act >= 0) d->act[act] = command;
        }
        if (robot_joint_) {
            const auto spawn = std::find_if(p_.triggers.begin(), p_.triggers.end(), [](const auto& t) { return t.kind == TriggerKind::SpawnPoint; });
            if (spawn != p_.triggers.end()) {
                const Vec3 v = start_.rot * Vec3{spawn->initial_speed, 0, 0};
                const int adr = m->jnt_dofadr[mjs_getId(robot_joint_->element)];
                for (int k = 0; k < 3; ++k) d->qvel[adr + k] = v[static_cast<size_t>(k)];
            }
        }

        mj_forward(m, d.get());
        const auto in_robot = [&](int body) { return robot_ && m->body_rootid[body] == mjs_getId(robot_->element); };
        std::set<std::pair<int, int>> apart;
        for (int i = 0; i < d->ncon; ++i) {
            const mjContact& c = d->contact[i];
            if (c.geom[0] < 0 || c.geom[1] < 0) continue;
            const int a = m->geom_bodyid[c.geom[0]], b = m->geom_bodyid[c.geom[1]];
            if (!in_robot(a) || !in_robot(b) || !apart.insert(std::minmax(a, b)).second) continue;
            mjsExclude* exclude = mjs_addExclude(spec_);
            mjs_setString(exclude->bodyname1, mj_id2name(m, mjOBJ_BODY, a));
            mjs_setString(exclude->bodyname2, mj_id2name(m, mjOBJ_BODY, b));
        }

        mjsKey* key = mjs_addKey(spec_);
        mjs_setName(key->element, "Start");
        mjs_setDouble(key->qpos, d->qpos, static_cast<int>(m->nq));
        mjs_setDouble(key->qvel, d->qvel, static_cast<int>(m->nv));
        mjs_setDouble(key->act, d->act, static_cast<int>(m->na));
        mjs_setDouble(key->ctrl, d->ctrl, static_cast<int>(m->nu));
    }

    const ProjectData& p_;
    Driver driver_;
    CompiledScene& out_;
    Joints joints_;
    mjSpec* spec_ = nullptr;
    mjsBody* world_ = nullptr;
    mjsBody* robot_ = nullptr;
    mjsJoint* robot_joint_ = nullptr;
    Rigid start_;
    std::set<std::pair<int, std::string>> names_;
    std::vector<mjsBody*> obstacle_bodies_;
    std::map<std::string, mjsBody*> bodies_;  // by part id
    std::map<std::string, mjsJoint*> rollers_; // by part id
    std::map<size_t, mjsJoint*> joint_specs_; // by engine index
    std::map<size_t, std::string> joint_names_;
    struct Governor {
        size_t engine, way;
        mjsActuator* actuator;
    };
    std::vector<Governor> governors_;
    std::vector<mjsActuator*> actuators_;
};

}  // namespace

std::string_view PhysicsVersion() noexcept { return mj_versionString(); }

Rigid ClearOfGround(const ProjectData& p, Rigid start) {
    float lift = 0;
    for (const auto& part : p.parts) {
        Rigid at = start * PartInRoot(p, part);
        at.pos = at.Apply(Scaled(part.proxy_center, part.transform.scale));
        const Vec3 half = HalfBox(part);
        for (int i = 0; i < 8; ++i) {
            const Vec3 corner = at.Apply({i & 1 ? half[0] : -half[0], i & 2 ? half[1] : -half[1], i & 4 ? half[2] : -half[2]});
            lift = std::max(lift, TerrainHeightAt(p, corner[0], corner[1]) - corner[2] + 0.005f);
        }
    }
    if (lift > 0.005f) start.pos[2] += lift;
    return start;
}

void CompiledScene::Deleter::operator()(mjModel_* m) const { mj_deleteModel(m); }
void CompiledScene::Deleter::operator()(mjSpec_* s) const { mj_deleteSpec(s); }

std::vector<bool> MovingParts(const ProjectData& all) {
    const ActiveScene scene(all);
    const ProjectData& p = *scene;
    const Joints joints = FindJoints(p);
    std::vector<bool> out;
    for (const auto& each : all.parts) {
        const auto* part = FindPart(p, each.id);
        out.push_back(part && joints.Moves(p, *part));  // a hidden one does nothing
    }
    return out;
}

std::vector<PhysicsProblem> CheckPhysics(const ProjectData& all) {
    const ActiveScene active(all);
    const ProjectData& p = *active;
    std::vector<PhysicsProblem> out;
    if (p.has_robot && p.parts.empty()) out.push_back({false, kRobotId, Say("physics.problem.no_parts")});
    const RobotPart *light = nullptr, *heavy = nullptr;
    for (const auto& part : p.parts) {
        if (!(part.mass > 0)) {
            out.push_back({true, part.id, Say("physics.problem.no_weight", {{"part", part.name}})});
            continue;
        }
        if (!light || part.mass < light->mass) light = &part;
        if (!heavy || part.mass > heavy->mass) heavy = &part;
    }
    if (light && heavy->mass > 10000 * light->mass) {
        out.push_back({false, light->id, Say("physics.problem.weights_far_apart", {{"light", light->name}, {"heavy", heavy->name}})});
    }
    for (const auto& part : p.parts) {
        if (part.aero.enabled && !HasWingDirections(part.aero)) out.push_back({false, part.id, Say("physics.problem.no_lift", {{"part", part.name}})});
    }
    const Joints joints = FindJoints(p);
    if (joints.stuck) out.push_back({false, joints.stuck->id, Say("physics.problem.cannot_roll", {{"part", joints.stuck->name}})});
    for (const size_t i : joints.idle) {
        const EngineMount& e = p.engines[i];
        out.push_back({false, e.id, Say("physics.problem.cannot_push", {{"engine", e.name}})});
    }
    return out;
}

bool CompileScene(const ProjectData& p, Driver driver, CompiledScene& out, std::string& out_error) {
    // The default writes a log file next to the program.
    mju_user_warning = [](const char*) {};
    for (const auto& problem : CheckPhysics(p)) {
        if (!problem.blocks) continue;
        out_error = problem.text;
        return false;
    }
    if (Builder(p, driver, out).Build(out_error)) return true;
    out = {};
    return false;
}

bool ExportMjz(const ProjectData& p, const std::filesystem::path& file, std::string& out_error) {
    CompiledScene scene;
    if (!CompileScene(*ActiveScene(p), Driver::Network, scene, out_error)) return false;
    if (!HasRoom(file, static_cast<uint64_t>(mj_sizeModel(scene.model.get())) + kSpareDisk, out_error)) return false;
    std::array<char, 1024> error{};
    // Written beside it first, so that a failure never damages an existing file.
    std::filesystem::path partial = file;
    partial += ".tmp.mjz";
    const bool written = mj_encode(scene.spec.get(), scene.model.get(), partial.string().c_str(), nullptr, nullptr,
                                   error.data(), static_cast<int>(error.size())) > 0;
    std::error_code ec;
    if (written) std::filesystem::rename(partial, file, ec);
    if (written && !ec) return true;
    out_error = ec ? ec.message() : error[0] ? std::string(error.data()) : Say("error.could_not_write");
    std::filesystem::remove(partial, ec);
    return false;
}

}  // namespace boron::core
