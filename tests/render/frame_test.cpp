// The renderer's frontend (src/render/frontend), over a scene and facts made here: the command stream's structure, its hash, the history and the
// cuts, the projection and the refusals. What each check protects is stated at it. No disc and no GPU.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "check.h"
#include "core/rotation.h"
#include <memory>

#include "render/frontend/build_frame.h"
#include "render/frontend/character_geometry.h"
#include "render/frontend/pass_behaviour.h"
#include "render/frontend/command_stream.h"
#include "render/frontend/frame_views.h"
#include "render/frontend/detail/draw_builders.h"
#include "render/frontend/detail/matrix.h"
#include "render/frontend/prepare_scene.h"
#include "render/frontend/projection.h"
#include "view/effects/spark_launch.h"

using namespace kamata::render;
namespace view = kamata::view;
namespace assets = kamata::assets;
using kamata::core::Mat4;
using kamata::core::Vec4;

namespace {

bool near(float a, float b, float tolerance = 1e-4f) { return std::fabs(a - b) <= tolerance; }

constexpr std::size_t kCourse0 = static_cast<std::size_t>(PassKind::Course0);
constexpr std::size_t kCourse1 = static_cast<std::size_t>(PassKind::Course1);
constexpr std::size_t kCars = static_cast<std::size_t>(PassKind::CarBodies);   // the car bodies pass
constexpr std::size_t kSky = static_cast<std::size_t>(PassKind::Sky);
constexpr std::size_t kShadows = static_cast<std::size_t>(PassKind::Shadows);

// Materials of the scene made here: 0 replaces, 1 blends (translucent texels under the game's alpha test), 2 is a plain surface, 3 is the shadow's.
Scene makeScene() {
  Scene scene;
  Material replace;
  Material blended;
  blended.state.output.blend = behaviour::kSourceOver;
  blended.state.output.alphaTest = behaviour::kRaceTest;
  Material plain;
  scene.materials = {replace, blended, plain, Material{}};
  scene.shadowMaterial = MaterialId{3};
  std::uint32_t mesh = 0;
  const auto draws = [&](std::initializer_list<MeshItem> items) {
    MeshDraws d;
    d.mesh = MeshId{mesh++};
    d.items = items;
    return d;
  };
  for (int block = 0; block < 3; ++block) {
    scene.courseBlocks.push_back({draws({{0, 30, MaterialId{0}}, {30, 60, MaterialId{1}}}), draws({{0, 9, MaterialId{2}}})});
  }
  for (int record = 0; record < 3; ++record) scene.sky.push_back(draws({{0, 12, MaterialId{2}}}));   // the clouds, the gradient, the added piece
  // Two cars of the model 0 with parts at every level: at levels 0 to 2 the four spinning wheels, the four fixed pieces, the shell and the underbody, at level 3 the
  // wheels and the shell, at level 4 the shell alone.
  const auto part = [&](CarFrame frame, std::uint8_t wheel, std::uint32_t indexCount) { return SceneCarPart{frame, wheel, draws({{0, indexCount, MaterialId{0}}}), SceneCarPartKind::Plain, {}}; };
  SceneCar car;
  for (unsigned level = 0; level < 5; ++level) {
    std::vector<SceneCarPart>& parts = car.levels[level];
    if (level < 4) {
      for (std::uint8_t w = 0; w < 4; ++w) parts.push_back(part(CarFrame::SpinningWheel, w, 50u + w));
    }
    if (level < 3) {
      for (std::uint8_t w = 0; w < 4; ++w) parts.push_back(part(CarFrame::FixedWheel, w, 54u + w));
    }
    parts.push_back(part(CarFrame::Car, 0, 100));  // the shell
    if (level < 3) parts.push_back(part(CarFrame::Car, 0, 101));  // the underbody
  }
  car.shadow = draws({{0, 18, MaterialId{3}}});
  scene.cars = {car, car};
  return scene;
}

// By how much the dome sinks: height / 512 (the game's height / 32 in the raw positions the lift reads over 16): a point seen from an eye at y = -64 or -32 is the point 0.125 or 0.0625 lower
// (y = +) as seen from the origin. (A function of its own: the test that calls it has a large frame, and ASan's makes it overflow the stack with more locals.)
void checkSkySink(view::CameraFacts camera, const CameraMatrices& atOrigin) {
  for (const float height : {64.0f, 32.0f}) {
    camera.pose.row[3] = {0.0f, -height, 0.0f, 1.0f};
    const CameraMatrices atHeight = cameraMatrices(camera, 2.0f, 0.0f, 0.0f);
    const Vec4 seen = kamata::core::transform(atHeight.skyViewProjection, {0.0f, 0.0f, 10.0f, 1.0f});
    const Vec4 shifted = kamata::core::transform(atOrigin.skyViewProjection, {0.0f, height / 512.0f, 10.0f, 1.0f});
    CHECK(near(seen.y, shifted.y, 1e-5f) && near(seen.w, shifted.w, 1e-5f));
  }
}

Mat4 poseAt(float x, float y, float z) {
  Mat4 m = kamata::core::identity();
  m.row[3] = {x, y, z, 1.0f};
  return m;
}

view::ViewFacts makeFacts(float step) {
  view::ViewFacts f{};
  f.camera.pose = poseAt(10.0f + step, -4.0f, -30.0f + step);
  f.camera.verticalFieldOfView = 0.8f;
  f.camera.horizontalFieldOfView = 1.1f;
  f.billboard.weight = 0.25f;
  f.camera.nearDistance = 1.0f;
  f.camera.farDistance = 4000.0f;
  f.camera.cut = 1;
  f.carCount = 2;
  for (unsigned i = 0; i < 2; ++i) {
    view::CarFacts& car = f.cars[i];
    car.pose = poseAt(5.0f * static_cast<float>(i) + step, 0.0f, 20.0f + step);
    for (unsigned w = 0; w < view::kWheelsPerCar; ++w) {
      car.wheels[w].anchor = {(w % 2 == 0 ? -8.0f : 8.0f), 4.0f, (w < 2 ? 20.0f : -20.0f), 1.0f};
      car.wheels[w].spin = 0.5f + step * 0.1f;
      car.wheels[w].spinStep = 0.1f;
      car.wheels[w].yaw = w < 2 ? 0.2f : 0.0f;
    }
    car.detail = 0;
    car.visible = true;
    car.cut = 1;
  }
  f.course.blockCount = 3;
  f.course.blocks[0] = {2, 0};
  f.course.blocks[1] = {0, 0};
  f.course.blocks[2] = {1, 0};
  f.light.count = 1;
  f.light.directional[0] = {{0.0f, -1.0f, 0.0f, 0.0f}, {0.7f, 0.7f, 0.7f}};
  f.light.ambient = {0.3f, 0.3f, 0.3f};
  f.fog = {100.0f, 3000.0f, {0.5f, 0.6f, 0.8f}};
  return f;
}

struct Rig {
  Scene scene = makeScene();
  Settings settings;
  Layer2d layer;
  view::ViewFacts previous = makeFacts(0.0f), current = makeFacts(1.0f);

  kamata::core::Outcome<FrameResult> build(const FrameHistory& history, float alpha, std::uint32_t frameIndex) const {
    return buildFrame({previous, current, alpha, frameIndex, layer}, history, settings, scene);
  }
};

}  // namespace

// The cars' lamp glow (docs/behaviour/car-lamp-glow.md): a visible car whose lamps are lit and whose front points at the camera is one draw of the lamp-glow pass, 50 vertices and 36 triangles a lamp; the
// disc's alpha uses the linear term, the star's alpha the sixteenth power shifted right by three, the ring's centre one and its rim's blue 0x50;
// lamps that are off, a car that faces away, a car that is not drawn and an unposed camera draw nothing.
void checkCarGlow() {
  Rig rig;
  rig.scene.cars.resize(2);
  const kamata::core::Mat4 camera = rig.current.camera.pose;
  const kamata::core::Vec4 eye = camera.row[3], forward = camera.row[2];
  const auto place = [&](view::CarFacts& car, float sign) {
    car.pose = kamata::core::identity();
    car.pose.row[2] = {sign * forward.x, sign * forward.y, sign * forward.z, 0.0f};   // the car's front axis: against the camera's forward for a car that faces it
    car.pose.row[3] = {eye.x + 200.0f * forward.x, eye.y + 200.0f * forward.y, eye.z + 200.0f * forward.z, 1.0f};
    car.visible = true;
    car.glow = view::GlowFacts{{0.0f, 0.0f, 0.0f}, 0.0f, 255, 2, 1};
  };
  for (view::ViewFacts* facts : {&rig.previous, &rig.current}) place(facts->cars[0], -1.0f);
  const std::size_t kGlow = static_cast<std::size_t>(PassKind::LampGlow);
  const auto made = rig.build({}, 1.0f, 0);
  CHECK(made.ok());
  if (!made.ok()) return;
  const CommandStream& s = made.value.stream;
  CHECK(s.draws[kGlow].size() == 1 && s.effects.vertices.size() == 100 && s.effects.indices.size() == 216 && s.draws[kGlow][0].indexCount == 216 && s.draws[kGlow][0].mesh == kEffectMesh);
  if (s.draws[kGlow].size() != 1 || s.effects.vertices.size() != 100) return;
  const std::vector<SceneVertex>& v = s.effects.vertices;
  // Facing 1: the disc takes trunc(255 x 0.5) = 127 and the star takes 255 >> 3 = 31. Vertex 0 is the star's centre, 1 its rim (black), 13 to 36 the spikes, 37 the ring's centre, 38 its rim.
  CHECK(v[0].colour[3] == 31.0f / 128.0f && v[0].colour[0] == 1.0f && v[1].colour[3] == 0.0f && v[1].colour[0] == 0.0f && v[0].colourB[2] == 127.0f / 128.0f);
  CHECK(v[13].colour[0] == 0.0f && v[13].colour[3] == 0.0f && v[15].colour[3] == 31.0f / 128.0f && v[15].colour[0] == 1.0f);
  CHECK(v[37].colour[3] == 1.0f && v[38].colour[3] == 0.0f && v[38].colour[0] == 1.0f && v[38].colour[2] == 80.0f / 128.0f);
  // The scale is at least 1.5: the disc's radius is 1.3 columns times it, and the star's streaks at its points 3 and 9 lie above and below the centre on the centre's column, 9 lines (18 halved) from it.
  const float perLine = (v[4].position[1] - v[0].position[1]) / (9.0f * v[0].normal[2] / 1.3f);
  CHECK(v[0].normal[2] >= 1.95f - 1e-5f && perLine > 0.0f && near(v[4].position[0], v[0].position[0], 1e-5f) && near(v[10].position[1] - v[0].position[1], v[0].position[1] - v[4].position[1], 1e-5f));
  // Class 0x10 divides only the disc by six, trunc(127.5 / 6) = 21. One lamp: half the geometry.
  for (view::ViewFacts* facts : {&rig.previous, &rig.current}) facts->cars[0].glow.divisor = 6, facts->cars[0].glow.lamps = 1;
  const auto single = rig.build({}, 1.0f, 0);
  CHECK(single.ok() && single.value.stream.effects.vertices.size() == 50 && single.value.stream.effects.vertices[0].colour[3] == 31.0f / 128.0f &&
        single.value.stream.effects.vertices[0].colourB[2] == 21.0f / 128.0f);
  const auto checkAngle = [&](float facing, float side, std::uint16_t level, float disc, float star) {
    for (view::ViewFacts* facts : {&rig.previous, &rig.current}) {
      auto& car = facts->cars[0];
      place(car, -facing);
      car.pose.row[2].x = side;
      car.pose.row[0] = {-facing, 0.0f, -side, 0.0f};
      car.glow.level = level;
    }
    const auto angled = rig.build({}, 1.0f, 0);
    CHECK(angled.ok() && angled.value.stream.effects.vertices.size() == 100 && angled.value.stream.effects.vertices[0].colour[3] == star / 128.0f &&
          angled.value.stream.effects.vertices[0].colourB[2] == disc / 128.0f);
  };
  // Facing 0.8 leaves a visible disc while the star falls below one alpha step (7 >> 3).
  checkAngle(0.8f, 0.6f, 255, 76.0f, 0.0f);
  // Four squares give 31 before shifting at this boundary. The scenery lamps' order gives 32.
  checkAngle(0.87855667f, 0.477637f, 254, 96.0f, 3.0f);
  // Nothing: lamps off, a car that faces away, a car not drawn, an unposed camera.
  for (view::ViewFacts* facts : {&rig.previous, &rig.current}) facts->cars[0].glow.lamps = 0;
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[kGlow].empty());
  for (view::ViewFacts* facts : {&rig.previous, &rig.current}) place(facts->cars[0], 1.0f);
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[kGlow].empty());
  for (view::ViewFacts* facts : {&rig.previous, &rig.current}) place(facts->cars[0], -1.0f), facts->cars[0].visible = false;
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[kGlow].empty());
  for (view::ViewFacts* facts : {&rig.previous, &rig.current}) facts->cars[0].visible = true, facts->camera = view::CameraFacts{};
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[kGlow].empty());
}

// The scenery objects' lamps and the night beacon (docs/behaviour/scenery-objects.md 4.3, 4.4): each lamp that shows is one glow drawn three times (50 vertices and 3 x 108 indices) in the lamp-glow pass, before the cars'
// glow; the disc takes the lamp's colour and an alpha of one, the star and the ring the lamp's levels (a facing lamp's scaled by the facing value, and it shows only when the object's z axis faces the camera), the scale
// is `max(sizeMul / w, sizeMin)`; the beacon is two glows (the first scaled by the facing value less its threshold, the second a plain ring at the threshold's size).
void checkSceneryLamps() {
  Rig rig;
  rig.scene.cars.resize(2);
  rig.scene.scenery.types.resize(0x14);
  rig.scene.scenery.types[0].present = true;
  rig.scene.scenery.types[0].parts.resize(1);
  const kamata::core::Vec4 eye = rig.current.camera.pose.row[3], forward = rig.current.camera.pose.row[2];
  constexpr float kFar = 20000.0f;   // so far that `focal / w` is under every size: the scale is the least one
  const auto aim = [&](kamata::core::Mat4& pose, float sign) {
    pose = kamata::core::identity();
    pose.row[2] = {sign * forward.x, sign * forward.y, sign * forward.z, 0.0f};
    pose.row[3] = {eye.x + kFar * forward.x, eye.y + kFar * forward.y, eye.z + kFar * forward.z, 1.0f};
  };
  view::SceneryObjectFacts object;
  object.type = 0;
  object.partCount = 1;
  object.lampCount = 2;
  view::SceneryLampFacts plain;
  plain.colour = {144, 144, 255};
  plain.levelA = 128;
  plain.levelB = 0;
  plain.sizeMin = 3.0f;
  view::SceneryLampFacts facing = plain;
  facing.facing = true;
  facing.levelA = 112;
  facing.levelB = 48;
  facing.colour = {255, 255, 255};
  object.lamps[0] = plain;
  object.lamps[1] = facing;
  const auto setObject = [&](float sign) {
    aim(object.parts[0], sign);
    for (view::ViewFacts* facts : {&rig.previous, &rig.current}) {
      facts->scenery.count = 1;
      facts->scenery.objects[0] = object;
    }
  };
  const std::size_t kGlow = static_cast<std::size_t>(PassKind::LampGlow);
  setObject(-1.0f);   // the object's z axis points at the camera: facing value 1
  const auto made = rig.build({}, 1.0f, 0);
  CHECK(made.ok());
  if (!made.ok()) return;
  const CommandStream& s = made.value.stream;
  CHECK(s.draws[kGlow].size() == 1 && s.effects.vertices.size() == 100 && s.effects.indices.size() == 648 && s.draws[kGlow][0].indexCount == 648 && s.draws[kGlow][0].mesh == kEffectMesh);
  if (s.draws[kGlow].size() != 1 || s.effects.vertices.size() != 100) return;
  const std::vector<SceneVertex>& v = s.effects.vertices;
  // A plain lamp: the star's centre (vertex 0) has the star level 0 and the colour of the disc over 255, the ring's centre (37) the ring level 128 over 128 and the disc alpha is one; the ring's rim (38) is warm.
  CHECK(v[0].colour[3] == 0.0f && v[0].colour[0] == 144.0f / 255.0f && v[0].colour[2] == 1.0f && v[1].colour[0] == 0.0f && v[0].colourB[2] == 1.0f && v[37].colour[3] == 1.0f);
  CHECK(v[38].colour[0] == 144.0f / 255.0f && v[38].colour[2] == 80.0f / 128.0f && v[38].colour[3] == 0.0f && near(v[0].normal[2], 1.3f * 3.0f, 1e-5f));
  // The facing lamp at facing 1: the ring is trunc((1 - 0.5) 112) = 56, the star trunc(1 x 48) = 48 (not shifted: the lamp draw gives the star's level as it is).
  CHECK(v[50].colour[3] == 48.0f / 128.0f && v[50 + 37].colour[3] == 56.0f / 128.0f && v[50].colour[0] == 1.0f);
  // Three calls of the glow: the index list of the lamp repeats twice.
  const std::vector<std::uint32_t>& i = s.effects.indices;
  CHECK(i[0] == 0 && i[108] == 0 && i[216] == 0 && i[107] == i[215] && i[215] == i[323] && i[324] == 50 && i[324 + 108] == 50);
  // A lamp that faces away does not show, a plain one does; the cars' glow comes after the objects' lamps in the pass.
  setObject(1.0f);
  const auto away = rig.build({}, 1.0f, 0);
  CHECK(away.ok() && away.value.stream.draws[kGlow].size() == 1 && away.value.stream.effects.vertices.size() == 50);
  for (view::ViewFacts* facts : {&rig.previous, &rig.current}) {
    view::CarFacts& car = facts->cars[0];
    car.pose = kamata::core::identity();
    car.pose.row[2] = {-forward.x, -forward.y, -forward.z, 0.0f};
    car.pose.row[3] = {eye.x + 200.0f * forward.x, eye.y + 200.0f * forward.y, eye.z + 200.0f * forward.z, 1.0f};
    car.glow = view::GlowFacts{{0.0f, 0.0f, 0.0f}, 0.0f, 255, 1, 1};
  }
  const auto both = rig.build({}, 1.0f, 0);
  CHECK(both.ok() && both.value.stream.draws[kGlow].size() == 2 && both.value.stream.draws[kGlow][0].indexCount == 324 && both.value.stream.draws[kGlow][1].indexCount == 108);
  // Nothing for an object with no lamp showing, nor for an unposed camera.
  for (view::ViewFacts* facts : {&rig.previous, &rig.current}) facts->cars[0].glow.lamps = 0, facts->scenery.objects[0].lampCount = 0;
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[kGlow].empty());
  setObject(-1.0f);
  for (view::ViewFacts* facts : {&rig.previous, &rig.current}) facts->camera = view::CameraFacts{};
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[kGlow].empty());
}

// The beacon: lit, facing the camera at 1, with a threshold of 0.8: the first glow's ring is trunc((1 - 0.8) 128) = 25 and its star trunc(1 x 0x50) = 80 at size 1.5, the second a plain ring of 128 at size 0.8.
void checkBeacon() {
  Rig rig;
  const kamata::core::Vec4 eye = rig.current.camera.pose.row[3], forward = rig.current.camera.pose.row[2];
  const std::size_t kGlow = static_cast<std::size_t>(PassKind::LampGlow);
  const auto lit = [&](bool on, float sign) {
    for (view::ViewFacts* facts : {&rig.previous, &rig.current}) {
      view::SceneryBeaconFacts& beacon = facts->scenery.beacon;
      beacon.lit = on;
      beacon.facing = 0.8f;
      beacon.colour = {255, 255, 255, 128};
      beacon.world = kamata::core::identity();
      beacon.world.row[2] = {sign * forward.x, sign * forward.y, sign * forward.z, 0.0f};
      beacon.world.row[3] = {eye.x + 20000.0f * forward.x, eye.y + 20000.0f * forward.y, eye.z + 20000.0f * forward.z, 1.0f};
    }
  };
  lit(true, -1.0f);
  const auto made = rig.build({}, 1.0f, 0);
  CHECK(made.ok());
  if (!made.ok()) return;
  const CommandStream& s = made.value.stream;
  CHECK(s.draws[kGlow].size() == 1 && s.effects.vertices.size() == 100 && s.effects.indices.size() == 648);
  if (s.effects.vertices.size() != 100) return;
  const std::vector<SceneVertex>& v = s.effects.vertices;
  CHECK(v[0].colour[3] == 80.0f / 128.0f && v[37].colour[3] == 25.0f / 128.0f && v[0].colour[0] == 1.0f && near(v[0].normal[2], 1.3f * 1.5f, 1e-5f));
  CHECK(v[50].colour[3] == 0.0f && v[50 + 37].colour[3] == 1.0f && near(v[50].normal[2], 1.3f * 0.8f, 1e-5f));
  // Facing away, under the threshold or not lit: nothing.
  lit(true, 1.0f);
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[kGlow].empty());
  lit(false, -1.0f);
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[kGlow].empty());
}

// The light trails (docs/behaviour/render-trails.md): a car with one ribbon and a ring whose entries are hand made is one strip of 16 vertices and 14 triangles in the trails' pass; the alpha is 0 at the newest entry
// and rises by 0x40 a step, held under the entry's level; the colours are the bytes over 128; a finished channel, a car whose trails are not drawn and an unposed camera draw nothing; a point of the view comes back to the
// world it was seen from. (A function of its own: see checkSkySink.)
void checkTrails() {
  Rig rig;
  rig.scene.trails.material = MaterialId{4};
  rig.scene.cars.resize(2);
  rig.scene.cars[0].trails.push_back({1, {2.0f, 0.0f, -1.0f}, {2.0f, 0.5f, -1.0f}, {104, 0, 0}, {0, 0, 0}});
  view::TrailFacts& trail = rig.current.cars[0].trail;
  trail.drawn = true;
  trail.newest = 2;
  trail.written = 0xFF;
  const kamata::core::Mat4 identity = kamata::core::identity();
  for (int e = 0; e < view::kTrailEntries; ++e) {
    trail.localToView[static_cast<std::size_t>(e)] = identity;
    trail.localToView[static_cast<std::size_t>(e)].row[3] = {0.0f, 0.0f, 10.0f * static_cast<float>(e + 1), 1.0f};   // the view's z grows with the entry's number
    trail.level[static_cast<std::size_t>(e)] = {static_cast<std::uint8_t>(5 + e), static_cast<std::uint8_t>(30 + e), 0};
  }
  const auto made = rig.build({}, 1.0f, 0);
  CHECK(made.ok());
  if (!made.ok()) return;
  const CommandStream& s = made.value.stream;
  const std::vector<Draw>& draws = s.draws[static_cast<std::size_t>(PassKind::LightTrails)];
  CHECK(draws.size() == 1 && s.effects.vertices.size() == 16 && s.effects.indices.size() == 42 && draws[0].indexCount == 42 && draws[0].mesh == kEffectMesh && draws[0].material == MaterialId{4});
  if (draws.size() != 1 || s.effects.vertices.size() != 16) return;
  // The newest entry is 2: alpha 0 (a step starts at 0); entry 1: min(0x40, level 31) = 31; entry 0: min(31 + 0x40, 30) = 30; entry 7 (wrapping): min(30 + 0x40, 37) = 37 ... the walk is 2, 1, 0, 7, 6, 5, 4, 3.
  const std::vector<SceneVertex>& v = s.effects.vertices;
  CHECK(v[0].colour[3] == 0.0f && v[1].colour[3] == 0.0f && v[2].colour[3] == 31.0f / 128.0f && v[4].colour[3] == 30.0f / 128.0f && v[6].colour[3] == 37.0f / 128.0f);
  CHECK(v[0].colour[0] == 104.0f / 128.0f && v[1].colour[0] == 0.0f);
  // Entry 2 puts the point (2, 0, -1) at the view's (2, 0, 29): with the camera's pose an identity turned and moved to (11, -4, -29) the world place is (13, -4, 0).
  CHECK(near(v[0].position[0], 13.0f, 1e-4f) && near(v[0].position[1], -4.0f, 1e-4f) && near(v[0].position[2], 0.0f, 1e-4f) && near(v[1].position[1], -3.5f, 1e-4f));
  CHECK(s.effects.indices[0] == 0 && s.effects.indices[1] == 1 && s.effects.indices[2] == 2 && s.effects.indices[39] == 13 && s.effects.indices[41] == 15);
  // A ring the car pass has filled up to entry 1 only: the strip ends at the first entry with no matrix (2, 1: four vertices), and with only the newest written there is nothing to draw.
  rig.current.cars[0].trail.written = 0x06;
  const auto partial = rig.build({}, 1.0f, 0);
  CHECK(partial.ok() && partial.value.stream.draws[static_cast<std::size_t>(PassKind::LightTrails)].size() == 1 && partial.value.stream.effects.vertices.size() == 4 && partial.value.stream.effects.indices.size() == 6);
  rig.current.cars[0].trail.written = 0x04;
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[static_cast<std::size_t>(PassKind::LightTrails)].empty());
  rig.current.cars[0].trail.written = 0xFF;
  // A finished channel draws nothing, and neither does a car whose trails are not drawn, nor an unposed camera.
  Rig finished;
  finished.scene.trails.material = MaterialId{4};
  finished.scene.cars.resize(2);
  finished.scene.cars[0].trails = rig.scene.cars[0].trails;
  finished.current.cars[0].trail = trail;
  finished.current.cars[0].trail.finished[1] = 1;
  CHECK(finished.build({}, 1.0f, 0).value.stream.draws[static_cast<std::size_t>(PassKind::LightTrails)].empty());
  rig.current.cars[0].trail.drawn = false;
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[static_cast<std::size_t>(PassKind::LightTrails)].empty());
  rig.current.cars[0].trail.drawn = true;
  rig.current.camera = view::CameraFacts{};
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[static_cast<std::size_t>(PassKind::LightTrails)].empty());
}

// The smoke (docs/behaviour/render-smoke.md): a particle in front of the camera is three quads of the frame's own geometry in the smoke pass, the mask and then the two layers, each at the particle's
// depth facing the camera; one behind the camera and one far outside the picture draw nothing. (A function of its own: see checkSkySink.)
void checkSmoke() {
  Rig rig;
  rig.scene.smoke = {MaterialId{1}, MaterialId{2}, MaterialId{3}};
  view::ParticleFacts& pool = rig.current.particles;
  pool.count = 4;
  pool.particles[0] = {.position = {11.0f, -4.0f, 71.0f, 1.0f}, .size = 64.0f, .colour = {64, 32, 16}, .alpha = 64, .texture = {256, 128, -512, 16}};
  pool.particles[1] = {.position = {11.0f, -4.0f, -40.0f, 1.0f}, .size = 64.0f, .colour = {64, 32, 16}, .alpha = 64, .texture = {}};      // behind the camera at (11, -4, -29)
  pool.particles[2] = {.position = {90000.0f, -4.0f, 71.0f, 1.0f}, .size = 64.0f, .colour = {64, 32, 16}, .alpha = 64, .texture = {}};   // far beyond the chip's coordinates
  pool.particles[3] = {.position = {11.0f, -4.0f, 11.0f, 1.0f}, .size = 64.0f, .colour = {64, 32, 16}, .alpha = 64, .texture = {}};      // 40 units ahead: nearer than the game's limit of 0.1 of the focal length (52)
  const auto made = rig.build({}, 1.0f, 0);
  CHECK(made.ok());
  if (!made.ok()) return;
  const CommandStream& s = made.value.stream;
  const std::vector<Draw>& draws = s.draws[static_cast<std::size_t>(PassKind::Smoke)];
  CHECK(draws.size() == 3 && s.effects.vertices.size() == 12 && s.effects.indices.size() == 18);
  if (draws.size() != 3 || s.effects.vertices.size() != 12) return;
  CHECK(draws[0].material == MaterialId{1} && draws[1].material == MaterialId{2} && draws[2].material == MaterialId{3});
  CHECK(draws[0].mesh == kEffectMesh && draws[0].firstIndex == 0 && draws[1].firstIndex == 6 && draws[2].firstIndex == 12 && draws[2].indexCount == 6 && draws[0].transform == 0);
  // The half width is size / 16 course units and the half height half of that in field lines: size / 32 * focal * tan(vertical / 2) / 112 with the focal length 320 / tan(horizontal / 2)
  // (docs/behaviour/render-smoke.md 1); the centre is the particle's; the corner 3 is the lower right.
  const float halfWidth = 64.0f / 16.0f, halfHeight = 64.0f / 32.0f * (320.0f / std::tan(0.55f)) * std::tan(0.4f) / 112.0f;
  const SceneVertex& corner = s.effects.vertices[3];
  CHECK(near(corner.position[0], 11.0f + halfWidth, 1e-3f) && near(corner.position[1], -4.0f + halfHeight, 1e-3f) && near(corner.position[2], 71.0f, 1e-4f));
  CHECK(near(s.effects.vertices[0].position[0], 11.0f - halfWidth, 1e-3f) && near(s.effects.vertices[0].position[1], -4.0f - halfHeight, 1e-3f));
  // The mask is white at the particle's alpha over its whole picture; the layers are the tint at alpha one, shifted by their texture offsets (1/16 texel of 32).
  CHECK(s.effects.vertices[0].colour[0] == 255.0f / 128.0f && s.effects.vertices[0].colour[3] == 0.5f && s.effects.vertices[0].uv[0] == 0.0f && s.effects.vertices[3].uv[1] == 1.0f);
  const SceneVertex& layerOne = s.effects.vertices[4];
  const SceneVertex& layerTwo = s.effects.vertices[8];
  CHECK(layerOne.colour[0] == 0.5f && layerOne.colour[1] == 0.25f && layerOne.colour[2] == 0.125f && layerOne.colour[3] == 1.0f && layerOne.uv[0] == 0.5f && layerOne.uv[1] == 0.25f);
  CHECK(layerTwo.uv[0] == -1.0f && layerTwo.uv[1] == 16.0f / 512.0f && s.effects.vertices[11].uv[0] == 0.0f && s.effects.vertices[11].uv[1] == 1.0f + 16.0f / 512.0f);
  CHECK(hashCommandStream(s) != hashCommandStream(Rig().build({}, 1.0f, 0).value.stream));
}

// The cinematic's character (`addCharacterDraws`, docs/behaviour/cinematic.md 7.2): the tick's table (or parts to skin) is the stream's own, moved from the tick and does not touch the frame's own geometry (here the smoke's 12 vertices and 18
// indices), its draws are the Character pass over the scene's character mesh; a stream with them hashes differently from one without, and one with an empty tick as one with none; and the refusals (no character geometry in
// the scene, slot ranges beyond the slots or not adding up to the table, a table and parts to skin together (what the parts may name is the skin pass's to refuse), a material the scene lacks, a draw past the mesh's indices).
// (A function of its own: see checkSkySink.)
void checkCharacterDraws() {
  Rig rig;
  rig.scene.smoke = {MaterialId{1}, MaterialId{2}, MaterialId{3}};
  rig.current.particles.count = 1;
  rig.current.particles.particles[0] = {.position = {11.0f, -4.0f, 71.0f, 1.0f}, .size = 64.0f, .colour = {64, 32, 16}, .alpha = 64, .texture = {}};
  rig.previous = rig.current;
  rig.scene.cinematic.character.present = true;
  auto geometry = std::make_shared<SceneCharacterGeometry>();
  geometry->mesh = MeshId{static_cast<std::uint32_t>(rig.scene.meshes.size())};
  geometry->slotCount = 4;
  SceneMesh mesh;
  mesh.vertices.resize(4);
  mesh.indices = {0, 1, 2, 1, 2, 3};
  rig.scene.meshes.push_back(mesh);
  rig.scene.cinematic.character.geometry = geometry;
  CharacterTick character;
  character.table.resize(3);
  character.table[2].world[0] = 7.0f;
  character.written = {{0, 1}, {2, 2}};   // slots 0, then 2 and 3 (three entries)
  character.draws = {{MaterialId{1}, 0, 3}, {MaterialId{2}, 3, 3}};
  const auto build = [&](const CharacterTick* c) {   // (a copy: the frame takes the tick's vectors)
    CharacterTick copy;
    if (c != nullptr) copy = *c;
    return buildFrame({rig.previous, rig.current, 1.0f, 0, rig.layer, c != nullptr ? &copy : nullptr}, {}, rig.settings, rig.scene);
  };

  const auto without = build(nullptr);
  const auto made = build(&character);
  CHECK(without.ok() && made.ok());
  if (!without.ok() || !made.ok()) return;
  const CommandStream& s = made.value.stream;
  const std::vector<Draw>& draws = s.draws[static_cast<std::size_t>(PassKind::Character)];
  CHECK(s.effects.vertices.size() == 12 && s.effects.indices.size() == 18);   // the frame's own geometry is the smoke's alone
  CHECK(s.character.table.size() == 3 && s.character.table[2].world[0] == 7.0f && s.character.written.size() == 2 && s.character.written[1].first == 2 && s.character.written[1].count == 2 && s.character.skinParts.empty());
  CHECK(draws.size() == 2 && draws[0].mesh == geometry->mesh && draws[0].firstIndex == 0 && draws[0].indexCount == 3 && draws[0].material == MaterialId{1});
  CHECK(draws.size() == 2 && draws[1].mesh == geometry->mesh && draws[1].firstIndex == 3 && draws[1].indexCount == 3 && draws[1].material == MaterialId{2});
  CHECK(hashCommandStream(s) != hashCommandStream(without.value.stream));
  CharacterTick other = character;
  other.draws[1].material = MaterialId{0};
  CHECK(hashCommandStream(build(&other).value.stream) != hashCommandStream(s));
  other = character;
  other.table[1].colour[2] = 0.5f;   // a value of the table is hashed
  CHECK(hashCommandStream(build(&other).value.stream) != hashCommandStream(s));

  const CharacterTick none;   // an empty tick adds nothing
  const auto emptied = build(&none);
  CHECK(emptied.ok() && emptied.value.stream.character.table.empty() && emptied.value.stream.draws[static_cast<std::size_t>(PassKind::Character)].empty() && hashCommandStream(emptied.value.stream) == hashCommandStream(without.value.stream));

  CharacterTick jobs;   // parts to skin on the GPU and the matrices they read (what they may name is the skin pass's to check)
  jobs.skinParts.resize(2);
  jobs.skinParts[1].part = 1;
  jobs.skinParts[1].colour = true;
  jobs.matrices.skin.resize(kCharacterBones);
  jobs.draws = character.draws;
  const auto skinned = build(&jobs);
  CHECK(skinned.ok() && skinned.value.stream.character.skinParts.size() == 2 && skinned.value.stream.character.matrices.skin.size() == kCharacterBones && hashCommandStream(skinned.value.stream) != hashCommandStream(s));
  CharacterTick moved = character;   // the stream takes the tick's table and parts (moved: the tick is the caller's to refill)
  const auto taken = buildFrame({rig.previous, rig.current, 1.0f, 0, rig.layer, &moved}, {}, rig.settings, rig.scene);
  CHECK(taken.ok() && moved.table.empty() && taken.value.stream.character.table.size() == 3);

  CharacterTick bad = character;
  bad.written[1].count = 3;   // slots 2 to 5: the scene has four
  bad.table.resize(4);
  CHECK(!build(&bad).ok());
  bad = character;
  bad.table.pop_back();   // the ranges say three entries
  CHECK(!build(&bad).ok());
  bad = character;
  bad.skinParts = jobs.skinParts;   // a table and parts to skin together
  CHECK(!build(&bad).ok());
  bad = character;
  bad.draws[0].material = MaterialId{99};
  CHECK(!build(&bad).ok());
  bad = character;
  bad.draws[1].indexCount = 4;   // three indices from the third: one more than the mesh has
  CHECK(!build(&bad).ok());
  rig.scene.cinematic.character.geometry = nullptr;
  CHECK(!build(&character).ok());
  rig.scene.cinematic.character.geometry = geometry;
  rig.scene.cinematic.character.present = false;
  CHECK(!build(&character).ok());
}

// The wheels' side flag (`CarFacts::wheelFacingTest`, the game's `0x227298` fourth argument; docs/formats/CAR_PAINT.md 6): a level-0 car whose wheels carry a hub face each. The car's axle lies along the line of sight, so
// the wheels of one side show their hub face and those of the other the wheel part. Flag 0 (the menus' selected list car, garage, engine page): four wheel parts and no hub face, drawn or mirrored. Flag 1: each wheel
// is a wheel part or a hub face by its facing; its reflection (the list's other cars) takes the same part as the car itself, because the mirror's flipped winding is met by the test turned round
// (`showsHubFace`'s `turnedRound`, the game's gp word at -0x5898): the bare tread must not stand in for the wheel that faces the eye (playtest 6).
void checkWheelSideFlag() {
  Rig rig;
  rig.scene.menus.floor.present = true;
  rig.scene.menus.floor.material = MaterialId{2};
  rig.scene.wheelFacing.points[0] = {{{-1.6f, -4.8f, 0.0f}, {-1.6f, 2.4f, -4.1568f}, {-1.6f, 2.4f, 4.1568f}}};
  rig.scene.wheelFacing.points[1] = {{{1.6f, -4.8f, 0.0f}, {1.6f, 2.4f, -4.1568f}, {1.6f, 2.4f, 4.1568f}}};
  constexpr std::uint32_t kWheelBase = 70, kHubBase = 80;   // the draws' index counts name the part: 70 + wheel, 80 + wheel
  std::uint32_t mesh = 100;
  std::vector<SceneCarPart>& parts = rig.scene.cars[1].levels[0];
  parts.clear();
  for (std::uint8_t w = 0; w < 4; ++w) {
    for (const bool hub : {false, true}) {
      MeshDraws d;
      d.mesh = MeshId{mesh++};
      d.items = {{0, (hub ? kHubBase : kWheelBase) + w, MaterialId{0}}};
      parts.push_back({CarFrame::SpinningWheel, w, d, hub ? SceneCarPartKind::HubFace : SceneCarPartKind::Wheel, SceneCarPartPass::Bodies, {}});
    }
  }
  for (view::ViewFacts* facts : {&rig.previous, &rig.current}) {
    view::CarFacts& car = facts->cars[1];
    car.pose = kamata::core::rotationY(1.5707964f);
    car.pose.row[3] = {10.0f, 0.0f, 20.0f, 1.0f};
    for (view::WheelFacts& wheel : car.wheels) wheel.yaw = 0.0f;
  }
  const auto partsOf = [&](bool flag, bool withMirror) {
    for (view::ViewFacts* facts : {&rig.previous, &rig.current}) facts->cars[1].wheelFacingTest = flag;
    MenuFloorFrame floor;
    if (withMirror) floor.mirrored.push_back({1, rig.current.light});
    const auto made = buildFrame({rig.previous, rig.current, 1.0f, 0, rig.layer, nullptr, nullptr, &floor}, {}, rig.settings, rig.scene);
    CHECK(made.ok());
    std::array<int, 8> drawn{};   // 0 to 3 the wheel parts of wheels 0 to 3, 4 to 7 their hub faces
    if (!made.ok()) return drawn;
    for (const Draw& draw : made.value.stream.draws[kCars]) {
      for (const std::uint32_t base : {kWheelBase, kHubBase}) {
        if (draw.indexCount >= base && draw.indexCount < base + 4) ++drawn[(base == kHubBase ? 4 : 0) + draw.indexCount - base];
      }
    }
    return drawn;
  };
  const auto mirroredOnly = [&](bool flag) {   // the reflection's draws: the stream with the mirror less the one without
    std::array<int, 8> both = partsOf(flag, true);
    const std::array<int, 8> plain = partsOf(flag, false);
    for (std::size_t i = 0; i < 8; ++i) both[i] -= plain[i];
    return both;
  };
  const std::array<int, 8> allWheels = {1, 1, 1, 1, 0, 0, 0, 0};
  CHECK(partsOf(false, false) == allWheels && mirroredOnly(false) == allWheels);   // flag 0: the whole wheel part, drawn or mirrored
  const std::array<int, 8> facing = partsOf(true, false);
  int hubs = 0;
  for (int w = 0; w < 4; ++w) {
    CHECK(facing[w] + facing[4 + w] == 1);   // a wheel is one part or the other
    hubs += facing[4 + w];
  }
  CHECK(hubs == 2);   // the axle along the line of sight: the wheels of one side face away and show the hub face (flag 1 still draws one)
  CHECK(mirroredOnly(true) == facing);   // the reflection takes the car's own parts; without the turned-round test it would take the others
}

// The menus' floor and reflections (K8 R1 part 2, `addMenuFloorDraws`, `addMirroredCarDraws`; K10 car selection): each tile and each platform of the frame is a draw of the scene's static mesh in the MenuFloor pass, at a transform of its
// own (the tile's fade step the draw's tint alpha), and the stream's own geometry is not touched; a mirrored car draws its parts again in the cars' passes, each at the car's world matrix turned by `y' = -y - 1`, with no shadow; a frame with no floor given, and a
// scene without a floor, build and hash exactly as before; and the refusals. (A function of its own: see checkSkySink.)
void checkMenuFloorDraws() {
  Rig rig;
  rig.scene.smoke = {MaterialId{1}, MaterialId{2}, MaterialId{3}};
  rig.current.particles.count = 1;
  rig.current.particles.particles[0] = {.position = {11.0f, -4.0f, 71.0f, 1.0f}, .size = 64.0f, .colour = {64, 32, 16}, .alpha = 64, .texture = {}};
  rig.previous = rig.current;
  const auto build = [&](const MenuFloorFrame* floor) { return buildFrame({rig.previous, rig.current, 1.0f, 0, rig.layer, nullptr, nullptr, floor}, {}, rig.settings, rig.scene); };
  const auto before = build(nullptr);
  CHECK(before.ok());
  if (!before.ok()) return;

  // A scene with a floor but a frame that gives none is the stream it was; the scene's own hash moves only when the floor is present.
  const std::uint64_t sceneHash = hashScene(rig.scene);
  rig.scene.menus.floor.present = true;
  rig.scene.menus.floor.material = MaterialId{2};
  CHECK(hashScene(rig.scene) != sceneHash);
  const auto noFloor = build(nullptr);
  CHECK(noFloor.ok() && hashCommandStream(noFloor.value.stream) == hashCommandStream(before.value.stream));
  CHECK(noFloor.value.stream.draws[static_cast<std::size_t>(PassKind::MenuFloor)].empty());
  MenuFloorFrame empty;
  const auto emptyFloor = build(&empty);
  CHECK(emptyFloor.ok() && hashCommandStream(emptyFloor.value.stream) == hashCommandStream(before.value.stream));

  // The tiles: refused for a scene with no tile mesh; with one, a draw of the mesh for each tile, at the tile's translation along z, the step in the tint's alpha; the stream's own geometry is the smoke's alone.
  MenuFloorFrame floor;
  floor.tiles = {{-1500.0f, 0x10}, {-1000.0f, 0}};
  CHECK(!build(&floor).ok());
  rig.scene.menus.floor.tile = MeshId{7};
  rig.scene.menus.floor.tileIndexCount = 96;
  const auto made = build(&floor);
  CHECK(made.ok());
  if (!made.ok()) return;
  const CommandStream& s = made.value.stream;
  const std::vector<Draw>& draws = s.draws[static_cast<std::size_t>(PassKind::MenuFloor)];
  CHECK(s.effects.vertices.size() == 12 && s.effects.indices.size() == 18);
  CHECK(draws.size() == 2 && draws[0].mesh == MeshId{7} && draws[0].firstIndex == 0 && draws[0].indexCount == 96 && draws[0].material == MaterialId{2} && draws[1].mesh == MeshId{7} && draws[1].material == MaterialId{2});
  CHECK(draws[0].tint.w == 16.0f && draws[1].tint.w == 0.0f && draws[0].tint.x == 1.0f && draws[0].transform != draws[1].transform && draws[0].transform >= before.value.stream.transforms.size());
  if (draws.size() == 2) {
    const Mat4& first = s.transforms[draws[0].transform].world;
    CHECK(first.row[3].z == -1500.0f && first.row[3].x == 0.0f && first.row[0].x == 1.0f && first.row[2].z == 1.0f && std::memcmp(&s.transforms[draws[0].transform].world, &s.transforms[draws[0].transform].previousWorld, sizeof(Mat4)) == 0);
    CHECK(s.transforms[draws[1].transform].world.row[3].z == -1000.0f);
  }
  CHECK(hashCommandStream(s) != hashCommandStream(before.value.stream));

  // The platform glow: refused for a scene with no platform picture and grid; with them, its draw comes first in the pass, in its material, at the transform that scales the grid by the quad's side and puts it at its place.
  MenuFloorFrame glow = floor;
  glow.platforms = {{0.0f, -1600.0f, 100.0f}};
  CHECK(!build(&glow).ok());
  rig.scene.menus.floor.hasPlatform = true;
  rig.scene.menus.floor.platform = MaterialId{1};
  CHECK(!build(&glow).ok());
  rig.scene.menus.floor.platformGrid = MeshId{8};
  rig.scene.menus.floor.platformIndexCount = 384;
  const auto glowing = build(&glow);
  CHECK(glowing.ok());
  if (glowing.ok()) {
    const std::vector<Draw>& all = glowing.value.stream.draws[static_cast<std::size_t>(PassKind::MenuFloor)];
    CHECK(all.size() == 3 && all[0].mesh == MeshId{8} && all[0].material == MaterialId{1} && all[0].indexCount == 384 && all[1].material == MaterialId{2} && all[1].indexCount == 96);
    if (all.size() == 3) {
      const Mat4& world = glowing.value.stream.transforms[all[0].transform].world;
      CHECK(world.row[0].x == 100.0f && world.row[1].y == 1.0f && world.row[2].z == 100.0f && world.row[3].x == 0.0f && world.row[3].z == -1600.0f && world.row[3].w == 1.0f);
    }
  }
  rig.scene.menus.floor.hasPlatform = false;

  // The mirrored car: slot 1's parts again (levels as the car's own: the shell and the rest), the world matrix turned by the mirror, the shadow not repeated.
  MenuFloorFrame mirrored = floor;
  mirrored.mirrored.push_back({1, rig.current.light});
  const auto reflected = build(&mirrored);
  CHECK(reflected.ok());
  if (!reflected.ok()) return;
  const CommandStream& r = reflected.value.stream;
  const std::size_t carDraws = s.draws[kCars].size();
  CHECK(carDraws > 0 && r.draws[kCars].size() > carDraws && r.draws[kShadows].size() == s.draws[kShadows].size());
  // The shell of slot 1 stands at its pose; its mirrored draw's transform is that pose turned by the mirror (a transform the unmirrored stream does not have).
  const Mat4 mirror = {{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 1.0f}}};
  const Mat4 expected = detail::concat(rig.current.cars[1].pose, mirror);
  const auto equalMatrices = [](const Mat4& a, const Mat4& b) {
    for (int row = 0; row < 4; ++row) {
      if (!near(a.row[row].x, b.row[row].x) || !near(a.row[row].y, b.row[row].y) || !near(a.row[row].z, b.row[row].z) || !near(a.row[row].w, b.row[row].w)) return false;
    }
    return true;
  };
  bool hasMirroredShell = false, hadItBefore = false;
  for (std::size_t i = 0; i < r.transforms.size(); ++i) {
    if (!equalMatrices(r.transforms[i].world, expected)) continue;
    (i < s.transforms.size() ? hadItBefore : hasMirroredShell) = true;
  }
  CHECK(hasMirroredShell && !hadItBefore);
  CHECK(hashCommandStream(r) != hashCommandStream(s));
  // A mirrored car that is not drawn in the frame's facts draws nothing.
  rig.current.cars[1].visible = false;
  rig.previous = rig.current;
  const auto hidden = build(&mirrored);
  const auto hiddenPlain = build(&floor);
  CHECK(hidden.ok() && hiddenPlain.ok() && hidden.value.stream.draws[kCars].size() == hiddenPlain.value.stream.draws[kCars].size());

  // The refusals: a floor for a scene with none, more tiles or platforms than a frame has room for.
  MenuFloorFrame bad = floor;
  bad.tiles.resize(kMaxMenuFloorTiles + 1);
  CHECK(!build(&bad).ok());
  bad = floor;
  rig.scene.menus.floor.hasPlatform = true;
  bad.platforms.resize(kMaxMenuFloorPlatforms + 1);
  CHECK(!build(&bad).ok());
  rig.scene.menus.floor.hasPlatform = false;
  rig.scene.menus.floor.present = false;
  CHECK(!build(&floor).ok());
}

// The scene's platform glow (`addMenuFloor`): with a picture in the assets a menu scene holds it as its last texture and a nearest, clamped, source-over, depth-written material for it, and the scene's hash moves with it; with none
// (or without the menu floor) it holds neither. (A function of its own: see checkSkySink.)
void checkMenuPlatformScene() {
  assets::RenderAssets none;
  none.smoke.mask = none.smoke.layerOne = none.smoke.layerTwo = assets::RenderTexture{1, 1, {{0u}}};
  none.reflection.sky = none.smoke.mask;
  none.reflection.strips.fill(none.smoke.mask);
  const auto plain = prepareScene(none, MipRule::Lifted, true);
  CHECK(plain.ok() && plain.value.menus.floor.present && !plain.value.menus.floor.hasPlatform);
  assets::RenderAssets with = none;
  with.menuPlatform = assets::RenderTexture{2, 2, {{1u, 2u, 3u, 4u}}};
  const auto glow = prepareScene(with, MipRule::Lifted, true);
  CHECK(glow.ok() && glow.value.menus.floor.hasPlatform);
  if (!plain.ok() || !glow.ok() || !glow.value.menus.floor.hasPlatform) return;
  const Scene& scene = glow.value;
  CHECK(scene.textures.size() == plain.value.textures.size() + 1 && scene.textures.back().levels.size() == 1 && scene.textures.back().levels[0].width == 2);
  const Material& m = scene.materials[static_cast<std::size_t>(scene.menus.floor.platform)];
  CHECK(m.texture == TextureId{static_cast<std::uint32_t>(scene.textures.size() - 1)} && m.magnify == Filter::Nearest && m.wrapU == Wrap::Clamp && m.state.shade.textureAlpha);
  CHECK(hashScene(scene) != hashScene(plain.value));
  CHECK(!prepareScene(with, MipRule::Lifted, false).value.menus.floor.hasPlatform);   // no menu floor asked: no platform either
  // The static meshes (K10 car selection): the tile's and the grid's vertices as the scene's (a fading corner's flag and alpha byte in `colourB`), their index counts kept in the floor, the grid only with the picture.
  with.menuFloorTile.vertices.resize(3);
  with.menuFloorTile.vertices[0] = {{1.0f, 2.0f, 3.0f}, {0.5f, 0.25f, 0.125f, 1.0f}, {}, true, 128.0f};
  with.menuFloorTile.indices = {0, 1, 2};
  with.menuPlatformGrid.vertices.resize(4);
  with.menuPlatformGrid.vertices[3].uv[1] = 0.5f;
  with.menuPlatformGrid.indices = {0, 1, 2, 1, 2, 3};
  const auto meshes = prepareScene(with, MipRule::Lifted, true);
  CHECK(meshes.ok() && meshes.value.menus.floor.tileIndexCount == 3 && meshes.value.menus.floor.platformIndexCount == 6);
  if (!meshes.ok() || meshes.value.menus.floor.tileIndexCount != 3) return;
  const SceneMesh& tile = meshes.value.meshes[static_cast<std::size_t>(meshes.value.menus.floor.tile)];
  CHECK(tile.vertices.size() == 3 && tile.indices.size() == 3 && tile.vertices[0].position[2] == 3.0f && tile.vertices[0].colour[0] == 0.5f && tile.vertices[0].colourB[0] == 1.0f && tile.vertices[0].colourB[1] == 128.0f && tile.vertices[1].colourB[0] == 0.0f);
  CHECK(meshes.value.meshes[static_cast<std::size_t>(meshes.value.menus.floor.platformGrid)].vertices[3].uv[1] == 0.5f && hashScene(meshes.value) != hashScene(glow.value));
  with.menuPlatform = {};
  const auto noGlow = prepareScene(with, MipRule::Lifted, true);
  CHECK(noGlow.ok() && noGlow.value.menus.floor.tileIndexCount == 3 && !noGlow.value.menus.floor.hasPlatform && noGlow.value.menus.floor.platformIndexCount == 0);
}

// The opening cinematic's particles are sparks of the scene (the sparks pass: depth tested against the cars): a particle is a spark's three lines (head the far end, tail the position, middle the near point; its alpha the life), one draw
// of the pass with the sparks' material; a particle behind the camera, and a frame with none, draw nothing.
void checkCinematicSparks() {
  Rig rig;
  rig.scene.sparks.material = MaterialId{3};
  rig.scene.effects = {.launch = {.sidewaysDivisor = 65535.0f, .verticalDivisor = 131070.0f, .verticalOffset = 0.3f}, .gravity = 0.09f, .velocityFloor = -1.3f, .referenceFocal = 530.0f};
  view::CinematicParticle particle;
  particle.head = {11.0f, -4.0f, 71.0f};
  particle.middle = {11.0f, -4.0f, 61.0f};
  particle.tail = {11.0f, -4.0f, 51.0f};
  particle.alpha = 100;
  std::vector<view::CinematicParticle> particles{particle};
  const auto build = [&]() { return buildFrame({rig.previous, rig.current, 1.0f, 0, rig.layer, nullptr, nullptr, nullptr, nullptr, &particles}, {}, rig.settings, rig.scene); };
  const auto made = build();
  CHECK(made.ok());
  if (!made.ok()) return;
  const CommandStream& s = made.value.stream;
  const std::vector<Draw>& draws = s.draws[static_cast<std::size_t>(PassKind::Sparks)];
  CHECK(draws.size() == 1 && draws[0].mesh == kEffectMesh && draws[0].material == MaterialId{3} && draws[0].firstIndex == 0 && draws[0].indexCount == 18);
  CHECK(s.effects.vertices.size() == 12 && s.effects.indices.size() == 18 && s.layer.triangles.empty());
  if (s.effects.vertices.size() != 12) return;
  const SceneVertex* v = s.effects.vertices.data();
  CHECK(v[0].colour[0] == 98.0f / 128.0f && v[0].colour[1] == static_cast<float>(100 >> 2) / 128.0f && v[2].colour[0] == 16.0f / 128.0f);   // the body's edge, the dark end
  CHECK(v[10].colour[0] == 1.0f && v[10].colour[1] == 100.0f / 128.0f && v[10].colour[3] == 0.0f);                                          // the middle's end of the third line: (128, alpha, 0, 0)
  CHECK(v[8].position[2] > 50.0f && v[8].position[2] < 72.0f);                                                                              // drawn where the particle is in the world, through the scene's camera
  particles[0].head = particles[0].middle = particles[0].tail = {11.0f, -4.0f, -400.0f};
  CHECK(build().value.stream.draws[static_cast<std::size_t>(PassKind::Sparks)].empty());
  particles.clear();
  CHECK(build().value.stream.draws[static_cast<std::size_t>(PassKind::Sparks)].empty());
}

// The sparks (docs/behaviour/render-sparks.md 4): a burst of age 0 is its 72 sparks, each three lines of four vertices (quads of the frame's own geometry), all in one draw of the sparks pass with the sparks' material;
// the first line of a spark runs from its far end, lowered by a field line, in the body colour to its position, lowered by half of one, in the dark one; a burst at its last frame, an unposed camera and a spark
// behind the camera draw nothing. (A function of its own: see checkSkySink.)
void checkSparks() {
  Rig rig;
  rig.scene.sparks.material = MaterialId{3};
  rig.scene.effects = {.launch = {.sidewaysDivisor = 65535.0f, .verticalDivisor = 131070.0f, .verticalOffset = 0.3f}, .gravity = 0.09f, .velocityFloor = -1.3f, .referenceFocal = 530.0f};
  view::SparkBurstFact burst = {.age = 0, .origin = {11.0f, -4.0f, 71.0f, 1.0f}, .direction = {0.0f, 0.0f, 1.0f, 0.0f}, .libraryRandomBefore = 99};
  rig.current.sparks.count = 1;
  rig.current.sparks.bursts[0] = burst;
  const auto made = rig.build({}, 1.0f, 0);
  CHECK(made.ok());
  if (!made.ok()) return;
  const CommandStream& s = made.value.stream;
  const std::vector<Draw>& draws = s.draws[static_cast<std::size_t>(PassKind::Sparks)];
  CHECK(draws.size() == 1 && draws[0].mesh == kEffectMesh && draws[0].material == MaterialId{3} && draws[0].transform == 0 && draws[0].firstIndex == 0);
  CHECK(s.effects.vertices.size() == 72 * 12 && s.effects.indices.size() == 72 * 18 && draws[0].indexCount == 72 * 18);
  if (draws.size() != 1 || s.effects.vertices.size() != 72 * 12) return;
  // The first spark's life byte b is the one the launch kernel gives; the camera looks along z, the sparks are about 100 units off: past six focal lengths over the reference's, so the alpha is shifted by 3 on the body.
  kamata::core::LibraryRandomStream random{99};
  const kamata::core::Vec4 start = view::sparkStart(burst.origin, random);
  const view::Spark first = view::launchSpark(start, burst.direction, rig.scene.effects.launch, random).spark;
  const int b = first.life;
  const SceneVertex* v = s.effects.vertices.data();
  CHECK(v[0].colour[0] == 98.0f / 128.0f && v[0].colour[1] == static_cast<float>(b >> 2) / 128.0f && v[0].colour[2] == 0.0f && v[0].colour[3] == static_cast<float>(b >> 3) / 128.0f);
  CHECK(v[2].colour[0] == 16.0f / 128.0f && v[2].colour[3] == 0.0f);                       // the dark end
  CHECK(v[8].colour[0] == 1.0f && v[8].colour[1] == 1.0f && v[8].colour[2] == 98.0f / 128.0f && v[8].colour[3] == static_cast<float>(b >> 2) / 128.0f);   // the head: (128, 128, 98), the alpha b >> 2
  CHECK(v[10].colour[0] == 1.0f && v[10].colour[1] == static_cast<float>(b) / 128.0f && v[10].colour[3] == 0.0f);   // the near end's tail
  // A line is one field line wide (D469): the two vertices of an end are `tanDown / 112` of the depth apart (2 * height / 448 pixels of the render), and a pixel at least.
  const auto widthAt = [&](std::uint32_t height) {
    Rig sized;
    sized.scene = rig.scene;
    sized.current = rig.current;
    sized.settings.renderHeight = height;
    const auto drawn = sized.build({}, 1.0f, 0);
    const SceneVertex* w = drawn.value.stream.effects.vertices.data();
    return std::sqrt((w[0].position[0] - w[1].position[0]) * (w[0].position[0] - w[1].position[0]) + (w[0].position[1] - w[1].position[1]) * (w[0].position[1] - w[1].position[1]) + (w[0].position[2] - w[1].position[2]) * (w[0].position[2] - w[1].position[2]));
  };
  const float depth = first.pathFar.z - rig.current.camera.pose.row[3].z;
  const float tanDown = std::tan(0.4f);
  CHECK(near(widthAt(720), depth * tanDown / 112.0f, depth * tanDown / 112.0f * 0.02f));                                        // 3.2 pixels at 720 rows
  CHECK(near(widthAt(448), depth * tanDown / 112.0f, depth * tanDown / 112.0f * 0.02f));                                        // 2 pixels at the picture's own height
  CHECK(near(widthAt(100), depth * tanDown / 50.0f, depth * tanDown / 50.0f * 0.02f));                                          // under a pixel as a field line: one pixel (tanDown over half the height)
  // Nothing at the burst's last frame, with no burst, with an unposed camera.
  rig.current.sparks.bursts[0].age = 59;
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[static_cast<std::size_t>(PassKind::Sparks)].empty());
  rig.current.sparks.bursts[0] = burst;
  rig.current.sparks.count = 0;
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[static_cast<std::size_t>(PassKind::Sparks)].empty());
  rig.current.sparks.count = 1;
  rig.current.camera.verticalFieldOfView = 0.0f;
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[static_cast<std::size_t>(PassKind::Sparks)].empty());
  // A burst behind the camera (the eye is at z -29, looking along +z): every spark is behind it.
  rig.current.camera.verticalFieldOfView = 0.8f;
  rig.current.sparks.bursts[0].origin = {11.0f, -4.0f, -400.0f, 1.0f};
  rig.current.sparks.bursts[0].direction = {0.0f, 0.0f, -1.0f, 0.0f};
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[static_cast<std::size_t>(PassKind::Sparks)].empty());
}

// The sparks' tests against the picture (docs/behaviour/render-sparks.md 4.2): a spark whose far end or position is nearer than 340 over the focal length is not drawn; a burst wholly off the picture is not
// drawn; a spark whose far end is nearer than six focal lengths over 530 is not dimmed (its body alpha is b >> 1 and its head's b), the others are (b >> 3 and b >> 2). The camera looks along z from z -29.
void checkSparkLimits() {
  Rig rig;
  rig.scene.sparks.material = MaterialId{3};
  rig.scene.effects = {.launch = {.sidewaysDivisor = 65535.0f, .verticalDivisor = 131070.0f, .verticalOffset = 0.3f}, .gravity = 0.09f, .velocityFloor = -1.3f, .referenceFocal = 530.0f};
  const float eyeZ = rig.current.camera.pose.row[3].z;
  const float focal = 320.0f / std::tan(0.55f);
  const float nearLimit = 340.0f / focal, dimDepth = 6.0f * focal / 530.0f;
  rig.current.sparks.count = 1;
  // About a unit and a half from the eye: the scatter puts some sparks nearer than the limit (not drawn), some beyond it, and some beyond the dimming depth.
  rig.current.sparks.bursts[0] = {.age = 0, .origin = {11.0f, -4.0f, eyeZ + 3.0f, 1.0f}, .direction = {0.0f, 0.0f, 1.0f, 0.0f}, .libraryRandomBefore = 7};
  const auto made = rig.build({}, 1.0f, 0);
  CHECK(made.ok());
  if (!made.ok()) return;
  const CommandStream& s = made.value.stream;
  const std::size_t sparks = s.effects.vertices.size() / 12;
  CHECK(sparks > 0 && sparks < 72);   // some are culled
  int undimmed = 0, dimmed = 0;
  for (std::size_t k = 0; k < sparks; ++k) {
    const SceneVertex* v = &s.effects.vertices[12 * k];
    const float depth = v[8].position[2] - eyeZ;   // the head's far end (the camera's axes are the world's)
    CHECK(depth >= nearLimit - 1e-3f);
    if (std::fabs(depth - dimDepth) < 0.2f) continue;
    const int b = static_cast<int>(v[10].colour[1] * 128.0f + 0.5f);   // the tail's green is the life byte
    const bool far = depth > dimDepth;
    CHECK(static_cast<int>(v[8].colour[3] * 128.0f + 0.5f) == (far ? b >> 2 : b) && static_cast<int>(v[0].colour[3] * 128.0f + 0.5f) == (far ? b >> 3 : b >> 1));
    (far ? dimmed : undimmed) += 1;
  }
  CHECK(undimmed > 0 && dimmed > 0);
  // A burst far to the side of the picture: no end of any spark is inside it.
  rig.current.sparks.bursts[0].origin = {11.0f + 5000.0f, -4.0f, eyeZ + 100.0f, 1.0f};
  CHECK(rig.build({}, 1.0f, 0).value.stream.draws[static_cast<std::size_t>(PassKind::Sparks)].empty());
}

// The views of a picture (K6 H1a): a viewport is whole pixels, two halves share their edge for any height, and a view is built for its own size.
void checkViewRects() {
  const view::ViewportFacts top{0.0f, 0.0f, 1.0f, 0.5f}, bottom{0.0f, 0.5f, 1.0f, 0.5f}, whole{};
  CHECK((pixelRectOf(whole, 1280, 720) == PictureRect{0, 0, 1280, 720}));
  CHECK((pixelRectOf(top, 1280, 720) == PictureRect{0, 0, 1280, 360} && pixelRectOf(bottom, 1280, 720) == PictureRect{0, 360, 1280, 360}));
  for (const std::uint32_t height : {448u, 449u, 721u, 1u, 2u, 3u}) {   // no row is left over or drawn twice
    const PictureRect a = pixelRectOf(top, 640, height), b = pixelRectOf(bottom, 640, height);
    CHECK(a.y == 0 && a.y + a.height == b.y && b.y + b.height == height);
  }
  Rig rig;   // (unjittered: the jitter is a fraction of the picture's own size) a view is built for its own size: the stream carries it, and the projection takes its aspect from it (a half of 1280 x 720 is 1280 x 360)
  rig.settings.temporal = false;
  const auto full = rig.build({}, 1.0f, 0);
  rig.settings.renderWidth = 1280;
  rig.settings.renderHeight = 360;
  const auto half = rig.build({}, 1.0f, 0);
  CHECK(full.ok() && half.ok() && half.value.stream.frame.renderHeight == 360 && half.value.stream.frame.renderWidth == 1280);
  CHECK(!(std::memcmp(&full.value.stream.frame.viewProjection, &half.value.stream.frame.viewProjection, sizeof(Mat4)) == 0));   // 1280 x 360 against the whole picture's reference is another shape
  // ... unless the view says it is a half: then its reference is a half of the picture and a half of 1280 x 720 projects as the whole of it does
  rig.previous.viewport = rig.current.viewport = {0.0f, 0.0f, 1.0f, 0.5f};
  const auto asHalf = rig.build({}, 1.0f, 0);
  CHECK(asHalf.ok() && std::memcmp(&asHalf.value.stream.frame.viewProjection, &full.value.stream.frame.viewProjection, sizeof(Mat4)) == 0);
}

// A frame built into the storage of an earlier stream (`FrameInputs::spare`, K10 car selection): the same stream as a fresh one (the hash, and every vector's size), whatever the spare held, with the spare's capacity and nothing of its contents.
void checkSpareStorage() {
  Rig rig;
  const auto fresh = rig.build({}, 1.0f, 0);
  CHECK(fresh.ok());
  if (!fresh.ok()) return;
  CommandStream spare;   // full of what no frame has: every vector the builder fills holds elements
  spare.transforms.assign(300, ObjectTransform{});
  spare.constants.assign(300, LitConstants{});
  spare.effects.vertices.assign(5000, SceneVertex{});
  spare.effects.indices.assign(7000, 9u);
  for (std::vector<Draw>& pass : spare.draws) pass.assign(40, Draw{});
  spare.layer.quads.assign(50, Quad2d{});
  spare.layer.triangles.assign(50, Triangle2d{});
  spare.preGradeLayer.quads.assign(50, Quad2d{});
  spare.rayTracing.instances.assign(50, RtInstance{});
  spare.rayTracing.lights.assign(5, RtLight{});
  spare.rayTracing.animatedMaterials.assign(5, std::pair<std::uint32_t, std::uint32_t>{1u, 2u});
  const auto reused = buildFrame({rig.previous, rig.current, 1.0f, 0, rig.layer, nullptr, nullptr, nullptr, nullptr, nullptr, {}, nullptr, &spare}, {}, rig.settings, rig.scene);
  CHECK(reused.ok());
  if (!reused.ok()) return;
  const CommandStream& s = reused.value.stream;
  CHECK(hashCommandStream(s) == hashCommandStream(fresh.value.stream));
  CHECK(s.transforms.size() == fresh.value.stream.transforms.size() && s.constants.size() == fresh.value.stream.constants.size() && s.effects.vertices.size() == fresh.value.stream.effects.vertices.size() && s.effects.indices.size() == fresh.value.stream.effects.indices.size());
  CHECK(s.transforms.capacity() >= 300 && s.constants.capacity() >= 300 && s.effects.vertices.capacity() >= 5000 && s.effects.indices.capacity() >= 7000 && s.layer.quads.capacity() >= 50 && s.rayTracing.instances.capacity() >= 50);   // the capacity is the spare's
  for (std::size_t pass = 0; pass < s.draws.size(); ++pass) CHECK(s.draws[pass].size() == fresh.value.stream.draws[pass].size() && s.draws[pass].capacity() >= 40);
  CHECK(!s.rayTracing.on && s.rayTracing.instances.empty() && s.rayTracing.lights.empty() && s.rayTracing.animatedMaterials.empty() && s.preGradeLayer.quads.empty());
  CHECK(spare.transforms.empty() && spare.effects.vertices.empty() && spare.layer.quads.empty());   // what the frame was built into is left empty
  // A second frame into the first's storage (the builder's two streams, one picture after the other) is the same stream again.
  CommandStream first = reused.value.stream;
  const auto again = buildFrame({rig.previous, rig.current, 1.0f, 0, rig.layer, nullptr, nullptr, nullptr, nullptr, nullptr, {}, nullptr, &first}, {}, rig.settings, rig.scene);
  CHECK(again.ok() && hashCommandStream(again.value.stream) == hashCommandStream(fresh.value.stream));
}

// One suite of a merged test executable: its runner's main calls it (tests/suite_runner.h).
int runFrameUnit() {
  checkViewRects();
  checkSpareStorage();
  // The first frame: a history that is not valid is a cut. Its stream is the same for two builds (V7) and its hash is the stored golden (the same on
  // MSVC and clang-cl, verified before the pull request).
  checkSmoke();
  checkSparks();
  checkCinematicSparks();
  checkCharacterDraws();
  checkMenuFloorDraws();
  checkWheelSideFlag();
  checkMenuPlatformScene();
  checkSparkLimits();
  checkTrails();
  checkCarGlow();
  checkSceneryLamps();
  checkBeacon();
  Rig rig;
  const auto first = rig.build({}, 1.0f, 0);
  CHECK(first.ok());
  if (!first.ok()) {
    std::printf("buildFrame failed: %s\n", first.error.c_str());
    return 1;
  }
  const CommandStream& s = first.value.stream;
  constexpr std::uint64_t kGolden = 0x25b561932b2d10fbull;   // K8 gauges: Layer2d version 7 (the stream hash includes the layer's, whose version moved); 0xeeeacd92927eb007: K8 ending: Layer2d version 6 (the stream hash includes the layer's, whose version moved); 0xf11c475cce44a3cf: ViewFacts 29 (playtest 2.1, D1956: the frame has no side-hidden car, so the version moved the hash); 0x1764a3bd02586310: K8 U0b: Layer2d version 4 (the stream hash includes the layer's, whose version moved); 0x27c6607edd33c162: K3b W6 merged with the window glass pass (D523) and the beacon's colour (review S2): stream 22, scene 20, ViewFacts 25 (the frame has no scenery, so the versions moved the hash; the value is the same as the merged tree's before the review); 0x15d552e0cf52f551: the scenery objects' lamps and the beacon before the merge, stream 21, scene 19, ViewFacts 24 (K3b W6 piece 3); 0xa7eeed26ebdd3a2c: the scenery objects' passes before the merge, stream 20, scene 19, ViewFacts 23 (K3b W6 piece 2) and, on main, the window glass pass with the same two versions (stream 20, scene 19, D523; the frame has no scenery, so the same hash); 0xf176d405d8824563: the course's blinking strips, stream 19, scene 18 (D501); 0xc50c210228625bc6: the cars' lamp glow, stream 18, ViewFacts 22; 0xbd80d54d58c6fa35: the light trails after the cars' environment pass, stream 17 (D499); 0xf406b7b5c511b4c0: K3b flyover F5: the depth of field and the fades are stream records, stream 16 (0xca3e165d41750f9a: stream 14); K3b sparks PR B: the sparks' pass last (stream version 14, scene 17, ViewFacts 18); 0xa80d53c24a56c859: K3b exhaust flames: the smoke pass after the lamp glow (stream version 13); 0x841eff0e5abdad04: K3b lamps on top of the trails (stream version 12, scene 16, ViewFacts 17); 0xe8b1e3bfdf07ac6b: K3b B3d (stream 11); 0xd09a3e952bd1412b: K3b lamps before the merge (stream version 11, scene 15, ViewFacts 16; the lamp passes draw nothing in this frame, so the version moved the hash); 0xbd081caa722c0bde: K3b car (the projection's x scale and the sample offset, the cars' per-vertex light and reflection); 0xcd48a8a3f3e8500b: K3b W7: a draw carries the window glass's shift (stream version 10, scene 14; recomputed at the merge); 0x63295dbf00d8fc44: K3b W8 B3a on top of K3b W5 (stream version 9: the frame's own geometry; recomputed at the merge); 0x7e1625c5261a3749: K3b W5: the props pass (stream version 8, scene 12, ViewFacts 12; recomputed at the merge); 0x7b9ef86c32c23322: K3b W4 on top of the shadow volume (stream version 7, scene 11, ViewFacts 11; recomputed at the merge); 0xf789c61b99af523f: K3b W4 before the shadow volume (stream version 6); 0x634825298314b03d: the shadow volume before the billboards (stream version 6); 0x17f8a18471874ad5: before the last frame's axes; 0x72422321c62d7e26: K3b W3: the game's pass order and one pass state (stream version 5); 0x8e79490e160f0629: the shadow black at half strength and lifted (K3b W2 step 4, D313); 0x4e4bd252676f71b1: K3b W1c: the sky sinks by height / 512; 0x6dd1a445895b8fdf: height / 32 (ViewFacts 10, K3b W1b); 0x00dc2e2f9a7a2f85: ViewFacts 9; older: see the history of this file
  const std::uint64_t hash = hashCommandStream(s);
  std::printf("command stream hash %016llx\n", static_cast<unsigned long long>(hash));
  CHECK(hash == kGolden);
  CHECK(hashCommandStream(rig.build({}, 1.0f, 0).value.stream) == hash);
  {
    // Without the temporal resolve the projection is not jittered and no history is asked for, whatever the camera did (a frame after a frame of the same camera).
    Rig plain;
    plain.settings.temporal = false;
    const auto first = plain.build({}, 1.0f, 3);
    CHECK(first.ok());
    const auto second = plain.build(first.value.history, 1.0f, 4);
    CHECK(second.ok() && second.value.stream.frame.jitter.x == 0.0f && second.value.stream.frame.jitter.y == 0.0f && second.value.stream.frame.historyValid == 0);
    const auto jittered = rig.build(first.value.history, 1.0f, 4);
    CHECK(jittered.ok() && jittered.value.stream.frame.jitter.x != 0.0f);
  }
  CHECK(s.constants.size() == 2 && std::all_of(s.constants.begin(), s.constants.end(), [](const LitConstants& c) { return c.mode == 0; }) && s.draws[static_cast<std::size_t>(PassKind::CarEnvironment)].empty());   // no car has a reflection map
  {
    // A car with a reflection map: constants for each of the two cars, the second's with its own light and its environment (the matrix is the identity turned by minus the yaw of the car's place in the view, and a quarter turn about x; the map's parameters
    // as the facts say) and the environment draws of its parts, which name it by `Draw::car`.
    Rig reflecting;
    reflecting.current.cars[1].light.count = 1;
    reflecting.current.cars[1].light.directional[0].colour = {0.25f, 0.5f, 0.75f};
    reflecting.current.cars[1].light.ambient = {0.1f, 0.2f, 0.3f};
    reflecting.current.cars[1].reflection = {.fade = 64, .angle = 0.5f, .vOffset = 0x880, .uOffset = 0x1000, .mode = view::ReflectionMode::Open, .decal = true};
    SceneCarPart& shell = reflecting.scene.cars[1].levels[0].back();
    shell.environment = shell.draws;
    const auto made = reflecting.build({}, 1.0f, 0);
    CHECK(made.ok());
    const CommandStream& e = made.value.stream;
    CHECK(e.constants.size() == 2 && e.constants[0].mode == 0 && e.constants[1].mode == 2 && e.constants[1].decal == 1 && e.constants[1].map.y == 0.5f && e.constants[1].map.z == 0x880 / 16.0f && e.constants[1].map.w == 256.0f);
    CHECK(std::fabs(e.constants[1].row1.z - 1.0f) < 1e-6f && std::fabs(e.constants[1].row0.z) < 1e-6f);   // M610's second row is the world's vertical in the map's z
    const std::vector<Draw>& env = e.draws[static_cast<std::size_t>(PassKind::CarEnvironment)];
    CHECK(env.size() == 1 && env[0].constants == 1 && env[0].tint.x == 1.0f && env[0].tint.w == 1.0f && env[0].indexCount == 101);   // the shell's draws repeated, untinted (the tint multiplies the lit colour: a zero tint blacks the reflection out): the underbody (101) is the last part of level 0
    {
      const std::vector<Draw>& cars = e.draws[static_cast<std::size_t>(PassKind::CarBodies)];
      CHECK(std::any_of(cars.begin(), cars.end(), [](const Draw& d) { return d.constants == 1; }) && std::any_of(cars.begin(), cars.end(), [](const Draw& d) { return d.constants == 0; }));   // each car's draws name its own constants
    }
    CHECK(e.constants[1].lightCount == 1 && e.constants[1].lightColour[0].y == 0.5f && e.constants[1].ambient.z == 0.3f);   // a car is lit with its own light
    CHECK(e.constants[0].lightCount == e.frame.lightCount);   // a car whose facts carry no light takes the frame's
    CHECK(hashCommandStream(e) != hash);
  }
  {
    // The strip picture is the mode's (`0x226460` indexes the word table at 0x2F5230 by it): the tunnel's, the open road's, and the game's mode 3's own (D1133), which the shader reads as mode 2 (the sky under the strips, the fade).
    const struct { view::ReflectionMode mode; std::uint32_t shaderMode; std::uint32_t picture; } expected[] = {
        {view::ReflectionMode::Tunnel, 1, 5}, {view::ReflectionMode::Open, 2, 6}, {view::ReflectionMode::OpenThird, 2, 7}};
    for (const auto& want : expected) {
      Rig strips;
      strips.scene.reflection.sky = TextureId{4};
      strips.scene.reflection.strips = {TextureId{0}, TextureId{5}, TextureId{6}, TextureId{7}};
      strips.current.cars[1].reflection = {.fade = 64, .angle = 0.5f, .vOffset = 0x880, .uOffset = 0x1000, .mode = want.mode, .decal = false};
      SceneCarPart& shell = strips.scene.cars[1].levels[0].back();
      shell.environment = shell.draws;
      const auto made = strips.build({}, 1.0f, 0);
      CHECK(made.ok());
      if (made.ok()) {
        const LitConstants& c = made.value.stream.constants[1];
        CHECK(c.mode == want.shaderMode && c.stripTexture == want.picture && c.skyTexture == 4u);
      }
    }
  }
  {
    // A menu car (mode `Menu`, docs/formats/MENU_REFLECTION.md): refused by a scene without the menus' maps; with them, its map is the menus' cars' picture read as it is, through the menus' matrix (`0x222960`: the view
    // turned about y, no quarter turn), which takes the camera's own vertical to the map's vertical and the camera's forward axis into the plane y = 0 of the map.
    Rig menu;
    menu.current.cars[1].reflection.mode = view::ReflectionMode::Menu;
    SceneCarPart& shell = menu.scene.cars[1].levels[0].back();
    shell.environment = shell.draws;
    CHECK(!menu.build({}, 1.0f, 0).ok());
    menu.scene.reflection.hasMenu = true;
    menu.scene.reflection.menuCar = TextureId{7};
    menu.scene.reflection.menuEngine = TextureId{8};
    const auto made = menu.build({}, 1.0f, 0);
    CHECK(made.ok());
    if (made.ok()) {
      const LitConstants& c = made.value.stream.constants[1];
      CHECK(c.mode == kSceneryEnvironmentMode && c.skyTexture == 7u && c.map.y == 1.0f && made.value.stream.draws[static_cast<std::size_t>(PassKind::CarEnvironment)].size() == 1);
      const auto mapped = [&](const kamata::core::Vec4& n) {
        return kamata::core::Vec4{n.x * c.row0.x + n.y * c.row1.x + n.z * c.row2.x, n.x * c.row0.y + n.y * c.row1.y + n.z * c.row2.y, n.x * c.row0.z + n.y * c.row1.z + n.z * c.row2.z, 0.0f};
      };
      const kamata::core::Vec4 up = mapped(menu.current.camera.pose.row[1]), forward = mapped(menu.current.camera.pose.row[2]);
      CHECK(std::fabs(up.x) < 1e-5f && std::fabs(up.y - 1.0f) < 1e-5f && std::fabs(up.z) < 1e-5f && std::fabs(forward.y) < 1e-5f);
      // The mirrored copy keeps its map (the game's environment run covers the reflection too): a second environment draw of the shell, with constants of its own that read the same picture.
      MenuFloorFrame floor;
      floor.mirrored.push_back({1, menu.current.light});
      menu.scene.menus.floor.present = true;   // (a frame's floor needs a scene with one)
      const auto mirrored = buildFrame({menu.previous, menu.current, 1.0f, 0, menu.layer, nullptr, nullptr, &floor}, {}, menu.settings, menu.scene);
      CHECK(mirrored.ok());
      if (!mirrored.ok()) std::printf("mirrored menu car: %s\n", mirrored.error.c_str());
      if (mirrored.ok()) {
        const CommandStream& m = mirrored.value.stream;
        const std::vector<Draw>& env = m.draws[static_cast<std::size_t>(PassKind::CarEnvironment)];
        CHECK(m.constants.size() == 3 && env.size() == 2 && env[0].constants != env[1].constants);
        CHECK(m.constants.size() == 3 && m.constants[2].mode == kSceneryEnvironmentMode && m.constants[2].skyTexture == 7u);
      }
    }
  }
  {
    // The environment piece (part 14) goes with the reflection map: a car without one draws no item for it, a car with one draws it (base and environment).
    const auto piece = [](Rig& r) {
      SceneCarPart environmentPiece = r.scene.cars[1].levels[0].back();
      environmentPiece.kind = SceneCarPartKind::EnvironmentPiece;
      environmentPiece.draws.items[0].indexCount = 77;
      environmentPiece.environment = environmentPiece.draws;
      r.scene.cars[1].levels[0].push_back(environmentPiece);
    };
    const auto countOf = [](const CommandStream& st, PassKind pass) {
      const std::vector<Draw>& list = st.draws[static_cast<std::size_t>(pass)];
      return std::count_if(list.begin(), list.end(), [](const Draw& d) { return d.indexCount == 77; });
    };
    Rig without;
    piece(without);
    const auto plain = without.build({}, 1.0f, 0);
    CHECK(plain.ok() && countOf(plain.value.stream, PassKind::CarBodies) == 0 && countOf(plain.value.stream, PassKind::CarEnvironment) == 0);
    Rig with;
    piece(with);
    with.current.cars[1].reflection = {.fade = 64, .angle = 0.5f, .vOffset = 0x880, .uOffset = 0x1000, .mode = view::ReflectionMode::Open, .decal = false};
    const auto reflected = with.build({}, 1.0f, 0);
    CHECK(reflected.ok() && countOf(reflected.value.stream, PassKind::CarBodies) == 1 && countOf(reflected.value.stream, PassKind::CarEnvironment) == 1);
  }
  {
    // The window glass proper (a part that names the glass pass) is drawn in the car-glass pass and nowhere in the bodies pass; its own car's constants go with it (D523).
    Rig glassy;
    SceneCarPart glass = glassy.scene.cars[1].levels[0].back();
    glass.pass = SceneCarPartPass::Glass;
    glass.draws.items[0].indexCount = 66;
    glassy.scene.cars[1].levels[0].push_back(glass);
    const auto made = glassy.build({}, 1.0f, 0);
    CHECK(made.ok());
    const auto count66 = [&](PassKind pass) {
      const std::vector<Draw>& list = made.value.stream.draws[static_cast<std::size_t>(pass)];
      return std::count_if(list.begin(), list.end(), [](const Draw& d) { return d.indexCount == 66; });
    };
    CHECK(count66(PassKind::CarGlass) == 1 && count66(PassKind::CarBodies) == 0 && count66(PassKind::CarEnvironment) == 0);
    const std::vector<Draw>& glassDraws = made.value.stream.draws[static_cast<std::size_t>(PassKind::CarGlass)];
    CHECK(glassDraws.size() == 1 && glassDraws[0].constants == 1);
  }

  // Structure. Blocks are listed 2, 0, 1: the course passes take them far to near (the last listed first: pass 0 of every block, then pass 1), each surface once, in the
  // the order of the list.
  // The passes are the game's call order: the sky first, the shadows after every car body and before the cars' environment, the light trails after the cars' environment (the GS stream's order, D499), the lamp glow after them, the smoke (the exhaust flames) after them, the sparks' lines last: the game's GS stream draws the smoke after the cars (D437) and the sparks after the smoke (observed in the oracle's captures, D456).
  CHECK(PassKind::Sky < PassKind::Course0 && PassKind::Course0 < PassKind::Course1 && PassKind::Course1 < PassKind::CarBodies && PassKind::CarBodies < PassKind::Shadows &&
        PassKind::Shadows < PassKind::CarGlass && PassKind::CarGlass < PassKind::CarEnvironment && PassKind::CarEnvironment < PassKind::LightTrails && PassKind::LightTrails < PassKind::LampGlow && PassKind::LampGlow < PassKind::Smoke && PassKind::Smoke < PassKind::Sparks);
  static_assert(kPassCount == static_cast<std::size_t>(PassKind::TurntableSweep) + 1 && PassKind::Sparks < PassKind::Character && PassKind::Character < PassKind::MenuFloor && PassKind::MenuFloor < PassKind::TurntableSweep);   // the turntable sweep is the last pass, the menus' floor the one before (an empty one of either is not hashed), the cinematic's character before them, the sparks' lines before it
  CHECK(std::string(kPassInfo[static_cast<std::size_t>(PassKind::Smoke)].name) == "smoke" && std::string(kPassInfo[static_cast<std::size_t>(PassKind::Sparks)].name) == "sparks");
  CHECK(std::string(kPassInfo[kShadows].name) == "shadows" && std::string(kPassInfo[static_cast<std::size_t>(PassKind::CarGlass)].name) == "car-glass" && std::string(kPassInfo[kSky].name) == "sky" && std::string(kPassInfo[static_cast<std::size_t>(PassKind::CarEnvironment)].name) == "car-environment");
  CHECK(s.draws[kCourse0].size() == 6 && s.draws[kCourse1].size() == 3);  // 3 blocks x 2 items of pass 0, 3 x 1 of pass 1
  CHECK(s.draws[kCourse0][0].mesh == rig.scene.courseBlocks[1][0].mesh);  // far to near: the list is nearest first, so the last block first
  CHECK(s.draws[kCourse0][2].mesh == rig.scene.courseBlocks[0][0].mesh);
  CHECK(s.draws[kCourse0][4].mesh == rig.scene.courseBlocks[2][0].mesh);
  CHECK(s.draws[kCourse0][1].material == MaterialId{1});                  // the blended surface is drawn in its place, not in a pass of its own
  CHECK(s.draws[kCourse1][0].mesh == rig.scene.courseBlocks[1][1].mesh && s.draws[kCourse1][2].mesh == rig.scene.courseBlocks[2][1].mesh);
  // The sky in the game's order (docs/behaviour/course-draw-passes.md 1.1): the gradient (record 1), the clouds (record 0), then record 2; one pass, each material has its blend.
  CHECK(s.draws[kSky].size() == 3 && s.draws[kSky][0].mesh == rig.scene.sky[1].mesh && s.draws[kSky][1].mesh == rig.scene.sky[0].mesh && s.draws[kSky][2].mesh == rig.scene.sky[2].mesh);
  CHECK(s.transforms.size() > 1);
  // The billboards' constants: the camera's right and look axes in the ground plane (the pose's rows 0 and 2 without their y: the identity pose here), the last frame's the same without a history, and the weight as the facts have it.
  CHECK(s.frame.billboardAxes.x == 1.0f && s.frame.billboardAxes.y == 0.0f && s.frame.billboardAxes.z == 0.0f && s.frame.billboardAxes.w == 1.0f && s.frame.billboardWeight == 0.25f);
  CHECK(s.frame.previousBillboardAxes.x == 1.0f && s.frame.previousBillboardAxes.w == 1.0f);
  CHECK(s.transforms[0].world.row[0].x == 1.0f && s.transforms[0].world.row[3].w == 1.0f);

  // Cars at level 0: four spinning wheels, four fixed pieces, the shell, the underbody, per car; one footprint each.
  CHECK(s.draws[kCars].size() == 2 * (4 + 4 + 1 + 1));
  CHECK(s.draws[kShadows].size() == 2);
  // The footprint is put on the road: its transform is the car's moved down by the mean wheel height (4 here) and the wheel radius (0 in this scene), less a small lift (D313), not the car's own.
  const float footprintDrop = s.transforms[s.draws[kShadows][0].transform].world.row[3].y - rig.current.cars[0].pose.row[3].y;
  CHECK(std::fabs(footprintDrop - (4.0f - detail::kShadowLift)) < 1e-5f);
  // Black, half the picture (the game's flat black of alpha 0x40 under ALPHA 0x44).
  CHECK(s.draws[kShadows][0].tint.x == 0.0f && s.draws[kShadows][0].tint.y == 0.0f && s.draws[kShadows][0].tint.z == 0.0f && s.draws[kShadows][0].tint.w == 0.5f);
  {
    // A race's car carries the game's shadow frame (ViewFacts 30, playtest 6; docs/behaviour/car-draw-passes.md 4.4): the volume is turned about z by the roll, about x by the pitch, moved `drop` along
    // y, then carried by the pose (Rz Rx T(drop) pose), its y axis straight down in the world so the end (y = kShadowExtrusion) lands `endDrop` below the cap; a depth not above zero casts none.
    Rig framed;
    for (view::ViewFacts* facts : {&framed.previous, &framed.current}) facts->cars[0].shadow = {true, 0.1f, -0.05f, 3.0f, 20.0f};
    const auto made = framed.build({}, 1.0f, 0);
    CHECK(made.ok());
    const CommandStream& f = made.value.stream;
    CHECK(f.draws[kShadows].size() == 2);
    const kamata::core::Mat4& world = f.transforms[f.draws[kShadows][0].transform].world;
    const kamata::core::Mat4& pose = framed.current.cars[0].pose;
    const kamata::core::Mat4 expected = detail::concat(detail::concat(detail::concat(kamata::core::rotationZ(0.1f), kamata::core::rotationX(-0.05f)), detail::translation(0.0f, 3.0f, 0.0f)), pose);
    CHECK(std::memcmp(&world.row[0], &expected.row[0], sizeof world.row[0]) == 0 && std::memcmp(&world.row[2], &expected.row[2], sizeof world.row[2]) == 0 &&
          std::memcmp(&world.row[3], &expected.row[3], sizeof world.row[3]) == 0);
    CHECK(world.row[1].x == 0.0f && world.row[1].z == 0.0f && std::fabs(world.row[1].y * detail::kShadowExtrusion - 20.0f) < 1e-4f && world.row[1].w == 0.0f);
    framed.current.cars[0].shadow.endDrop = 0.0f;   // (the newer tick's: the blend's t is 1)
    const auto none = framed.build({}, 1.0f, 0);
    CHECK(none.ok() && none.value.stream.draws[kShadows].size() == 1);   // car 0 casts none; car 1 (no frame) keeps its own
  }
  CHECK(s.draws[kCars][0].indexCount == 50);   // wheel part 0 first
  CHECK(s.draws[kCars][4].indexCount == 54);   // the fixed pieces are wheel parts 4 to 7
  CHECK(s.draws[kCars][8].indexCount == 100);  // shell: body part 0
  CHECK(s.draws[kCars][9].indexCount == 101);  // underbody: body part 1

  // The first frame has no history: no motion for the camera, nothing to reuse.
  CHECK(s.frame.historyValid == 0);
  CHECK(std::memcmp(&s.frame.unjitteredViewProjection, &s.frame.previousUnjitteredViewProjection, sizeof(Mat4)) == 0);
  for (const ObjectTransform& t : s.transforms) CHECK(std::memcmp(&t.world, &t.previousWorld, sizeof(Mat4)) == 0);

  // The wheel's frame: spun about the axle so that the top of the wheel (negative y) goes forward (+z) when the car rolls forward, then steered about
  // the vertical axis (the matrix of minus the steering angle: the game turns the wheel by minus its angle, measured against its draw record by wheel_lockstep),
  // put at its anchor and carried by the car's pose. Transform 1 is the first spinning wheel of car 0 (spin 0.6, steer 0.2, anchor
  // (-8, 4, 20), car at (1, 0, 21)); the reference arithmetic is the test's own.
  {
    const float spin = 0.6f, steer = 0.2f;
    const Vec4 top = kamata::core::transform(s.transforms[1].world, {0.0f, -1.0f, 0.0f, 1.0f});
    CHECK(near(top.x, 0.0f - std::sin(spin) * std::sin(steer) - 8.0f + 1.0f, 2e-3f));
    CHECK(near(top.y, -std::cos(spin) + 4.0f, 2e-3f));
    CHECK(near(top.z, std::sin(spin) * std::cos(steer) + 20.0f + 21.0f, 2e-3f));
  }

  // The next frame, nothing cut: the camera's previous matrix is the last frame's unjittered one, and the cars' previous worlds are the last frame's.
  rig.previous = rig.current;
  rig.current = makeFacts(2.0f);
  const auto second = rig.build(first.value.history, 0.5f, 1);
  CHECK(second.ok());
  const CommandStream& t = second.value.stream;
  CHECK(t.frame.historyValid == 1);
  CHECK(std::memcmp(&t.frame.previousUnjitteredViewProjection, &s.frame.unjitteredViewProjection, sizeof(Mat4)) == 0);
  CHECK(std::memcmp(&t.frame.unjitteredViewProjection, &s.frame.unjitteredViewProjection, sizeof(Mat4)) != 0);
  CHECK(t.frame.jitter.z == s.frame.jitter.x && t.frame.jitter.w == s.frame.jitter.y);
  CHECK(near(t.frame.cameraPosition.x, 11.5f));  // alpha 0.5 between the camera at step 1 (11) and step 2 (12)
  bool someCarMoved = false;
  for (const ObjectTransform& tr : t.transforms) someCarMoved = someCarMoved || std::memcmp(&tr.world, &tr.previousWorld, sizeof(Mat4)) != 0;
  CHECK(someCarMoved);

  // A cut of the camera (its generation changes): the history is not used for the camera, nothing smears.
  rig.current.camera.cut = 2;
  rig.previous.camera.cut = 2;
  const auto cutCamera = rig.build(second.value.history, 1.0f, 2);
  CHECK(cutCamera.value.stream.frame.historyValid == 0);
  CHECK(std::memcmp(&cutCamera.value.stream.frame.unjitteredViewProjection, &cutCamera.value.stream.frame.previousUnjitteredViewProjection, sizeof(Mat4)) == 0);
  // The cars did not cut: their previous worlds are still the last frame's.
  bool someCarMovedAfterCameraCut = false;
  for (const ObjectTransform& tr : cutCamera.value.stream.transforms) someCarMovedAfterCameraCut = someCarMovedAfterCameraCut || std::memcmp(&tr.world, &tr.previousWorld, sizeof(Mat4)) != 0;
  CHECK(someCarMovedAfterCameraCut);

  // A car cut (its generation changes): that car's previous worlds are its current ones, the other car's are not.
  rig.previous = makeFacts(2.0f);
  rig.current = makeFacts(3.0f);
  const auto steady = rig.build(second.value.history, 1.0f, 3);
  rig.previous = makeFacts(3.0f);
  rig.current = makeFacts(4.0f);
  rig.current.cars[0].cut = 2;
  rig.previous.cars[0].cut = 2;
  const auto cutCar = rig.build(steady.value.history, 1.0f, 4);
  CHECK(cutCar.ok());
  // The car 0's draws come first: transform 1 onward are car 0's frames.
  for (std::size_t i = 1; i < 10; ++i) CHECK(std::memcmp(&cutCar.value.stream.transforms[i].world, &cutCar.value.stream.transforms[i].previousWorld, sizeof(Mat4)) == 0);
  bool car1Moves = false;
  for (std::size_t i = 10; i < cutCar.value.stream.transforms.size(); ++i) {
    car1Moves = car1Moves || std::memcmp(&cutCar.value.stream.transforms[i].world, &cutCar.value.stream.transforms[i].previousWorld, sizeof(Mat4)) != 0;
  }
  CHECK(car1Moves);

  // A scene cut (a new race): everything is a cut.
  rig.current.sceneCut = 1;
  rig.previous.sceneCut = 1;
  const auto cutScene = rig.build(cutCar.value.history, 1.0f, 5);
  CHECK(cutScene.value.stream.frame.historyValid == 0);
  for (const ObjectTransform& tr : cutScene.value.stream.transforms) CHECK(std::memcmp(&tr.world, &tr.previousWorld, sizeof(Mat4)) == 0);

  // Levels of detail: the wheels go at level 4, the fixed pieces and the underbody at level 3 and above; a hidden car draws nothing.
  Rig lod;
  lod.current.cars[0].detail = 3;
  lod.previous.cars[0].detail = 3;
  lod.current.cars[1].visible = false;
  lod.previous.cars[1].visible = false;
  const auto level3 = lod.build({}, 1.0f, 0);
  CHECK(level3.value.stream.draws[kCars].size() == 4 + 1);  // four spinning wheels (parts 0 to 3: no fixed pieces, no underbody) and the shell
  CHECK(level3.value.stream.draws[kShadows].size() == 1);
  lod.current.cars[0].detail = 4;
  lod.previous.cars[0].detail = 4;
  CHECK(lod.build({}, 1.0f, 0).value.stream.draws[kCars].size() == 1);  // the shell alone

  // The jitter: off, it is zero; on, it cycles with the phases and differs between the frames of a cycle.
  Rig jitter;
  jitter.settings.jitter = false;
  CHECK(jitter.build({}, 1.0f, 3).value.stream.frame.jitter.x == 0.0f);
  jitter.settings.jitter = true;
  jitter.settings.jitterPhases = 4;
  const auto j0 = jitter.build({}, 1.0f, 0).value.stream.frame.jitter;
  const auto j1 = jitter.build({}, 1.0f, 1).value.stream.frame.jitter;
  const auto j4 = jitter.build({}, 1.0f, 4).value.stream.frame.jitter;
  CHECK(j0.x != j1.x && j0.x == j4.x && j0.y == j4.y);
  CHECK(std::fabs(j0.x) <= 1.0f / static_cast<float>(jitter.settings.renderWidth) && std::fabs(j0.y) <= 1.0f / static_cast<float>(jitter.settings.renderHeight));

  // The projection: reversed-Z (near is 1, far is 0), the vertical field of view fixed and the horizontal one from the aspect, y down in the camera's
  // space on screen up in clip space.
  view::CameraFacts camera;
  camera.pose = kamata::core::identity();
  camera.verticalFieldOfView = 1.0f;
  camera.horizontalFieldOfView = 1.3f;
  camera.nearDistance = 2.0f;
  camera.farDistance = 100.0f;
  const CameraMatrices m = cameraMatrices(camera, 2.0f, 0.0f, 0.0f);
  const auto clip = [&](float x, float y, float z) { return kamata::core::transform(m.viewProjection, {x, y, z, 1.0f}); };
  const Vec4 nearPoint = clip(0.0f, 0.0f, 2.0f), farPoint = clip(0.0f, 0.0f, 100.0f);
  CHECK(near(nearPoint.z / nearPoint.w, 1.0f) && near(farPoint.z / farPoint.w, 0.0f));
  // The GS samples a pixel at its integer coordinate: the picture sits half a column of 640 right and half a row of 448 down (docs/behaviour/render-frontend.md 1); the aspect's widening scales the column.
  const float referenceAspect = 597.0f / 448.0f;
  const Vec4 centre = clip(0.0f, 0.0f, 10.0f);
  CHECK(near(centre.x / centre.w, (1.0f / 640.0f) * (referenceAspect / 2.0f), 1e-6f) && near(centre.y / centre.w, -1.0f / 448.0f, 1e-6f));
  const float tanHalf = std::tan(0.5f);  // the test's own reference
  const Vec4 edge = clip(0.0f, 10.0f * tanHalf, 10.0f);  // 10 units ahead, down by the half field of view's worth
  CHECK(near(edge.y / edge.w - centre.y / centre.w, kCameraRowOneIsDown ? -1.0f : 1.0f, 1e-3f));
  const float tanHalfAcross = std::tan(0.65f);  // the game's horizontal angle 1.3, widened for aspect 2 by the reference aspect over it
  const Vec4 side = clip(10.0f * tanHalfAcross * 2.0f / referenceAspect, 0.0f, 10.0f);  // right by the half horizontal field of view's worth
  CHECK(near(side.x / side.w - centre.x / centre.w, 1.0f, 1e-3f));

  // The sky carries only the camera's rotation: moving the eye does not move it, climbing does.
  view::CameraFacts moved = camera;
  moved.pose.row[3] = {100.0f, 0.0f, 50.0f, 1.0f};
  const CameraMatrices eyeMoved = cameraMatrices(moved, 2.0f, 0.0f, 0.0f);
  CHECK(std::memcmp(&eyeMoved.skyViewProjection, &m.skyViewProjection, sizeof(Mat4)) == 0);
  moved.pose.row[3] = {0.0f, -64.0f, 0.0f, 1.0f};
  const CameraMatrices climbed = cameraMatrices(moved, 2.0f, 0.0f, 0.0f);
  CHECK(std::memcmp(&climbed.skyViewProjection, &m.skyViewProjection, sizeof(Mat4)) != 0);
  checkSkySink(camera, m);

  // The hash covers the layer and the version: one quad more changes it.
  Rig withLayer;
  withLayer.layer.quads.emplace_back();
  CHECK(hashCommandStream(withLayer.build({}, 1.0f, 0).value.stream) != hash);
  CHECK(withLayer.build({}, 1.0f, 0).value.stream.layer.quads.size() == 1);

  // Refusals: each names what is wrong and builds nothing.
  Rig bad;
  bad.current.course.blocks[0].block = 3;
  CHECK(!bad.build({}, 1.0f, 0).ok());
  bad = Rig{};
  bad.current.cars[0].model = 1;
  CHECK(!bad.build({}, 1.0f, 0).ok());
  bad = Rig{};
  bad.scene.cars.resize(1);  // the race has a second car the scene does not hold
  CHECK(!bad.build({}, 1.0f, 0).ok());
  bad = Rig{};
  CHECK(!bad.build({}, 1.5f, 0).ok());
  CHECK(!bad.build({}, -0.1f, 0).ok());
  bad.current.camera.nearDistance = 0.0f;
  CHECK(!bad.build({}, 1.0f, 0).ok());
  bad = Rig{};
  bad.settings.renderHeight = 0;
  CHECK(!bad.build({}, 1.0f, 0).ok());
  bad = Rig{};
  bad.layer.quads.resize(kMaxQuads2d + 1);
  CHECK(!bad.build({}, 1.0f, 0).ok());
  bad = Rig{};   // triangles out of order among the quads (Layer2d version 4): refused as an over-capacity layer is
  bad.layer.quads.resize(2);
  bad.layer.triangles.resize(2);
  bad.layer.triangles[0].quadsBefore = 2;
  bad.layer.triangles[1].quadsBefore = 1;
  CHECK(!bad.build({}, 1.0f, 0).ok());
  bad.layer.triangles[1].quadsBefore = 2;
  CHECK(bad.build({}, 1.0f, 0).ok());
  bad.layer.triangles[1].quadsBefore = 3;   // a quad the layer lacks
  CHECK(!bad.build({}, 1.0f, 0).ok());

  if (g_failures != 0) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("frame_unit: ok\n");
  return 0;
}
