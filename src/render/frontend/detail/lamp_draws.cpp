#include <algorithm>
#include <array>
#include <cmath>
#include <string>

#include "core/rotation.h"
#include "render/frontend/detail/draw_builders.h"
#include "render/frontend/detail/halo_geometry.h"
#include "render/frontend/lamp_tables.h"
#include "render/frontend/projection.h"

namespace kamata::render::detail {

namespace {

// A lamp is drawn when its centre is inside the view rectangle less a column and a line (the program's clip against half width less one and half height less one).
constexpr float kLampClipColumns = kHalfColumns - 1.0f, kLampClipLines = kHalfFieldLines - 1.0f;
// The disc is drawn 64 course units nearer the eye than the lamp (the program subtracts 64 from the view z), which is what keeps the lamp's own post from hiding it.
constexpr float kDiscTowardsEye = 64.0f;
// The alpha at the centre of the two circles (the program's word 0x3B7), in game alpha bytes; 128 is one.
constexpr float kCircleAlpha = 85.0f;
// A glare is not drawn when a corner leaves the chip's guard band: 2047 picture units from the centre either way.
constexpr float kGuardBand = 2047.0f;
// The room the lamps may take of the frame's own geometry (the smoke's full pool keeps its own, `kMaxEffectVertices`): a lamp is 63 vertices and 144 indices, a glare 4 and 6. The farthest lamps of a frame beyond the
// limit are not drawn (the blocks are listed nearest first); a frame has not been seen to reach it.
constexpr std::size_t kMaxLamps = 256, kMaxGlares = 1024;
static_assert(kMaxLamps * 63 + kMaxGlares * 4 + 14 + view::kMaxParticles * 12u <= kMaxEffectVertices && kMaxLamps * 144 + kMaxGlares * 6 + 36 + view::kMaxParticles * 18u <= kMaxEffectIndices, "the lamps and the smoke fit the room of the frame's own geometry");

// The sun fan (course-draw-passes.md 1.5). A zero disc radius selects a single visibility value for the whole fan in the halo shader.
void addSun(CommandStream& stream, const Scene& scene, const Eye& eye, const LampTables& tables) {
  const auto& p = scene.sun.position;
  const core::Vec4 clip = core::transform(stream.frame.skyViewProjection, {p[0], p[1], p[2], 1.0f});
  if (!(clip.w > 0.0f)) return;
  const float x = clip.x / clip.w, y = clip.y / clip.w;
  const float halfWidth = kHalfColumns * eye.aspect / kReferenceAspect;
  const float column = x * halfWidth, line = -y * kHalfFieldLines;
  if (std::abs(column) >= halfWidth + 8.0f || std::abs(line) >= kHalfFieldLines + 8.0f) return;
  const float distance = std::sqrt(column * column + 4.0f * line * line);
  HaloVertex v{};
  v.x = x;
  v.y = y;
  v.centreX = (0.5f + 0.5f * x) * eye.width;
  v.centreY = (0.5f - 0.5f * y) * eye.height;
  std::copy(scene.sun.colour.begin(), scene.sun.colour.end(), v.disc);
  v.alpha = std::trunc(std::max(1.0f, 3.0f - distance / 100.0f) * 20.0f);
  auto& effects = stream.effects;
  const auto centre = static_cast<std::uint32_t>(effects.vertices.size());
  addHaloVertex(effects, v);
  v.alpha = 0.0f;
  constexpr float radius = 600.0f;
  for (const auto& point : tables.disc) {
    v.x = x + point[0] * (radius / kLampDiscRadius) / halfWidth;
    v.y = y - point[1] * (radius / kLampDiscRadius) / kHalfFieldLines;
    addHaloVertex(effects, v);
  }
  Draw draw;
  draw.mesh = kEffectMesh;
  draw.firstIndex = static_cast<std::uint32_t>(effects.indices.size());
  draw.indexCount = 36;
  draw.material = scene.haloMaterial;
  for (std::uint32_t i = 1; i <= 12; ++i) {
    effects.indices.insert(effects.indices.end(), {centre, centre + i, centre + i + 1});
  }
  stream.draws[static_cast<std::size_t>(PassKind::LampGlow)].push_back(draw);
}

// One lamp's 48 triangles (docs/behaviour/course-lamps.md 2.3): the star, six spikes, and two circles. Every vertex carries the place it samples the disc at (the disc's rim at its angle, stretched along the spokes).
void addLamp(EffectGeometry& effects, const Eye& eye, const LampTables& tables, const SceneLamp& lamp, const Seen& at, const Placed& centre, float disc, float scale) {
  const float clipPerColumn = (2.0f / kColumns) * (kReferenceAspect / eye.aspect), clipPerLine = 2.0f / kFieldLines;
  HaloVertex h{};
  h.z = disc;
  h.centreColumn = kHalfColumns + at.column;
  h.centreLine = kHalfFieldLines + at.line;
  h.scale = kLampDiscRadius * scale;   // the disc's radius in columns
  for (int c = 0; c < 3; ++c) h.disc[c] = static_cast<float>(lamp.colour[c]) / 255.0f;
  h.centreX = (centre.x * 0.5f + 0.5f) * eye.width;
  h.centreY = (0.5f - centre.y * 0.5f) * eye.height;
  h.discAlpha = static_cast<float>(lamp.colour[3]) * kAlphaOne;
  const auto vertex = [&](const std::array<float, 2>& shape, const std::array<float, 2>& rim, float alpha) {
    HaloVertex v = h;
    v.x = centre.x + shape[0] * scale * clipPerColumn;
    v.y = centre.y - shape[1] * scale * clipPerLine;
    v.discU = rim[0] * scale;
    v.discV = rim[1] * scale;
    v.alpha = alpha;
    addHaloVertex(effects, v);
    return static_cast<std::uint32_t>(effects.vertices.size() - 1);
  };
  constexpr std::array<float, 2> kZero = {0.0f, 0.0f};
  const float halo = static_cast<float>(lamp.haloAlpha);
  const auto fan = [&](const std::array<std::array<float, 2>, 13>& shape, float centreAlpha) {
    const std::uint32_t first = vertex(kZero, kZero, centreAlpha);
    for (std::size_t i = 0; i < 12; ++i) vertex(shape[i], tables.disc[i], 0.0f);
    for (std::uint32_t i = 0; i < 12; ++i) {
      effects.indices.push_back(first);
      effects.indices.push_back(first + 1 + i);
      effects.indices.push_back(first + 1 + (i + 1) % 12);
    }
  };
  fan(tables.star, halo);
  // The spikes at the odd points: the tip of the star there, its two neighbours and the centre; the tip samples the disc's centre and the centre the disc's rim at the tip's angle.
  for (std::size_t i = 1; i < 12; i += 2) {
    const std::uint32_t tip = vertex(tables.star[i], kZero, 0.0f);
    const std::uint32_t before = vertex(tables.star[i - 1], tables.disc[i - 1], 0.0f);
    const std::uint32_t middle = vertex(kZero, tables.disc[i], halo);
    const std::uint32_t after = vertex(tables.star[i + 1], tables.disc[i + 1], 0.0f);
    for (const std::uint32_t k : {tip, before, middle, tip, middle, after}) effects.indices.push_back(k);
  }
  fan(tables.wide, kCircleAlpha);
  fan(tables.narrow, kCircleAlpha);
}

// Pass 2: the lamps of every listed block, the nearest block first (the game walks the list upwards for the glow and the glares, and downwards for the course), as one draw of the frame's own geometry.
void addHalos(CommandStream& stream, const Scene& scene, const view::CourseFacts& course, const Eye& eye, const LampTables& tables) {
  EffectGeometry& effects = stream.effects;
  const auto firstIndex = static_cast<std::uint32_t>(effects.indices.size());
  std::size_t lamps = 0;
  for (std::uint16_t b = 0; b < course.blockCount && lamps < kMaxLamps; ++b) {
    for (const SceneLamp& lamp : scene.courseLamps[course.blocks[b].block].lamps) {
      const Seen at = seen(eye, lamp.position);
      if (!(at.depth > 0.0f)) continue;
      const float scale = eye.focal / at.depth - kLampScaleBias;   // 1 / w, w the depth over the focal length
      if (!(scale > 0.0f)) continue;
      if (!(std::fabs(at.column) < kLampClipColumns && std::fabs(at.line) < kLampClipLines)) continue;
      const Placed centre = place(eye, lamp.position);
      const float nearer[3] = {lamp.position[0] - kDiscTowardsEye * eye.forward.x, lamp.position[1] - kDiscTowardsEye * eye.forward.y, lamp.position[2] - kDiscTowardsEye * eye.forward.z};
      addLamp(effects, eye, tables, lamp, at, centre, place(eye, nearer).z, scale);
      if (++lamps == kMaxLamps) break;
    }
  }
  if (effects.indices.size() == firstIndex) return;
  Draw draw;
  draw.mesh = kEffectMesh;
  draw.firstIndex = firstIndex;
  draw.indexCount = static_cast<std::uint32_t>(effects.indices.size()) - firstIndex;
  draw.material = scene.haloMaterial;
  stream.draws[static_cast<std::size_t>(PassKind::CourseGlow2)].push_back(draw);
}

// One glare's quad from corner 1 to corner 2 (clip space, the depth of corner 2), or nothing when a corner is behind the eye or past the guard band. Returns whether it was added.
bool addGlareQuad(EffectGeometry& effects, const Eye& eye, const SceneGlare& glare, std::uint8_t alpha) {
  Placed placed[2];
  for (std::size_t k = 0; k < 2; ++k) {
    // The corner is an offset in the camera's frame (x right, y down, z forward): the program turns it by the camera's rotation, so a glare always faces the camera.
    const float* o = glare.corner[k];
    float corner[3];
    corner[0] = glare.anchor[0] + o[0] * eye.right.x + o[1] * eye.down.x + o[2] * eye.forward.x;
    corner[1] = glare.anchor[1] + o[0] * eye.right.y + o[1] * eye.down.y + o[2] * eye.forward.y;
    corner[2] = glare.anchor[2] + o[0] * eye.right.z + o[1] * eye.down.z + o[2] * eye.forward.z;
    const Seen at = seen(eye, corner);
    if (!(at.depth > 0.0f) || !(std::fabs(at.column) <= kGuardBand && std::fabs(at.line) <= kGuardBand)) return false;
    placed[k] = place(eye, corner);
  }
  const auto first = static_cast<std::uint32_t>(effects.vertices.size());
  const float xs[4] = {placed[0].x, placed[1].x, placed[0].x, placed[1].x}, ys[4] = {placed[0].y, placed[0].y, placed[1].y, placed[1].y};
  const float us[4] = {glare.uv[0][0], glare.uv[1][0], glare.uv[0][0], glare.uv[1][0]}, vs[4] = {glare.uv[0][1], glare.uv[0][1], glare.uv[1][1], glare.uv[1][1]};
  for (int k = 0; k < 4; ++k) {
    SceneVertex v;
    v.position[0] = xs[k]; v.position[1] = ys[k]; v.position[2] = placed[1].z;
    v.colour[3] = static_cast<float>(alpha) * kAlphaOne;
    v.uv[0] = us[k]; v.uv[1] = vs[k];
    effects.vertices.push_back(v);
  }
  for (const std::uint32_t i : {0u, 1u, 2u, 2u, 1u, 3u}) effects.indices.push_back(first + i);
  return true;
}

// Pass 3: the glares that are on this tick, a draw to each picture (consecutive glares of one material share a draw).
void addGlares(CommandStream& stream, const Scene& scene, const view::CourseFacts& course, const Eye& eye, const BlinkTables& blink, std::uint32_t raceTicks) {
  std::vector<Draw>& draws = stream.draws[static_cast<std::size_t>(PassKind::CourseHalo3)];
  std::size_t added = 0;
  for (std::uint16_t b = 0; b < course.blockCount && added < kMaxGlares; ++b) {
    for (const SceneGlare& glare : scene.courseLamps[course.blocks[b].block].glares) {
      const std::uint8_t alpha = glareAlpha(blink, glare.phase, glare.selector, raceTicks);
      if (alpha == 0) continue;
      const auto firstIndex = static_cast<std::uint32_t>(stream.effects.indices.size());
      if (!addGlareQuad(stream.effects, eye, glare, alpha)) continue;
      if (!draws.empty() && draws.back().material == glare.material) {
        draws.back().indexCount += 6;
      } else {
        Draw draw;
        draw.mesh = kEffectMesh;
        draw.firstIndex = firstIndex;
        draw.indexCount = 6;
        draw.material = glare.material;
        draws.push_back(draw);
      }
      ++added;
    }
  }
}

// Pass 3's blinking strips: for every listed block, the nearest first, the triangles of the strips that are on at this tick, white (the byte 255: twice the picture, held at one) at the blink's alpha;
// a draw to each batch that has any. Fails when they need more of the frame's own geometry than it holds.
core::Status addBlinkStrips(CommandStream& stream, const Scene& scene, const view::CourseFacts& course, const BlinkTables& blink, std::uint32_t raceTicks) {
  constexpr float kWhite = 255.0f / 128.0f;
  EffectGeometry& effects = stream.effects;
  std::vector<Draw>& draws = stream.draws[static_cast<std::size_t>(PassKind::CourseStrips3)];
  std::array<std::uint8_t, 60> alphaOf{};
  for (std::size_t phase = 0; phase < alphaOf.size(); ++phase) alphaOf[phase] = stripAlpha(blink, static_cast<std::int32_t>(phase), raceTicks);
  for (std::uint16_t b = 0; b < course.blockCount; ++b) {
    for (const SceneBlinkStrips& batch : scene.courseLamps[course.blocks[b].block].strips) {
      if (effects.vertices.size() + batch.vertices.size() > kMaxEffectVertices || effects.indices.size() + batch.indices.size() > kMaxEffectIndices)
        return core::failed("the course's blinking strips need more effect geometry than a frame holds");
      const auto firstVertex = static_cast<std::uint32_t>(effects.vertices.size());
      const auto firstIndex = static_cast<std::uint32_t>(effects.indices.size());
      for (std::size_t i = 0; i + 2 < batch.indices.size(); i += 3) {
        if (alphaOf[static_cast<std::size_t>(batch.phase[batch.indices[i]])] == 0) continue;
        for (std::size_t k = 0; k < 3; ++k) effects.indices.push_back(firstVertex + batch.indices[i + k]);
      }
      if (effects.indices.size() == firstIndex) continue;   // every strip of the batch is off: no vertex is pushed
      for (std::size_t v = 0; v < batch.vertices.size(); ++v) {
        SceneVertex vertex = batch.vertices[v];
        vertex.colour[0] = vertex.colour[1] = vertex.colour[2] = kWhite;
        vertex.colour[3] = static_cast<float>(alphaOf[static_cast<std::size_t>(batch.phase[v])]) * kAlphaOne;
        effects.vertices.push_back(vertex);
      }
      Draw draw;
      draw.mesh = kEffectMesh;
      draw.firstIndex = firstIndex;
      draw.indexCount = static_cast<std::uint32_t>(effects.indices.size()) - firstIndex;
      draw.material = batch.material;
      draws.push_back(draw);
    }
  }
  return core::done();
}

}  // namespace

core::Status addLampDraws(CommandStream& stream, const Scene& scene, const view::ViewFacts& drawn) {
  if (!view::isPosed(drawn.camera) || (!scene.sun.enabled && scene.courseLamps.empty())) return core::done();
  const Eye eye = makeEye(stream, drawn.camera);
  const LampTables tables = makeLampTables();
  if (scene.sun.enabled) addSun(stream, scene, eye, tables);
  if (scene.courseLamps.empty()) return core::done();
  const view::CourseFacts& course = drawn.course;
  for (std::uint16_t i = 0; i < course.blockCount; ++i) {
    if (course.blocks[i].block >= scene.courseLamps.size()) return core::failed("the course's block list names block " + std::to_string(course.blocks[i].block) + ", and the scene's lamps cover " + std::to_string(scene.courseLamps.size()));
  }
  addHalos(stream, scene, course, eye, tables);
  const BlinkTables blink = makeBlinkTables();
  addGlares(stream, scene, course, eye, blink, drawn.raceTicks);
  return addBlinkStrips(stream, scene, course, blink, drawn.raceTicks);
}

}  // namespace kamata::render::detail
