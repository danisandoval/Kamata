#pragma once
// The lamp glow the game draws for a car's lamps (`0x224F68`, docs/behaviour/car-lamp-glow.md 3, 4) and for a scenery object's lamps and the night beacon (`0x225860`, docs/behaviour/scenery-objects.md 4.3, 4.4): a
// coloured disc into a buffer, then the soft star, six spikes and the ring, all sampling that disc, as frame geometry for the halo shader. The two functions of the game differ only in what they are given (the
// disc's colour, which of the alphas come from the lamp's levels, the scale's constants), which `GlowShape` carries, so both builders share this one.
#include <array>
#include <cstdint>

#include "core/vec4.h"
#include "core/status.h"
#include "render/frontend/detail/halo_geometry.h"
#include "render/frontend/lamp_tables.h"

namespace kamata::render::detail {

// The facing value a lamp needs to glow (the gate of a car's glow `0x228D98` and the immediate 0x3F000000 of `0x23B8C8`).
inline constexpr float kFacingLeast = 0.5f;

// What one call of the game's glow draw is given. The alphas are game alpha bytes (128 is one).
struct GlowShape {
  std::array<float, 3> discColour{};   // the disc's colour over 255 (a car's is white)
  float discAlpha = 0.0f;              // at the disc's centre, falling to 0 at its rim
  float starAlpha = 0.0f;              // at the star's centre and at the centres of its six spikes
  float ringAlpha = 0.0f;              // at the ring's centre
  float sizeMin = 0.0f;                // the glow's scale is `max(sizeMul / w, sizeMin)`, w the view depth over the focal length
  float sizeMul = 1.0f;
};

// A float as the game makes an integer of it: towards zero (`0x2D2C40`).
inline std::int32_t truncated(float value) { return static_cast<std::int32_t>(value); }

// The facing value (`0x228D98`, `0x23B8C8`): the z of `(0, 0, -1, 1)` through the pose's rotation and the view, which is one when the pose's z axis points straight at the camera.
inline float facingOf(const Eye& eye, const core::Mat4& pose) { return 0.0f - (pose.row[2].x * eye.forward.x + pose.row[2].y * eye.forward.y + pose.row[2].z * eye.forward.z); }

// `((f f) f) f`, squared, squared again: the sixteenth power for the scenery lamps.
inline float sixteenthPower(float f) {
  float power = f * f * f * f;
  power = power * power;
  return power * power;
}

// A point of a frame's own (row vectors: the pose's rows are the frame's axes and its place) in the world.
inline std::array<float, 3> worldOf(const core::Mat4& pose, const std::array<float, 3>& p) {
  return {p[0] * pose.row[0].x + p[1] * pose.row[1].x + p[2] * pose.row[2].x + pose.row[3].x, p[0] * pose.row[0].y + p[1] * pose.row[1].y + p[2] * pose.row[2].y + pose.row[3].y,
          p[0] * pose.row[0].z + p[1] * pose.row[1].z + p[2] * pose.row[2].z + pose.row[3].z};
}

// The glow of a lamp at `at` (the pixel and the scale come from it), tested for depth at `depthPoint` (the game's glow is tested a little in front of a car's lamp; a lamp of a scenery object passes the same point twice),
// appended `repeats` times (the game's lamp draw calls the glow three times: the glow is additive). Nothing is added when the point is behind the eye or outside the view rectangle (`0x224F68`, `0x225860`).
// Fails when the frame's own geometry has no room for it.
core::Status addGlow(EffectGeometry& effects, const Eye& eye, const GlowTables& tables, const std::array<float, 3>& at, const std::array<float, 3>& depthPoint, const GlowShape& shape, int repeats);

}  // namespace kamata::render::detail
