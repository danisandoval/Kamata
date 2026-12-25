// A lit course's lamps and glares (docs/behaviour/course-lamps.md): the shape and blink tables against the values read from the game's memory, the blink's cycles, and the halo and glare draws of a made-up
// scene. Disc-free. What each check protects is stated at it.
#include <cmath>
#include <cstdint>
#include <cstdio>

#include "check.h"
#include "render/frontend/detail/draw_builders.h"
#include "render/frontend/lamp_tables.h"
#include "render/frontend/projection.h"

using namespace kamata::render;
namespace view = kamata::view;

namespace {

bool near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

// The camera looks down +z from the origin with the identity pose (x right, y down), a wide field, and the 597 x 448 picture.
CommandStream rigStream(view::ViewFacts& facts) {
  facts.camera.pose = kamata::core::identity();
  facts.camera.verticalFieldOfView = 0.9f;
  facts.camera.horizontalFieldOfView = 1.2f;
  facts.camera.nearDistance = 1.0f;
  facts.camera.farDistance = 20000.0f;
  facts.course.blockCount = 1;
  facts.course.blocks[0] = {0, 0};
  CommandStream stream;
  stream.frame.renderWidth = 597;
  stream.frame.renderHeight = 448;
  stream.frame.viewProjection = cameraMatrices(facts.camera, 597.0f / 448.0f, 0.0f, 0.0f).viewProjection;
  return stream;
}

SceneLamp lampAt(float x, float y, float z) {
  SceneLamp lamp;
  lamp.position[0] = x; lamp.position[1] = y; lamp.position[2] = z;
  lamp.colour[0] = 182; lamp.colour[1] = 207; lamp.colour[2] = 186; lamp.colour[3] = 96;
  lamp.haloAlpha = 30;
  return lamp;
}

SceneGlare glareAt(float x, float y, float z, std::int16_t phase, std::int16_t selector) {
  SceneGlare glare;
  glare.anchor[0] = x; glare.anchor[1] = y; glare.anchor[2] = z;
  glare.corner[0][0] = -1.0f; glare.corner[0][1] = -1.0f;
  glare.corner[1][0] = 1.0f; glare.corner[1][1] = 1.0f;
  glare.uv[1][0] = glare.uv[1][1] = 1.0f;
  glare.phase = phase;
  glare.selector = selector;
  return glare;
}

}  // namespace

// One suite of a merged test executable: its runner's main calls it (tests/suite_runner.h).
int runLampUnit() {
  // The sky fan follows the view, vanishes behind the eye or outside the view and leaves disabled courses alone.
  {
    Scene scene;
    scene.courseLamps.resize(1);
    view::ViewFacts facts{};
    auto stream = rigStream(facts);
    stream.frame.skyViewProjection = stream.frame.viewProjection;
    const auto& draws = stream.draws[static_cast<std::size_t>(PassKind::LampGlow)];
    scene.sun.position = {0, 0, 20};
    scene.sun.colour = {1, 0.75f, 0.25f};
    CHECK(detail::addLampDraws(stream, scene, facts).ok() && draws.empty());
    scene.sun.enabled = true;
    scene.sun.position[2] = -20;
    CHECK(detail::addLampDraws(stream, scene, facts).ok() && draws.empty());
    scene.sun.position = {100, 0, 20};
    CHECK(detail::addLampDraws(stream, scene, facts).ok() && draws.empty());
    scene.sun.position = {0, 0, 20};
    CHECK(detail::addLampDraws(stream, scene, facts).ok());
    CHECK(draws.size() == 1 && draws.front().indexCount == 36);
    CHECK(stream.effects.vertices.size() == 14 && stream.effects.indices.size() == 36);
    const auto& centre = stream.effects.vertices.front();
    CHECK(centre.colour[1] == 0.75f && centre.colour[2] == 0.25f);
    CHECK(near(centre.colour[3], 60.0f / 128.0f, 1.0f / 128.0f));
    CHECK(stream.effects.vertices.back().colour[3] == 0.0f);
  }
  // The blink tables, as the game's memory holds them (read at tick 2512 of the owner's race r4; a double-precision sine gives 95 and 32 where the game's sinf gives 96 and 31).
  const BlinkTables blink = makeBlinkTables();
  const std::uint8_t fadeIn[15] = {0, 1, 5, 12, 21, 32, 44, 57, 70, 83, 96, 106, 115, 122, 126};
  const std::uint8_t fadeOut[15] = {128, 126, 122, 115, 106, 96, 83, 70, 57, 44, 31, 21, 12, 5, 1};
  for (std::size_t i = 0; i < 15; ++i) {
    CHECK(blink.fadeIn[i] == fadeIn[i]);
    CHECK(blink.fadeOut[i] == fadeOut[i]);
  }

  // The shapes: the points of the game's tables at tick 2512 (disc: (-9.1, 0), (-7.881, -2.275); star: spikes of 63 at the points 3 and 9, the field lines' half height), and the first point closing the ring.
  const LampTables tables = makeLampTables();
  CHECK(near(tables.disc[0][0], -9.1f, 1e-4f) && near(tables.disc[0][1], 0.0f, 1e-4f));
  CHECK(near(tables.disc[1][0], -7.881f, 1e-3f) && near(tables.disc[1][1], -2.275f, 1e-3f));
  CHECK(near(tables.star[3][0], 0.0f, 1e-3f) && near(tables.star[3][1], -31.5f, 1e-3f) && near(tables.star[9][1], 31.5f, 1e-3f));
  CHECK(near(tables.wide[0][0], -70.0f, 1e-3f) && near(tables.narrow[6][0], 35.0f, 1e-3f));
  for (std::size_t k = 0; k < 2; ++k) CHECK(tables.star[12][k] == tables.star[0][k] && tables.wide[12][k] == tables.wide[0][k]);
  // The lamp glow (0x224C68): the cosine in x, the sine halved in y, as the course's; the star's streaks at the points 3 and 9 (vertical: 18 stretched, 9 lines), its odd points at 5, the ring at 10. (The first
  // reading had the sine in x, which turns the streaks horizontal; the oracle's frame 5355 of the night replay shows the monorail's lamps with vertical streaks: scenery-objects.md 4.3.)
  const GlowTables glow = makeGlowTables();
  CHECK(near(glow.disc[0][0], -1.3f, 1e-4f) && near(glow.disc[0][1], 0.0f, 1e-4f) && near(glow.disc[3][0], 0.0f, 1e-4f) && near(glow.disc[3][1], -0.65f, 1e-4f));
  CHECK(near(glow.star[3][1], -9.0f, 1e-3f) && near(glow.star[9][1], 9.0f, 1e-3f) && near(glow.star[3][0], 0.0f, 1e-3f) && near(glow.star[1][0], -4.330f, 1e-3f) && near(glow.star[1][1], -1.25f, 1e-3f) && near(glow.star[6][0], 1.3f, 1e-3f));
  CHECK(near(glow.ring[9][1], 5.0f, 1e-3f) && near(glow.ring[6][0], 10.0f, 1e-3f) && glow.ring[12][0] == glow.ring[0][0] && glow.star[12][1] == glow.star[0][1]);

  // The blink. A selector below zero is always on. Selector 0 cycles in 90 ticks: with the phase put so that the cycle's step is 75 + 3 the alpha is FADEOUT[3] (115), and 128 inside the plateau, 0 past the fade out.
  CHECK(glareAlpha(blink, 5, -1, 123456) == 128);
  const std::uint32_t at = 10;   // the clock is ticks mod 90 = 10
  CHECK(glareAlpha(blink, 78 - 10, 0, at) == 115);
  CHECK(glareAlpha(blink, 30 - 10, 0, at) == 128);
  CHECK(glareAlpha(blink, 3 - 10 + 90, 0, at) == fadeIn[3]);   // the step wraps once: 83 + 10 = 93 -> 3
  // Selector above zero cycles in 120: the steps 90 to 119 are dark.
  CHECK(glareAlpha(blink, 100 - 10, 1, at) == 0);
  CHECK(glareAlpha(blink, 80 - 10, 1, at) == fadeOut[5]);
  // The same tick modulo the period gives the same alpha.
  CHECK(glareAlpha(blink, 40, 0, at) == glareAlpha(blink, 40, 0, at + 90));
  CHECK(glareAlpha(blink, 40, 1, at) == glareAlpha(blink, 40, 1, at + 120));

  // The halos: a lamp 500 units ahead is drawn as one draw of 63 vertices and 144 indices (48 triangles); a lamp behind the camera, one beyond 3.5 focal lengths and one off the view rectangle are not.
  {
    view::ViewFacts facts;
    CommandStream stream = rigStream(facts);
    Scene scene;
    SceneBlockLamps block;
    block.lamps = {lampAt(0, 0, 500), lampAt(0, 0, -500), lampAt(0, 0, 5000), lampAt(1000, 0, 500)};
    scene.courseLamps.push_back(block);
    CHECK(detail::addLampDraws(stream, scene, facts).ok());
    const auto& halos = stream.draws[static_cast<std::size_t>(PassKind::CourseGlow2)];
    CHECK(halos.size() == 1 && halos[0].mesh == kEffectMesh && halos[0].indexCount == 144);
    CHECK(stream.effects.vertices.size() == 63 && stream.effects.indices.size() == 144);
    // The scale is 1 / w - 0.2857143 with w the depth over the focal length (320 over the horizontal tangent): at depth 500 and a horizontal field of 1.2 radians.
    const float focal = 320.0f / std::tan(0.6f);
    const float scale = focal / 500.0f - kLampScaleBias;
    CHECK(!stream.effects.vertices.empty() && near(stream.effects.vertices[0].normal[2], kLampDiscRadius * scale, 1e-3f));
    // The centre vertex is the picture's centre, its colour the disc's over 255 and its alpha the halo's over 128; the disc's depth is nearer than the lamp's.
    const SceneVertex& centre = stream.effects.vertices[0];
    CHECK(near(centre.position[0], 0.0f, 3e-3f) && near(centre.position[1], 0.0f, 3e-3f) && near(centre.colour[3], 30.0f / 128.0f, 1e-6f));
    CHECK(near(centre.colour[0], 182.0f / 255.0f, 1e-6f) && near(centre.colourB[2], 96.0f / 128.0f, 1e-6f));
    CHECK(centre.position[2] > 0.0f && centre.position[2] <= 1.0f);
    // The star's up spike is 63 x scale / 2 field lines above the centre (clip y is up): 24.4 lines at the scale 0.776.
    const SceneVertex& tip = stream.effects.vertices[1 + 3];
    CHECK(near(tip.position[1] - centre.position[1], 31.5f * scale * (2.0f / 224.0f), 1e-5f) && near(tip.position[0], centre.position[0], 1e-5f));
  }

  // The glares: the ones that are on are drawn, a quad each, a draw per picture; an off one, one behind the camera and one past the guard band are not.
  {
    view::ViewFacts facts;
    facts.raceTicks = 7;
    CommandStream stream = rigStream(facts);
    Scene scene;
    scene.courseLamps.push_back({});
    SceneBlockLamps& block = scene.courseLamps[0];
    block.glares = {glareAt(0, 0, 500, 0, -1), glareAt(10, 0, 500, 90, 1), glareAt(0, 0, -500, 0, -1), glareAt(1.0e6f, 0, 500, 0, -1), glareAt(0, 0, 500, 78 - 7, 0)};
    CHECK(detail::addLampDraws(stream, scene, facts).ok());
    const auto& draws = stream.draws[static_cast<std::size_t>(PassKind::CourseHalo3)];
    CHECK(draws.size() == 1 && draws[0].indexCount == 12);   // two glares share their (default) material
    CHECK(stream.effects.vertices.size() == 8);
    CHECK(near(stream.effects.vertices[0].colour[3], 1.0f, 1e-6f) && near(stream.effects.vertices[4].colour[3], 115.0f / 128.0f, 1e-6f));
  }

  // The strips' blink (course-lamps.md 4): 60 steps; the capture of r4 (fields 5516 to 5518, the ticks 2999 to 3001, `raceTicks` one more) has the phase 30 at 128, 126, 122 and the phase 0 at 0, 1, 5.
  CHECK(stripAlpha(blink, 30, 3000) == 128 && stripAlpha(blink, 30, 3001) == 126 && stripAlpha(blink, 30, 3002) == 122);
  CHECK(stripAlpha(blink, 0, 3000) == 0 && stripAlpha(blink, 0, 3001) == 1 && stripAlpha(blink, 0, 3002) == 5);
  CHECK(stripAlpha(blink, 59, 0) == 0 && stripAlpha(blink, 59, 1) == fadeIn[0] && stripAlpha(blink, 15, 0) == 128 && stripAlpha(blink, 44, 0) == fadeOut[14] && stripAlpha(blink, 45, 0) == 0);
  CHECK(stripAlpha(blink, 7, 13) == stripAlpha(blink, 7, 73));

  // The blinking strips: a batch of two strips (a quad each), one on and one off at the tick, is one draw of the on strip's two triangles in the strips' pass, white (255 over 128) at the blink's alpha; the
  // batch's vertices are all copied (the draw names the on strip's); with both strips off nothing is pushed.
  {
    view::ViewFacts facts;
    facts.raceTicks = 20;   // the phase 0 is at step 20 (on, 128), the phase 30 at step 50 (off)
    CommandStream stream = rigStream(facts);
    Scene scene;
    scene.courseLamps.push_back({});
    SceneBlinkStrips batch;
    batch.material = MaterialId{3};
    batch.vertices.resize(8);
    for (std::size_t v = 0; v < 8; ++v) batch.vertices[v].position[2] = 500.0f;
    batch.phase = {0, 0, 0, 0, 30, 30, 30, 30};
    batch.indices = {0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7};
    scene.courseLamps[0].strips.push_back(batch);
    CHECK(detail::addLampDraws(stream, scene, facts).ok());
    const auto& draws = stream.draws[static_cast<std::size_t>(PassKind::CourseStrips3)];
    CHECK(draws.size() == 1 && draws[0].mesh == kEffectMesh && draws[0].indexCount == 6 && draws[0].material == MaterialId{3});
    CHECK(stream.effects.vertices.size() == 8 && stream.effects.indices.size() == 6 && stream.effects.indices[5] == 3);
    CHECK(near(stream.effects.vertices[0].colour[0], 255.0f / 128.0f, 1e-6f) && near(stream.effects.vertices[0].colour[3], 1.0f, 1e-6f) && stream.effects.vertices[4].colour[3] == 0.0f);
    facts.raceTicks = 50;   // steps 50 and 20 (after the wrap): the first is off, the second on
    CommandStream later = rigStream(facts);
    CHECK(detail::addLampDraws(later, scene, facts).ok());
    CHECK(later.draws[static_cast<std::size_t>(PassKind::CourseStrips3)].size() == 1 && later.effects.indices[0] == 4);
    scene.courseLamps[0].strips[0].phase = {30, 30, 30, 30, 30, 30, 30, 30};
    facts.raceTicks = 20;
    CommandStream off = rigStream(facts);
    CHECK(detail::addLampDraws(off, scene, facts).ok());
    CHECK(off.draws[static_cast<std::size_t>(PassKind::CourseStrips3)].empty() && off.effects.vertices.empty());
  }

  if (g_failures != 0) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("lamps: ok\n");
  return 0;
}
