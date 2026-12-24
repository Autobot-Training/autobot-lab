#pragma once

#include "core/scene_data.h"

#include <array>
#include <cstdint>

// Wind, lift and drag. Simulation applies them before every physics step.
namespace boron::core {

// kg/m^3 at a height in metres above zero. 1.2 at 20 degrees.
float AirDensity(float celsius, float height = 0);

// How the wind changes over time. No gust is stronger than the amplitude, and the same seed always gives the
// same gusts.
class Gusts {
public:
    Gusts() = default;
    Gusts(uint32_t seed, float amplitude);
    Vec3 At(double seconds) const;        // m/s, to add to the steady wind

private:
    struct Wave { float strength, rate, phase; };
    std::array<std::array<Wave, 4>, 3> waves_{};
};

// What the air does to one part. Vectors point the way the user sees them: in the frame of whoever asked.
struct AirForce {
    Vec3 at = {0, 0, 0};                  // where the forces act
    Vec3 lift = {0, 0, 0}, drag = {0, 0, 0};  // N
    Vec3 flow = {0, 0, 0};                // m/s of the air against the part
    float attack = 0, sideslip = 0;       // rad, 0 when it hardly moves
    float pressure = 0;                   // N/m^2
    bool stalled = false;                 // past the stall angle
};

// Of a wing, in the part's own directions. `flow` is the air against it.
//   Below the stall angle the lift grows with the angle: CL = cl0 + cl_alpha * angle. The drag is cd0 and what
//   making lift costs. Beyond, it turns smoothly into a flat plate, from any side.
AirForce WingForce(const AeroSurface& wing, const Vec3& flow, float density);

// The drag of a plain shape and what slows its turning, in its own directions. `half` as in RobotPart.
Vec3 ShapeDrag(ProxyShape shape, const Vec3& half, const Vec3& flow, float density);
Vec3 ShapeTurnDrag(ProxyShape shape, const Vec3& half, const Vec3& spin, float density);

// Area and directions that fit the shape of a part: the thinnest side is up, the leading edge is ahead.
AeroSurface WingOfShape(const RobotPart& part);

// Whether the directions of a wing make sense: not the same line, and not zero.
bool HasWingDirections(const AeroSurface& wing);

}  // namespace boron::core
