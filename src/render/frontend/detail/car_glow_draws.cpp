#include <array>
#include <cmath>
#include <cstdint>

#include "render/frontend/detail/draw_builders.h"
#include "render/frontend/detail/glow_lamp.h"
#include "render/frontend/lamp_tables.h"

namespace kamata::render::detail {

namespace {

// The alpha at the ring's centre, and what the star's level is divided by for its alpha (the game shifts it right by three), in game alpha bytes.
constexpr float kRingAlpha = 128.0f;
constexpr std::int32_t kStarAlphaShift = 3;

// What the gate leaves for the draw: the star's level (`0x334E28`) and the disc's alpha (`0x334E3C`), from the lamps' level and the facing value.
struct GlowLevels {
  std::int32_t star, disc;
};
GlowLevels glowLevels(const view::GlowFacts& glow, float facing) {
  const float level = static_cast<float>(glow.level);
  const float disc = glow.divisor == 1 ? level * (facing - kFacingLeast) : (level * (facing - kFacingLeast)) / static_cast<float>(glow.divisor);
  // Four successive squares at 0x228EA8..B4. The scenery lamps reach the fourth power in a different order.
  const float square = facing * facing;
  const float fourth = square * square;
  const float eighth = fourth * fourth;
  const float power = eighth * eighth;
  return {truncated(level * (power < 0.0f ? 0.0f : power)), truncated(disc)};
}

}  // namespace

core::Status addCarGlowDraws(CommandStream& stream, const Scene& scene, const view::ViewFacts& drawn, float widening) {
  if (!view::isPosed(drawn.camera)) return core::done();
  const Eye eye = makeEye(stream, drawn.camera);
  const GlowTables tables = makeGlowTables();
  EffectGeometry& effects = stream.effects;
  const auto firstIndex = static_cast<std::uint32_t>(effects.indices.size());
  for (std::size_t i = 0; i < static_cast<std::size_t>(drawn.carCount); ++i) {
    const view::CarFacts& car = drawn.cars[i];
    if (!view::carDrawn(car, widening) || car.glow.lamps == 0) continue;
    // The facing value: the view depth of the car's backward axis, one when its front points straight at the camera.
    const float facing = facingOf(eye, car.pose);
    if (!(facing - kFacingLeast >= 0.0f)) continue;
    const GlowLevels levels = glowLevels(car.glow, facing);
    // A car's glow is white, its disc's alpha and its star's come from the gate's levels, and its scale is `max(1 / w, 1.5)`.
    GlowShape shape;
    shape.discColour = {1.0f, 1.0f, 1.0f};
    shape.discAlpha = static_cast<float>(levels.disc);
    shape.starAlpha = static_cast<float>(levels.star >> kStarAlphaShift);
    shape.ringAlpha = kRingAlpha;
    shape.sizeMin = kGlowLeastScale;
    for (std::uint8_t lamp = 0; lamp < car.glow.lamps; ++lamp) {
      std::array<float, 3> local = car.glow.point;
      if (lamp == 1) local[0] = -local[0];
      const std::array<float, 3> world = worldOf(car.pose, local);
      local[2] += car.glow.push;
      if (auto s = addGlow(effects, eye, tables, world, worldOf(car.pose, local), shape, 1); !s.ok()) return s;
    }
  }
  if (effects.indices.size() == firstIndex) return core::done();
  Draw draw;
  draw.mesh = kEffectMesh;
  draw.firstIndex = firstIndex;
  draw.indexCount = static_cast<std::uint32_t>(effects.indices.size()) - firstIndex;
  draw.material = scene.haloMaterial;
  stream.draws[static_cast<std::size_t>(PassKind::LampGlow)].push_back(draw);
  return core::done();
}

}  // namespace kamata::render::detail
