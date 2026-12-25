// The executor on the GPU (src/render/execute), on every hardware adapter, with the D3D12 debug layer on (its messages go to the debugger's output,
// where nothing here reads them): a scene made here (course quads, a quad with half-transparent texels, wrap and mip-level quads, a sky quad, a car
// shell and its footprint) is drawn through buildFrame and the executor, read back, and compared with what the arithmetic of the shader says. Exit
// codes: 0 every adapter that could run passed, 1 a check failed or the device was lost, 77 nothing could run (no adapter with what the renderer
// needs), as the RHI's smoke test.
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "assets/geometry/material.h"
#include "core/hash.h"
#include "core/rotation.h"
#include "frame_submit.h"
#include "render/execute/character_skin_pass.h"
#include "render/execute/executor.h"
#include "render/execute/readback.h"
#include "assets/hud/hud_art.h"
#include "core/clock.h"
#include "render/frame/frame_recorder.h"
#include "render/frontend/build_frame.h"
#include "render/frontend/character_geometry.h"
#include "render/frontend/pass_behaviour.h"
#include "render/frontend/detail/car_environment.h"
#include "render/frontend/detail/draw_builders.h"
#include "rhi/error.h"

using namespace kamata::render;
namespace view = kamata::view;
namespace rhi = kamata::rhi;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      std::printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
      ++g_failures;                                                    \
    }                                                                  \
  } while (0)

constexpr std::uint32_t kSize = 64;

// The materials of the scene made here, by index.
constexpr std::uint32_t kFlat = 0, kGlass = 1, kCarShell = 2, kWrapped = 3, kMipped = 4, kShadowMaterial = 5, kCarEmptyLayer = 6, kCarAddLayer = 7, kSkyAdded = 8, kBaseHalf = 9, kBaseFull = 10, kGlassMaterial = 11, kCharacterShadow = 12;
constexpr std::size_t kCourse0 = static_cast<std::size_t>(PassKind::Course0);

// A quad at depth z with the corners (x0, y0) and (x1, y1) of the camera's plane (y down), the texture's u running 0 to `uScale`, appended to a mesh.
std::uint32_t addQuad(SceneMesh& mesh, float x0, float y0, float x1, float y1, float z, const float colour[4], float uScale = 1.0f) {
  const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
  const float xs[4] = {x0, x1, x0, x1}, ys[4] = {y0, y0, y1, y1}, us[4] = {0, uScale, 0, uScale}, vs[4] = {0, 0, 1, 1};
  for (int i = 0; i < 4; ++i) {
    SceneVertex v;
    v.position[0] = xs[i];
    v.position[1] = ys[i];
    v.position[2] = z;
    std::copy(colour, colour + 4, v.colour);
    v.uv[0] = us[i];
    v.uv[1] = vs[i];
    mesh.vertices.push_back(v);
  }
  for (const std::uint32_t k : {0u, 1u, 2u, 2u, 1u, 3u}) mesh.indices.push_back(base + k);
  return base;
}

// A horizontal quad at height y (the world's y runs down), the road's kind of surface, with corners (x0, z0) and (x1, z1).
void addRoad(SceneMesh& mesh, float x0, float z0, float x1, float z1, float y, const float colour[4]) {
  const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
  const float xs[4] = {x0, x1, x0, x1}, zs[4] = {z0, z0, z1, z1};
  for (int i = 0; i < 4; ++i) {
    SceneVertex v;
    v.position[0] = xs[i];
    v.position[1] = y;
    v.position[2] = zs[i];
    std::copy(colour, colour + 4, v.colour);
    mesh.vertices.push_back(v);
  }
  for (const std::uint32_t k : {0u, 1u, 2u, 2u, 1u, 3u}) mesh.indices.push_back(base + k);
}

// A piece of the shadow's volume, as the scene builds it (scene_cars.cpp `shadowMesh`): the rectangle with corners (x0, z0) and (x1, z1) as the cap on the car's own plane (y = 0) and
// `depth` lower as the end, closed by walls, every triangle winding outward (the corners in the order of growing angle from x towards z about the centre).
void addPrism(SceneMesh& mesh, float x0, float z0, float x1, float z1, float depth) {
  const auto cap = static_cast<std::uint32_t>(mesh.vertices.size());
  const float xs[4] = {x1, x0, x0, x1}, zs[4] = {z1, z1, z0, z0};
  for (const float y : {0.0f, depth}) {
    for (int i = 0; i < 4; ++i) {
      SceneVertex v;
      v.position[0] = xs[i];
      v.position[1] = y;
      v.position[2] = zs[i];
      mesh.vertices.push_back(v);
    }
  }
  const auto triangle = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) { mesh.indices.insert(mesh.indices.end(), {a, b, c}); };
  for (std::uint32_t k = 2; k < 4; ++k) {
    triangle(cap, cap + k - 1, cap + k);
    triangle(cap + 4, cap + 4 + k, cap + 4 + k - 1);
  }
  for (std::uint32_t i = 0; i < 4; ++i) {
    const std::uint32_t j = (i + 1) % 4;
    triangle(cap + i, cap + 4 + i, cap + j);
    triangle(cap + j, cap + 4 + i, cap + 4 + j);
  }
}

Material textured(std::uint32_t texture) {
  Material m;
  m.texture = TextureId{texture};
  m.magnify = m.minify = Filter::Nearest;
  m.wrapU = m.wrapV = Wrap::Clamp;
  return m;
}

Scene makeScene() {
  Scene scene;
  const float green[4] = {0, 1, 0, 1}, blue[4] = {0, 0, 1, 1}, white[4] = {1, 1, 1, 1}, yellow[4] = {1, 1, 0, 1};
  SceneMesh wall, sky, props, car, footprint, skyAdded;
  addQuad(wall, -3, -3, 3, 3, 10, green);          // the course: a wall ahead
  addQuad(sky, -900, -900, 900, 900, 10, blue);    // the sky
  addQuad(skyAdded, 4, -900, 900, -4, 10, yellow);   // the sky's third record: the top right, added over the blue
  addQuad(props, -1, -1, 1, 1, 8, white);           // 0..5: a nearer quad with the half-transparent texels
  addQuad(props, 1.2f, -1, 2.2f, 1, 8, white, 2.0f);   // 6..11: a texture of four texels, its u running twice over it
  addQuad(props, -2.2f, -1, -1.2f, 1, 8, white);   // 12..17: a texture whose second level is another colour
  SceneVertex v;
  const float corners[3][3] = {{-1.5f, 0, 0}, {1.5f, 0, 0}, {0, 0, -3}};  // a flat triangle in the car's own plane, normal up (negative y: the world has y down)
  for (const auto& c : corners) {
    std::copy(c, c + 3, v.position);
    v.normal[1] = -1.0f;
    v.colour[0] = v.colour[1] = v.colour[2] = v.colour[3] = 1.0f;
    car.vertices.push_back(v);
  }
  car.indices = {0, 1, 2};
  addRoad(wall, -3.0f, 2.0f, 5.0f, 9.0f, 1.8f, white);   // 6..11: a road 0.3 under the car's plane, in front of the wall
  // The window glass (course-draw-passes.md 6): two facade quads at the left of the picture, the first of alpha 0.5 (pixels 0 to 5) and the second of alpha one (6 to 11), each drawn again with the
  // reflection picture over the same vertices: 12..17 and 18..23 the facades, 24..29 and 30..35 their redraws (the same corners).
  for (int redraw = 0; redraw < 2; ++redraw) {
    addQuad(wall, -5.5f, -1.5f, -4.5f, 0.5f, 10, white);
    addQuad(wall, -4.5f, -1.5f, -3.5f, 0.5f, 10, white);
  }
  addPrism(footprint, 1.0f, -3.0f, 2.6f, 1.0f, 3.0f);   // two pieces of the shadow's volume, the road inside both: they overlap between x 2.0 and 2.6
  addPrism(footprint, 2.0f, -3.0f, 3.5f, 1.0f, 3.0f);
  addPrism(footprint, -2.5f, -3.0f, -1.5f, 1.0f, 0.2f);   // a third that ends 0.1 above the road: it must not darken it
  scene.meshes = {wall, props, sky, car, footprint, skyAdded};
  // The cinematic's character (`SceneCharacterGeometry`): two quads of rows that name the slots 0 to 7 and take only their positions from the tick's table; their colour is the row's, the shadow's alpha 0x50 over 128.
  SceneMesh characterQuads;
  for (std::uint32_t slot = 0; slot < 8; ++slot) {
    SceneVertex row;
    setCharacterSlot(row, slot, 0);
    row.colour[3] = 0.625f;
    characterQuads.vertices.push_back(row);
  }
  for (const std::uint32_t base : {0u, 4u}) {
    for (const std::uint32_t i : {0u, 1u, 2u, 2u, 1u, 3u}) characterQuads.indices.push_back(base + i);
  }
  auto characterGeometry = std::make_shared<SceneCharacterGeometry>();
  characterGeometry->mesh = MeshId{static_cast<std::uint32_t>(scene.meshes.size())};
  characterGeometry->slotCount = 8;
  scene.meshes.push_back(characterQuads);
  scene.cinematic.character.present = true;
  scene.cinematic.character.geometry = characterGeometry;

  Material flat;
  flat.fogged = true;
  Material glass = textured(0);
  glass.state.output.blend = behaviour::kSourceOver;
  glass.state.output.alphaTest = behaviour::kRaceTest;
  glass.state.output.write.alpha = false;
  glass.state.shade.textureAlpha = true;
  Material carShell = textured(3);  // the car's paint is its texture
  carShell.lit = true;
  Material wrapped = textured(1);
  wrapped.wrapU = Wrap::Repeat;  // repeats along u, clamps along v: the two axes are handled apart
  Material mipped = textured(2);
  mipped.mipmapped = true;
  mipped.maxMipLevel = 1;
  mipped.lodBias = 5.0f;         // far past the first level: the cap puts it on the second
  Material emptyLayer = textured(4);  // a layer of the car's paint over the shell whose texels are all empty (alpha 0): the shell must show through
  emptyLayer.state.output.blend = {true, BlendTerm::Source, BlendTerm::Destination, BlendFactor::SourceAlpha, BlendTerm::Destination, 0};
  emptyLayer.state.output.alphaTest = {true, Compare::Greater, 0x40, AlphaFail::ColourOnly};
  Material addLayer = textured(5);    // a layer added by its alpha: half of a dark grey
  addLayer.state.output.blend = {true, BlendTerm::Source, BlendTerm::Zero, BlendFactor::SourceAlpha, BlendTerm::Destination, 0};
  emptyLayer.state.shade.textureAlpha = addLayer.state.shade.textureAlpha = true;  // the layers' pictures carry alpha
  addLayer.state.output.alphaTest = {true, Compare::Greater, 0x00, AlphaFail::Keep};
  Material skyAddedColour;   // an untextured colour is drawn as it is: the byte over 255, so a vertex colour of 1.0 (the byte 128) is 0.502
  skyAddedColour.state.shade.vertexColour = VertexColourUnit::Over255;
  skyAddedColour.state.output.blend = behaviour::kAdditive;   // the sky's third record is added to the picture (its material's blend: convertSkyMaterial)
  skyAddedColour.state.output.depth.write = false;
  skyAddedColour.state.output.write.alpha = false;
  // The glass's materials are the frontend's own conversions: the facades write the picture's alpha (the texel's), the redraw tests its mark and repeats its picture along u.
  kamata::assets::geometry::Material facade;
  facade.primitive.textured = true;
  const Material baseHalf = convertRedrawnCourseMaterial(facade, {TextureId{6}, false}).value;
  const Material baseFull = convertRedrawnCourseMaterial(facade, {TextureId{7}, false}).value;
  const Material reflected = convertGlassMaterial(facade, {TextureId{8}, true});
  // The cinematic's character shadow (`scene_character.cpp`'s mode 5): black lerped towards the picture by a constant 0x40/0x80 where the picture's mark is set, and the mark taken off where it draws, so a second triangle over the
  // same pixel finds it clear.
  Material characterShadow;
  characterShadow.state.output.blend = {true, BlendTerm::Source, BlendTerm::Destination, BlendFactor::Fixed, BlendTerm::Destination, 0x40};
  characterShadow.state.output.depth = {Compare::GreaterEqual, false};
  characterShadow.state.output.write = {true, true, false};
  characterShadow.state.output.markTest = MarkTest::PassWhereSet;
  scene.materials = {flat, glass, carShell, wrapped, mipped, Material{}, emptyLayer, addLayer, skyAddedColour, baseHalf, baseFull, reflected, characterShadow};
  scene.shadowMaterial = MaterialId{kShadowMaterial};

  const auto level = [](std::uint32_t w, std::uint32_t h, std::vector<std::uint32_t> texels) { return SceneTextureLevel{w, h, std::move(texels)}; };
  SceneTexture halfClear, four, mips, paint, empty, glow, facadeHalf, facadeFull, panorama;
  halfClear.levels.push_back(level(2, 1, {0xFF0000FFu /* red, opaque */, 0x80FF0000u /* blue, half */}));
  four.levels.push_back(level(4, 1, {0xFF0000FFu /* red */, 0xFF00FF00u /* green */, 0xFFFF0000u /* blue */, 0xFFFFFFFFu /* white */}));
  mips.levels.push_back(level(2, 2, {0xFF0000FFu, 0xFF0000FFu, 0xFF0000FFu, 0xFF0000FFu}));  // red
  mips.levels.push_back(level(1, 1, {0xFF00FF00u}));                                           // green
  paint.levels.push_back(level(1, 1, {0xFFD9591Au}));  // (26, 89, 217): the paint (0.10, 0.35, 0.85)
  empty.levels.push_back(level(1, 1, {0x00000000u}));
  glow.levels.push_back(level(1, 1, {0x804D4D4Du}));  // alpha 0.5, grey 0.30
  facadeHalf.levels.push_back(level(1, 1, {0x8000FF00u}));   // green, alpha 0x80 of 255: 0.5, below one: the glass
  facadeFull.levels.push_back(level(1, 1, {0xFF00FF00u}));   // green, opaque: no glass
  panorama.levels.push_back(level(2, 1, {0x800000FFu /* red, half */, 0x80FF0000u /* blue, half */}));
  scene.textures = {halfClear, four, mips, paint, empty, glow, facadeHalf, facadeFull, panorama};

  const auto draws = [](std::uint32_t mesh, std::vector<MeshItem> items) {
    MeshDraws d;
    d.mesh = MeshId{mesh};
    d.items = std::move(items);
    return d;
  };
  MeshItem redrawOfHalf{24, 6, MaterialId{kGlassMaterial}}, redrawOfFull{30, 6, MaterialId{kGlassMaterial}};
  redrawOfHalf.glass = redrawOfFull.glass = true;
  redrawOfHalf.glassPoint[2] = -100.0f;   // behind the camera: the yaw is half a turn, so the picture is shifted by half its width
  redrawOfFull.glassPoint[2] = 100.0f;
  scene.courseBlocks.push_back({draws(0, {{0, 6, MaterialId{kFlat}}, {6, 6, MaterialId{kFlat}}, {12, 6, MaterialId{kBaseHalf}}, {18, 6, MaterialId{kBaseFull}}, redrawOfHalf, redrawOfFull}),
                                draws(1, {{0, 6, MaterialId{kGlass}}, {6, 6, MaterialId{kWrapped}}, {12, 6, MaterialId{kMipped}}})});
  scene.sky.push_back(draws(2, {{0, 6, MaterialId{kFlat}}}));   // the clouds' place: record 0
  scene.sky.push_back(draws(2, {}));                             // record 1, the gradient: none here
  scene.sky.push_back(draws(5, {{0, 6, MaterialId{kSkyAdded}}}));
  SceneCar raceCar;
  raceCar.levels[4].push_back({CarFrame::Car, 0, draws(3, {{0, 3, MaterialId{kCarShell}}, {0, 3, MaterialId{kCarEmptyLayer}}, {0, 3, MaterialId{kCarAddLayer}}}), SceneCarPartKind::Plain, {}});
  raceCar.shadow = draws(4, {{0, 108, MaterialId{kShadowMaterial}}});   // three prisms of 36 indices
  scene.cars.push_back(raceCar);
  return scene;
}

// The facts are on the heap: a ViewFacts is some 85 KB (the scenery objects' share is 38 KB) and a test holds several.
std::unique_ptr<view::ViewFacts> makeFacts(float cameraX, bool foggy) {
  auto owned = std::make_unique<view::ViewFacts>();
  view::ViewFacts& f = *owned;
  f.camera.pose = kamata::core::identity();
  f.camera.pose.row[3] = {cameraX, 0.0f, 0.0f, 1.0f};
  f.camera.verticalFieldOfView = 1.0f;
  f.camera.horizontalFieldOfView = 2.0f * std::atan(std::tan(0.5f) * 597.0f / 448.0f);   // at the test's square picture the horizontal focal length equals the vertical (the reference aspect's widening undone)
  f.camera.nearDistance = 1.0f;
  f.camera.farDistance = 1000.0f;
  f.camera.cut = 1;
  f.course.blockCount = 1;
  f.course.blocks[0] = {0, 0};
  f.light.count = 1;
  f.light.directional[0] = {{0.0f, -1.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.5f}};  // from above
  f.light.ambient = {0.25f, 0.25f, 0.25f};
  if (foggy) f.fog = {5.0f, 15.0f, {1.0f, 0.0f, 1.0f}, 5.0f};   // the ramp starts at 5 (the facts' rampStart) and ends at 15
  f.carCount = 1;
  f.cars[0].pose = kamata::core::identity();
  f.cars[0].pose.row[3] = {0.0f, 1.5f, 6.0f, 1.0f};  // below the camera's axis, in front of the wall
  f.cars[0].detail = 4;                               // the shell alone
  for (kamata::view::WheelFacts& wheel : f.cars[0].wheels) wheel.anchor.y = kamata::render::detail::kShadowLift;   // the footprint then lies on the car's own plane y = 1.5
  f.cars[0].visible = true;
  f.cars[0].cut = 1;
  return owned;
}

// A frame built and kept on the heap: the result holds the facts the frame drew (some 85 KB) and a test holds several, which the default 1 MB stack does not (under the sanitiser, every temporary has its own slot).
std::unique_ptr<kamata::core::Outcome<kamata::render::FrameResult>> built(const kamata::render::FrameInputs& inputs, const kamata::render::FrameHistory& history, const kamata::render::Settings& settings, const kamata::render::Scene& scene) {
  return std::make_unique<kamata::core::Outcome<kamata::render::FrameResult>>(kamata::render::buildFrame(inputs, history, settings, scene));
}

const std::uint8_t* pixel(const std::vector<std::uint8_t>& image, std::uint32_t x, std::uint32_t y) { return image.data() + 4 * (std::size_t{y} * kSize + x); }

bool near(int a, int b, int tolerance) { return std::abs(a - b) <= tolerance; }

bool nearColour(const std::uint8_t* p, int r, int g, int b, int tolerance = 3) { return near(p[0], r, tolerance) && near(p[1], g, tolerance) && near(p[2], b, tolerance); }

float motionX(const std::vector<std::uint8_t>& motion, std::uint32_t x, std::uint32_t y) {
  std::uint16_t half;
  std::memcpy(&half, motion.data() + 4 * (std::size_t{y} * kSize + x), 2);
  return halfToFloat(half);
}

// Draws one stream into the targets and waits for it.
bool draw(rhi::Device& device, Executor& executor, const CommandStream& stream, const SceneTargets& targets, unsigned slot) {
  const auto fence = kamata::tool::submitStream(device, executor, stream, targets, slot);
  if (!fence.ok()) {
    std::printf("    submitStream: %s\n", fence.error.c_str());
    return false;
  }
  device.wait(fence.value);
  return true;
}

// K10 deck pacing: the stream drawn in the lists of `parts` (each submitted as soon as it is recorded), and waited for.
bool drawInParts(rhi::Device& device, Executor& executor, const CommandStream& stream, const SceneTargets& targets, unsigned slot, const std::vector<ScenePart>& parts) {
  if (auto s = executor.beginFrame(stream, targets, slot); !s.ok()) {
    std::printf("    beginFrame: %s\n", s.error.c_str());
    return false;
  }
  std::uint64_t fence = 0;
  for (const ScenePart& part : parts) {
    rhi::CommandList* cl = device.begin();
    const auto s = executor.recordPart(*cl, stream, targets, slot, part);
    fence = device.submit(cl);
    if (!s.ok()) {
      std::printf("    recordPart: %s\n", s.error.c_str());
      return false;
    }
  }
  device.wait(fence);
  return true;
}

// The picture of `stream` is the same drawn in one list and in `wanted` parts (cut at equal shares of the draws, however few: `planSceneParts` with a part of one weight), colour, motion vectors and reactive mask, byte
// for byte; the plan covers the draws once and in order. The depth is made attached or readable across the cuts by the debug layer's own checks of the barriers.
void checkPartsMatch(rhi::Device& device, Executor& executor, const CommandStream& stream, const SceneTargets& targets, unsigned slot, unsigned wanted) {
  CHECK(draw(device, executor, stream, targets, slot));
  const std::vector<std::uint8_t> colour = readColourRgba8(device, *targets.colour), motion = readTexture(device, *targets.motion), reactive = readTexture(device, *targets.reactive);
  const std::vector<ScenePart> parts = planSceneParts(stream, wanted, 1);
  std::uint64_t weight = 0;
  for (const ScenePart& part : parts) weight += weightOfPart(stream, part);
  CHECK(weight == weightOfPart(stream, wholeScene()) && parts.front().first() && parts.back().last());
  CHECK(wanted < 2 || parts.size() > 1);   // a stream of these draws is cut: the check below goes through the parts' path
  CHECK(drawInParts(device, executor, stream, targets, slot, parts));
  CHECK(readColourRgba8(device, *targets.colour) == colour && readTexture(device, *targets.motion) == motion && readTexture(device, *targets.reactive) == reactive);
}

// K10 deck pacing, through `FrameRecorder` (the post passes, the fences): a recorder drawing in 3 lists (a part of weight 1, so a stream of a few draws is cut) gives the same output as one that draws in one list, frame
// after frame (the resolve's history follows); the post passes are in the last list (the output is whole and in its final use); the picture's first list has a fence of its own, before the frame's; and a frame that fails
// after its parts were submitted (a mirrored picture, refused after the scene was recorded) leaves the recorder usable: the slot waits for the last list that was submitted and the next frame draws as the other recorder's does.
void checkRecorderParts(rhi::Device& device, const Scene& scene, const CommandStream& first, const CommandStream& second) {
  kamata::assets::HudSheet sheet;
  sheet.width = sheet.height = 1;
  sheet.rgba = {255, 255, 255, 255};
  const std::vector<kamata::assets::HudSheet> sheets = {sheet};
  const kamata::core::CounterClock clock;
  rhi::TextureDesc desc;
  desc.fmt = rhi::Format::RGBA8Unorm;
  desc.w = desc.h = kSize;
  desc.usage = rhi::UseRenderTarget | rhi::UseCopySrc;
  desc.name = "recorder parts target";
  const std::shared_ptr<rhi::Texture> outOne = device.createTexture(desc), outParts = device.createTexture(desc);
  kamata::render::FrameRecorder one(device, scene, sheets, kSize, kSize, clock, kamata::render::AntiAliasing::Taa), parts(device, scene, sheets, kSize, kSize, clock, kamata::render::AntiAliasing::Taa);
  parts.setSceneParts(3, 1);   // (one: the recorder's own default)
  const auto draw = [&](kamata::render::FrameRecorder& recorder, rhi::Texture& target, const CommandStream& stream) {
    auto fence = recorder.record(stream, target, rhi::UseCopySrc);
    device.flush();
    return fence;
  };
  const auto same = [&] { return readTexture(device, *outOne) == readTexture(device, *outParts); };
  const auto a = draw(one, *outOne, first), b = draw(parts, *outParts, first);
  CHECK(a.ok() && b.ok() && same());
  CHECK(one.lastTimes().firstFence == a.value && parts.lastTimes().firstFence != 0 && parts.lastTimes().firstFence < b.value && b.value > a.value - 1);   // the first list is before the last: a fence of its own
  CHECK(readTexture(device, *outParts) != std::vector<std::uint8_t>(std::size_t{kSize} * kSize * 4, 0));      // the post passes ran: the output holds the picture
  CommandStream mirrored = first;
  mirrored.mirrored = true;
  CHECK(!draw(one, *outOne, mirrored).ok() && !draw(parts, *outParts, mirrored).ok());   // refused after the scene's parts were recorded and submitted
  const auto c = draw(one, *outOne, second), d = draw(parts, *outParts, second);
  CHECK(c.ok() && d.ok() && same());
  CHECK(parts.lastTimes().firstFence != 0 && parts.lastTimes().firstFence < d.value);

  // K10 cinematic parts: a picture with a pre-grade layer (the cinematic's effects) and a fade draws the layer in a list of its own first, in one list or in parts, and is the same picture either way; the layer is in it
  // (a fresh recorder's first picture of the stream without the layer differs), and the early list's fence is the picture's first, before the last.
  CommandStream effects = second;
  Quad2d quad;
  quad.x = 8.0f;
  quad.y = 8.0f;
  quad.width = 240.0f;
  quad.height = 200.0f;
  quad.colour = {1.0f, 0.0f, 0.0f, 0.6f};
  effects.preGradeLayer.quads.push_back(quad);
  effects.fades.colour[0] = {0.0f, 0.0f, 0.0f, 0.25f};
  const std::shared_ptr<rhi::Texture> outBare = device.createTexture(desc), outEarlyOne = device.createTexture(desc), outEarlyParts = device.createTexture(desc);
  kamata::render::FrameRecorder bare(device, scene, sheets, kSize, kSize, clock, kamata::render::AntiAliasing::Taa), earlyOne(device, scene, sheets, kSize, kSize, clock, kamata::render::AntiAliasing::Taa),
      earlyParts(device, scene, sheets, kSize, kSize, clock, kamata::render::AntiAliasing::Taa);
  earlyParts.setSceneParts(3, 1);
  const auto bareFence = draw(bare, *outBare, second), oneFence = draw(earlyOne, *outEarlyOne, effects), partsFence = draw(earlyParts, *outEarlyParts, effects);
  CHECK(bareFence.ok() && oneFence.ok() && partsFence.ok());
  CHECK(readTexture(device, *outEarlyOne) == readTexture(device, *outEarlyParts) && readTexture(device, *outEarlyOne) != readTexture(device, *outBare));
  CHECK(earlyOne.lastTimes().firstFence != 0 && earlyOne.lastTimes().firstFence < oneFence.value);        // the pre-grade layer's list, then the picture's one list
  CHECK(earlyParts.lastTimes().firstFence != 0 && earlyParts.lastTimes().firstFence < partsFence.value);   // the early list, then the parts
  CHECK(bare.lastTimes().firstFence == bareFence.value);   // no layer: one list, as before
}

// The pictures of the first frame (a still camera, fog off): every surface of the scene.
void checkStillPicture(const std::vector<std::uint8_t>& image) {
  // The wall ahead is green where no nearer thing is; the sky is blue outside it; the nearer quad is red on its left half (opaque texels) and, on its
  // right half, blue at half over the wall's green (a texel that fails the alpha test).
  CHECK(nearColour(pixel(image, 32, 20), 0, 255, 0));        // above the small quad, on the wall
  CHECK(nearColour(pixel(image, 4, 4), 0, 0, 255));          // the corner: the sky
  CHECK(nearColour(pixel(image, 60, 4), 128, 128, 255, 2));   // the top right: the sky with the third record added, colour 0.502 (Over255) as it is
  CHECK(nearColour(pixel(image, 29, 30), 255, 0, 0));        // left of centre: opaque red texel
  CHECK(nearColour(pixel(image, 35, 30), 0, 128, 128, 4));   // right of centre: half blue over green
  // A texture of four texels with u running twice over it, repeating along u and clamped along v: red at the start; a second time round at a
  // fraction of 0.29 it is the second texel (green), where a clamp would give the last (white).
  CHECK(nearColour(pixel(image, 41, 32), 255, 0, 0));
  CHECK(nearColour(pixel(image, 45, 32), 0, 255, 0));
  // The level of detail: a bias far past the first level puts a mip-mapped surface on its second level (green; the first is red).
  CHECK(nearColour(pixel(image, 19, 32), 0, 255, 0));
  // The car's shell (its texture, the paint (0.10, 0.35, 0.85), under the light from above): the texel times the ambient plus the light, since its normal faces the light. A layer
  // of empty texels drawn over it (alpha 0) leaves it alone, and a layer of grey 0.30 at alpha 0.5 adds 0.15 to every channel (the game's layers of paint and its lamps).
  CHECK(nearColour(pixel(image, 32, 52), static_cast<int>(255 * (0.10f * 0.75f + 0.15f) + 0.5f), static_cast<int>(255 * (0.35f * 0.75f + 0.15f) + 0.5f), static_cast<int>(255 * (0.85f * 0.75f + 0.15f) + 0.5f), 4));
  // The window glass: the facade of alpha 0.5 leaves the mark clear, so the redraw's picture (two texels, red and blue at alpha 0.5, shifted by half its width along u: the left of the
  // quad is the second texel) blends over the facade's green; the facade of alpha one has the mark set and shows no glass.
  CHECK(nearColour(pixel(image, 1, 30), 0, 128, 128, 4));    // blue at half over green
  CHECK(nearColour(pixel(image, 4, 30), 128, 128, 0, 4));    // red at half over green
  CHECK(nearColour(pixel(image, 9, 30), 0, 255, 0));          // the opaque facade: untouched
  // The shadow's volume (two prisms that overlap between x 2.0 and 2.6) darkens the road inside them, which lies 0.3 below their cap: half of the way to black (the game's flat black of
  // alpha 0x40 under ALPHA 0x44), once where the prisms overlap (a second darkening would leave a quarter) and not at all where no prism is.
  CHECK(nearColour(pixel(image, 3, 50), 255, 255, 255));    // road, left of every prism
  CHECK(nearColour(pixel(image, 11, 50), 255, 255, 255));   // road under a prism that ends above it (x -2.0): the back faces take the front faces' count off again, nothing is left
  CHECK(nearColour(pixel(image, 47, 50), 128, 128, 128, 4));   // the first prism alone (x 1.5 on the road)
  CHECK(nearColour(pixel(image, 55, 50), 128, 128, 128, 4));   // both (x 2.3)
  CHECK(nearColour(pixel(image, 62, 50), 128, 128, 128, 4));   // the second alone (x 3.0)
}

// The turntable sweep (`PassKind::TurntableSweep`, docs/behaviour/menus/status_report.md, "The turntable sweep") over the still picture, with an executor of its own over the scene plus the sweep's picture, material and a quad 9 units ahead (x -2 to 2,
// y -2.6 to 0.5: over the wall, behind the red quad at 8). The picture is four black texels, alpha 97 (0x80 is one), 97, 0 and 0, read with the sweep's material (decal, clamped, linear, source over, depth greater or equal, not written);
// its coordinate is u = (world . row0) + 0.5 from the second matrix's columns:
//   - u = x / 4 + 0.5 (0 to 1 across the quad): the left of the quad reads alpha 97 and leaves the wall's green at 1 - 97/128 = 0.242 of itself (62), the right reads alpha 0 and leaves it as it was;
//   - u = 10 x + 0.5 (-19.5 to 20.5): clamped to the picture's edges, the same two sides;
//   - u = 10^6 x + 0.5: held to -10000 and 10000 (the program's MAX and MINI) and clamped: the same again;
//   - the red and the mip-mapped quads in front of the sweep's (depth greater or equal fails) and every pixel outside the sweep's quad are as they were.
void checkTurntableSweep(rhi::Device& device, const Scene& base, const CommandStream& still, const SceneTargets& targets, const std::vector<std::uint8_t>& image) {
  Scene scene = base;
  const float white[4] = {1, 1, 1, 1};
  SceneMesh quad;
  addQuad(quad, -2.0f, -2.6f, 2.0f, 0.5f, 9.0f, white);
  const auto mesh = static_cast<std::uint32_t>(scene.meshes.size());
  scene.meshes.push_back(quad);
  SceneTexture picture;
  picture.levels.push_back(SceneTextureLevel{4, 1, {0xC1000000u, 0xC1000000u, 0x00000000u, 0x00000000u}});   // black; alpha 97 of 0x80 expanded to 193 of 255
  const auto texture = static_cast<std::uint32_t>(scene.textures.size());
  scene.textures.push_back(picture);
  const auto material = static_cast<std::uint32_t>(scene.materials.size());
  scene.materials.push_back(kamata::render::detail::turntableSweepMaterial(TextureId{texture}));   // the scene's own sweep material
  Executor executor(device, scene, 1);
  for (const float scale : {0.25f, 10.0f, 1.0e6f}) {
    CommandStream stream = still;
    kamata::core::Mat4 second = kamata::core::identity();
    second.row[0].x = scale;
    stream.constants.push_back(kamata::render::detail::turntableSweepConstants(second));
    stream.transforms.push_back({kamata::core::identity(), kamata::core::identity()});
    Draw d;
    d.mesh = MeshId{mesh};
    d.indexCount = 6;
    d.material = MaterialId{material};
    d.transform = static_cast<std::uint32_t>(stream.transforms.size() - 1);
    d.constants = static_cast<std::uint32_t>(stream.constants.size() - 1);
    stream.draws[static_cast<std::size_t>(PassKind::TurntableSweep)].push_back(d);
    CHECK(draw(device, executor, stream, targets, 0));
    const std::vector<std::uint8_t> swept = readColourRgba8(device, *targets.colour);
    CHECK(nearColour(pixel(image, 22, 20), 0, 255, 0) && nearColour(pixel(image, 42, 20), 0, 255, 0));   // the wall under the quad, before
    CHECK(nearColour(pixel(swept, 22, 20), 0, 62, 0));    // alpha 97: 0.242 of the green
    CHECK(nearColour(pixel(swept, 42, 20), 0, 255, 0));   // alpha 0: as it was
    CHECK(std::memcmp(pixel(swept, 29, 30), pixel(image, 29, 30), 4) == 0);   // the red quad, nearer than the sweep's: as it was
    CHECK(std::memcmp(pixel(swept, 22, 30), pixel(image, 22, 30), 4) == 0);   // and the mip-mapped quad left of it
    std::size_t outside = 0;
    for (std::uint32_t y = 0; y < kSize; ++y) {
      for (std::uint32_t x = 0; x < kSize; ++x) {
        if (x >= 18 && x < 47 && y >= 14 && y < 37) continue;   // the sweep quad's screen box with a pixel to spare
        outside += std::memcmp(pixel(swept, x, y), pixel(image, x, y), 4) != 0 ? 1 : 0;
      }
    }
    CHECK(outside == 0);
  }
  device.flush();
}

// One adapter: three frames (still, moved, fogged) through the frontend and the executor, and the pictures and targets checked.
// `stencilRef`: what the device says of the pixel shader's stencil reference (K10 draw steps): Auto is the adapter's report; On makes the executor try the one-step band pairs whatever the adapter says, which a driver that
// refuses the pipeline (the NVIDIA one) must meet with the fallback to the pairs, the picture the same.
// The scene with two more window facades under the first two (K13 performance round 6, `makeItemSteps`), their picture two texels, opaque on the left and of alpha 0.5 on the right, read nearest:
//   - one quad (x -5.5 to -4.5): its left half is of the high band and its right half of the low one, so the item's steps draw it whole and then clear the mark of the low pixels (`PlannedStep::markOnly`);
//   - (a strip of an opaque material that writes no alpha is under them: the solid draw)
//   - two quads over each other in one plane, one item (x -4.5 to -3.5): the first grey with the picture mirrored (low on the left), the second white (high on the left). The left pixels are a low pixel under a high
//     one at the same depth: the band pair leaves the grey low pixel and no mark, and the item's steps keep its pair (`itemOverlapsItselfInPlane`).
// Each is drawn again with the reflection picture, which shows where the mark is clear.
Scene makeMarkScene() {
  Scene scene = makeScene();
  SceneTexture mixed;
  mixed.levels.push_back({2, 1, {0xFF00FF00u /* green, opaque */, 0x8000FF00u /* green, alpha 0.5 */}});
  const auto mixedTexture = static_cast<std::uint32_t>(scene.textures.size());
  scene.textures.push_back(mixed);
  kamata::assets::geometry::Material facade;
  facade.primitive.textured = true;
  Material base = convertRedrawnCourseMaterial(facade, {TextureId{mixedTexture}, false}).value;
  base.magnify = base.minify = Filter::Nearest;
  const auto baseMaterial = static_cast<std::uint32_t>(scene.materials.size());
  scene.materials.push_back(base);
  SceneMesh& wall = scene.meshes[0];
  const float white[4] = {1, 1, 1, 1}, grey[4] = {0.5f, 0.5f, 0.5f, 1};
  const auto firstIndex = [&wall] { return static_cast<std::uint32_t>(wall.indices.size()); };
  std::vector<MeshItem>& items = scene.courseBlocks[0][0].items;
  const std::uint32_t single = firstIndex();
  addQuad(wall, -5.5f, 0.7f, -4.5f, 1.7f, 10, white);
  const std::uint32_t pair = firstIndex();
  const std::uint32_t mirrored = addQuad(wall, -4.5f, 0.7f, -3.5f, 1.7f, 10, grey);
  for (std::uint32_t k = 0; k < 4; ++k) wall.vertices[mirrored + k].uv[0] = 1.0f - wall.vertices[mirrored + k].uv[0];
  addQuad(wall, -4.5f, 0.7f, -3.5f, 1.7f, 10, white);
  const std::uint32_t redraws = firstIndex();
  addQuad(wall, -5.5f, 0.7f, -4.5f, 1.7f, 10, white);
  addQuad(wall, -4.5f, 0.7f, -3.5f, 1.7f, 10, white);
  items.push_back({single, 6, MaterialId{baseMaterial}});
  items.push_back({pair, 12, MaterialId{baseMaterial}});
  for (const std::uint32_t first : {redraws, redraws + 6}) {
    MeshItem redraw{first, 6, MaterialId{kGlassMaterial}};
    redraw.glass = true;
    redraw.glassPoint[2] = 100.0f;
    items.push_back(redraw);
  }
  // A strip under them of a material that leaves the picture's alpha alone, its picture opaque: its item's steps draw it with all four channels written (`makeStatePipeline`'s `solid`), the alpha the picture had.
  Material strip = textured(1);
  strip.state.output.write.alpha = false;
  const std::uint32_t stripIndex = firstIndex();
  addQuad(wall, -5.5f, 1.9f, -3.5f, 2.4f, 10, white);
  items.push_back({stripIndex, 6, MaterialId{static_cast<std::uint32_t>(scene.materials.size())}});
  scene.materials.push_back(strip);
  return scene;
}

// One still of the supplied scene. Empty when it could not be drawn.
std::vector<std::uint8_t> stillPicture(rhi::Device& device, const Scene& scene) {
  Settings settings;
  settings.renderWidth = settings.renderHeight = kSize;
  settings.jitter = false;
  Executor executor(device, scene, 2);
  const SceneTargets targets = makeSceneTargets(device, kSize, kSize);
  Layer2d layer;
  const auto still = makeFacts(0.0f, false);
  const auto frame = built({*still, *still, 1.0f, 0, layer}, {}, settings, scene);
  if (!frame->ok() || !draw(device, executor, frame->value.stream, targets, 0)) return {};
  return readColourRgba8(device, *targets.colour);
}

// The top of the wall projects to row 14. A sun above it adds red across both sky and wall.
// With the same sun behind the wall the depth samples block the entire fan.
void checkSunVisibility(rhi::Device& device) {
  Scene scene = makeScene();
  scene.sun.enabled = true;
  scene.sun.colour = {1, 0, 0};
  scene.sun.position = {0, -4, 10};
  scene.haloMaterial = MaterialId{kFlat};
  const auto clear = stillPicture(device, scene);
  scene.sun.position[1] = -2;
  const auto hidden = stillPicture(device, scene);
  CHECK(clear.size() == std::size_t{4} * kSize * kSize && clear.size() == hidden.size());
  if (clear.size() != std::size_t{4} * kSize * kSize || clear.size() != hidden.size()) return;
  CHECK(pixel(clear, 32, 8)[0] > 30 && pixel(clear, 32, 20)[0] > 20);
  CHECK(nearColour(pixel(hidden, 32, 8), 0, 0, 255));
  CHECK(nearColour(pixel(hidden, 32, 20), 0, 255, 0));
}

// The items' own steps (`makeItemSteps`) leave the picture the materials' steps leave, the picture's alpha but for what a solid item writes over a window batch (none here), and the marks: a pixel of the low band has
// no mark after the item drawn whole and then marked (the glass shows), a pixel of the high band keeps it (no glass), and an item that overlaps itself in one plane ends as its band pair does. Until 2026-12-09 the
// picture was compared byte for byte with the general steps' (gone with the general shaders, the PC's A/B): it is now held by its hash on the two adapters it was equal on, every channel of every pixel.
void checkItemSteps(rhi::Device& device) {
  const std::vector<std::uint8_t> image = stillPicture(device, makeMarkScene());
  CHECK(image.size() == std::size_t{4} * kSize * kSize);
  if (image.size() != std::size_t{4} * kSize * kSize) return;
  checkStillPicture(image);                                    // the rest of the scene is as it was
  CHECK(nearColour(pixel(image, 1, 39), 0, 255, 0));           // the single quad's high half: the mark kept, no glass
  CHECK(nearColour(pixel(image, 4, 39), 0, 128, 128, 4));      // its low half: the mark cleared by the mark step, the glass (blue at half) over the green
  CHECK(nearColour(pixel(image, 7, 39), 128, 64, 0, 4));       // the pair's left: the grey low pixel under the white high one is what is left, with no mark: the glass (red at half) over half the green
  CHECK(nearColour(pixel(image, 10, 39), 0, 128, 128, 4));     // the pair's right: the white low pixel drawn last, the glass over it
  CHECK(nearColour(pixel(image, 1, 45), 255, 0, 0) && pixel(image, 1, 45)[3] == 255);   // the strip: its first texel, the picture's alpha as it was
  const std::uint64_t hash = kamata::core::fnv1a64(image.data(), image.size());
  // Held on the adapters it was taken on; any other prints that it is not compared (the per-adapter pins' convention: host_menu_pixel_pins.cmake, character_skin_pins.cmake) and is checked by the pixels above alone.
  if (device.adapterName() == "NVIDIA GeForce RTX 5070 Ti") {
    std::printf("    the items' steps: picture hash %016llx\n", static_cast<unsigned long long>(hash));
    CHECK(hash == 0x20bd91bace6feec6ULL);
  } else if (device.adapterName() == "Apple M3 Pro") {
    std::printf("    the items' steps: picture hash %016llx\n", static_cast<unsigned long long>(hash));
    CHECK(hash == 0x71e669b48b1cb82eULL);
  } else {
    std::printf("    the items' steps: unpinned on %s: %016llx (not compared)\n", device.adapterName().c_str(), static_cast<unsigned long long>(hash));
  }
}

// The scene with a car body part of three runs of eight triangles each in the car's own plane, drawn after the shell (K13 round 9, `makeCarSplits`): red of alpha one (x -1.5 to 0.25), green of alpha 0.75
// (-0.75 to 0.75) and blue of alpha one (-0.25 to 1.5), each over the one before at the same depth. Its material is the race's (source over, the race test, the alpha written): the passing high band draws the
// red and the blue, the low band then the green over both. A device that splits car items draws the red and the blue solid in the high band's step and must leave the same picture.
Scene makeSplitScene() {
  Scene scene = makeScene();
  SceneMesh body;
  const auto run = [&body](float x0, float x1, float r, float g, float b, float alpha) {
    for (int slice = 0; slice < 4; ++slice) {   // four quads along z: eight triangles
      const float z0 = -3.0f + 0.75f * static_cast<float>(slice), z1 = z0 + 0.75f;
      const auto base = static_cast<std::uint32_t>(body.vertices.size());
      for (const auto& c : {std::array<float, 2>{x0, z0}, std::array<float, 2>{x1, z0}, std::array<float, 2>{x0, z1}, std::array<float, 2>{x1, z1}}) {
        SceneVertex v;
        v.position[0] = c[0];
        v.position[2] = c[1];
        v.normal[1] = -1.0f;
        v.colour[0] = r;
        v.colour[1] = g;
        v.colour[2] = b;
        v.colour[3] = alpha;
        body.vertices.push_back(v);
      }
      for (const std::uint32_t i : {0u, 1u, 2u, 2u, 1u, 3u}) body.indices.push_back(base + i);
    }
  };
  run(-1.5f, 0.25f, 1.0f, 0.0f, 0.0f, 1.0f);
  run(-0.75f, 0.75f, 0.0f, 1.0f, 0.0f, 0.75f);
  run(-0.25f, 1.5f, 0.0f, 0.0f, 1.0f, 1.0f);
  const auto mesh = MeshId{static_cast<std::uint32_t>(scene.meshes.size())};
  scene.meshes.push_back(body);
  Material paint;
  paint.state.output.blend = behaviour::kSourceOver;
  paint.state.output.alphaTest = behaviour::kRaceTest;
  const auto material = MaterialId{static_cast<std::uint32_t>(scene.materials.size())};
  scene.materials.push_back(paint);
  MeshDraws draws;
  draws.mesh = mesh;
  draws.items = {{0, 72, material}};
  scene.cars[0].levels[4].push_back({CarFrame::Car, 0, draws, SceneCarPartKind::Plain, {}});
  return scene;
}

// The picture of `makeSplitScene` on the built backend's device, splitting car items or not (`DeviceOptions::carSplit`: either backend does when asked). `split`: the device did, `pipelines` the executor's count.
std::vector<std::uint8_t> splitPicture(std::size_t adapter, bool carSplit, bool& split, std::size_t& pipelines) {
  rhi::DeviceOptions options;
  options.adapter = std::to_string(adapter);
  options.debug = true;
  options.carSplit = carSplit;
  const std::unique_ptr<rhi::Device> device = rhi::Device::create(rhi::builtBackend(), options);
  split = device->caps().splitCarItems;
  const Scene scene = makeSplitScene();
  Settings settings;
  settings.renderWidth = settings.renderHeight = kSize;
  settings.jitter = false;
  Executor executor(*device, scene, 2);
  pipelines = executor.pipelineCount();
  const SceneTargets targets = makeSceneTargets(*device, kSize, kSize);
  Layer2d layer;
  const auto still = makeFacts(0.0f, false);
  const auto frame = built({*still, *still, 1.0f, 0, layer}, {}, settings, scene);
  if (!frame->ok() || !draw(*device, executor, frame->value.stream, targets, 0)) return {};
  return readColourRgba8(*device, *targets.colour);
}

// The car bodies split by triangle (`makeCarSplits`, `forEachSplitDraw`, docs/behaviour/render-execute.md 2.3) leave the picture the material's steps leave, every channel of every pixel; the split device made the
// solid runs' pipeline (one more), so the item was split; and the green run shows over the red and the blue.
void checkCarSplit(std::size_t adapter) {
  bool split = false, plainSplit = false;
  std::size_t pipelines = 0, plainPipelines = 0;
  const std::vector<std::uint8_t> plain = splitPicture(adapter, false, plainSplit, plainPipelines);
  CHECK(plain.size() == std::size_t{4} * kSize * kSize && !plainSplit);
  if (plain.size() != std::size_t{4} * kSize * kSize) return;
  std::size_t green = 0;
  for (std::size_t i = 0; i < plain.size(); i += 4) green += plain[i + 1] > 96 && plain[i] < 96 && plain[i + 2] < 96 ? 1 : 0;
  CHECK(green > 0);   // the low band's run is seen
  const std::vector<std::uint8_t> image = splitPicture(adapter, true, split, pipelines);
  CHECK(split);   // asked for: every backend splits (Direct3D 12 too, though not by default)
  if (!split) return;
  CHECK(pipelines == plainPipelines + 1);   // the solid runs' pipeline: the item was split
  CHECK(image == plain);
  std::printf("    the car split: the picture is the unsplit one's %s\n", image == plain ? "byte for byte" : "NOT");
}

int runOn(std::size_t adapter, rhi::ShaderStencilRef stencilRef) {
  rhi::DeviceOptions options;
  options.adapter = std::to_string(adapter);
  options.debug = stencilRef != rhi::ShaderStencilRef::On;   // (the debug layer reports a refused shader as an error of its own at the next submit, before the fallback could meet the driver's refusal of the pipeline)
  options.shaderStencilRef = stencilRef;
  std::unique_ptr<rhi::Device> device;
  try {
    device = rhi::Device::create(rhi::builtBackend(), options);
  } catch (const rhi::Error& e) {
    const bool unsupported = e.code == rhi::kUnsupportedAdapter;
    std::printf("  %s: %s\n", unsupported ? "SKIP" : "ERROR", e.what());
    return unsupported ? 77 : 1;
  }
  std::printf("  %s (stencil reference from the shader: %s)\n", device->adapterName().c_str(), stencilRef == rhi::ShaderStencilRef::On ? "forced on" : "as the adapter reports");
  const int failuresBefore = g_failures;
  try {
    const Scene scene = makeScene();
    Settings settings;
    settings.renderWidth = settings.renderHeight = kSize;
    settings.jitter = false;
    Executor executor(*device, scene, 2);
    std::printf("    the adapter says %s, the scene is drawn %s\n", device->caps().shaderStencilRef ? "yes" : "no", executor.stencilFromShader() ? "with the reference from the shader" : "with the band pairs");
    CHECK(!executor.stencilFromShader() || device->caps().shaderStencilRef);   // never without the device's word
    const SceneTargets targets = makeSceneTargets(*device, kSize, kSize);
    // 13 + 1 (the halos' and the glares' steps have a pixel shader each: two pipelines where the general shader, gone 2026-12-09, had one) + 9 (the world's build of the materials' nine states: this scene's
    // materials are all drawn by world passes) + 1 (the plain state is drawn by the world's two builds: the one for a material whose two axes both repeat or both clamp, `simpleWraps`, and the other)
    // + 3 (the items' own, `makeItemSteps`: the plain state's one band with no discard, in each of the two builds (every item here is of one band), and the window glass's redraw with its test settled (its texels are all above zero))
    const std::size_t expectedPipelines = 13 + 1 + 9 + 1 + 3;
    CHECK(executor.pipelineCount() == expectedPipelines && executor.frameSlots() == 2);   // the halos' and glares' one (additive, no depth attached), the shadows' three (front faces, back faces, darkening), the window glass's (the facades' state is the plain one's), the character shadow's and the materials' distinct states: plain, the course's blend (passing and failing), the car layer's (the same two, writing the alpha), the added layer, the sky's added piece

    Layer2d layer;
    const auto still = makeFacts(0.0f, false);
    auto first = built({*still, *still, 1.0f, 0, layer}, {}, settings, scene);
    CHECK(first->ok());
    if (!first->ok()) return 1;
    CHECK(draw(*device, executor, first->value.stream, targets, 0));
    const std::vector<std::uint8_t> image = readColourRgba8(*device, *targets.colour);
    const std::uint64_t imageHash = kamata::core::fnv1a64(image.data(), image.size());
    std::printf("    frame 1 image hash %016llx\n", static_cast<unsigned long long>(imageHash));
    // The stored hash of the still frame (BASELINES "K3 R3 slice 3", re-measured for K9 on main 3f10ee67 and on k9/gate): K9's "off is byte-identical" check. It is the rasteriser of this adapter's, not an
    // adapter-neutral value, so it is held only on the adapter it was taken on; other adapters print theirs and are checked by checkStillPicture's arithmetic alone.
    if (device->adapterName() == "NVIDIA GeForce RTX 5070 Ti") CHECK(imageHash == 0x23d11b6e7408227cULL);
    // The Apple M3 Pro (K13 slice 7): the hash this test prints on the Mac for both of its draws; the Mac draws the band-pair path (no `SV_StencilRef`) and the hash equals the band-pair picture printed on 2026-11-12 (likely the AMD iGPU's; the owner confirms on Windows) (BASELINES, 2026-11-12 row). Held on this adapter only.
    if (device->adapterName() == "Apple M3 Pro") CHECK(imageHash == 0x99ecf204c88e68a4ULL);
    checkStillPicture(image);
    for (const unsigned wanted : {2u, 3u, 5u, 64u}) checkPartsMatch(*device, executor, first->value.stream, targets, 1, wanted);   // K10: the same picture in more lists (the slot the next draw does not use)
    CHECK(draw(*device, executor, first->value.stream, targets, 0));

    // The scene copied a few bytes at a time (a slice of 4 KB for each submit, as a loader's wait does) and then swapped in draws the same picture as the whole copy; the scene in place is whole on the GPU once the GPU has
    // finished the copies (`sceneReady`).
    {
      StagedScene sliced(*device, scene);
      for (int slice = 0; slice < 200; ++slice) executor.uploadSlice(sliced, 4096);
      executor.replaceScene(sliced);
      device->flush();
      CHECK(executor.sceneReady());
      CHECK(draw(*device, executor, first->value.stream, targets, 0));
      CHECK(readColourRgba8(*device, *targets.colour) == image);
    }

    // The copies through a ring of the smallest room (twice the largest level, docs/status/k8/memory.md P5): the slices take what the ring has room for and never wait, the swap waits for the ring's room
    // slice by slice for what they left, and the picture is the whole copy's.
    {
      StagedScene ringed(*device, scene, 0);
      for (int slice = 0; slice < 3; ++slice) executor.uploadSlice(ringed, ~std::uint64_t{0});   // (no flush between: the ring fills and the slices after it record nothing of the textures)
      executor.replaceScene(ringed);
      CHECK(ringed.copiesSubmitted());
      device->flush();
      CHECK(executor.sceneReady());
      CHECK(draw(*device, executor, first->value.stream, targets, 0));
      CHECK(readColourRgba8(*device, *targets.colour) == image);
    }

    // Another scene put in place with no wait for the GPU (here the same scene, made away from the frames as a loader thread would): the same stream draws the same picture, and the executor keeps its slots and its
    // pipelines. The old scene is kept until the GPU is done with it (the frames after this one free it).
    {
      StagedScene staged(*device, scene);
      executor.replaceScene(staged);
      CHECK(executor.frameSlots() == 2 && executor.pipelineCount() == expectedPipelines);
      CHECK(draw(*device, executor, first->value.stream, targets, 1));
      CHECK(readColourRgba8(*device, *targets.colour) == image);
      CHECK(draw(*device, executor, first->value.stream, targets, 0));   // a frame later: the old scene is released by now
      CHECK(readColourRgba8(*device, *targets.colour) == image);
    }

    // The frame's own geometry (the effects' billboards): a red quad in the sparks pass and the same one in the smoke pass (the last of the scene's passes), nearer than the wall, covers the pixel at the middle; every
    // pixel outside it is as it was, which includes the car, drawn after the sparks pass with the scene's own buffers again.
    {
      CommandStream withEffect = first->value.stream;
      for (int corner = 0; corner < 4; ++corner) {
        SceneVertex v;
        v.position[0] = (corner & 1) != 0 ? 1.0f : -1.0f;
        v.position[1] = (corner & 2) != 0 ? 1.0f : -1.0f;
        v.position[2] = 5.0f;
        v.colour[0] = v.colour[3] = 1.0f;
        withEffect.effects.vertices.push_back(v);
      }
      withEffect.effects.indices = {0, 1, 2, 2, 1, 3};
      Draw quad;
      quad.mesh = kEffectMesh;
      quad.indexCount = 6;
      quad.material = MaterialId{kFlat};
      withEffect.draws[static_cast<std::size_t>(PassKind::Sparks)].push_back(quad);
      withEffect.draws[static_cast<std::size_t>(PassKind::Smoke)].push_back(quad);
      CHECK(draw(*device, executor, withEffect, targets, 0));
      for (const unsigned wanted : {2u, 64u}) checkPartsMatch(*device, executor, withEffect, targets, 0, wanted);   // the frame's own geometry bound again in each list
      const std::vector<std::uint8_t> withImage = readColourRgba8(*device, *targets.colour);
      CHECK(nearColour(pixel(withImage, 32, 20), 255, 0, 0));
      std::size_t differing = 0, inside = 0;
      for (std::uint32_t y = 0; y < kSize; ++y) {
        for (std::uint32_t x = 0; x < kSize; ++x) {
          const bool changed = std::memcmp(pixel(withImage, x, y), pixel(image, x, y), 4) != 0;
          if (x >= 16 && x < 48 && y >= 16 && y < 48) inside += changed ? 1 : 0;
          else differing += changed ? 1 : 0;
        }
      }
      CHECK(inside > 100 && differing == 0);
      // A draw whose range runs past the frame's own indices, or whose index names a missing vertex, is refused.
      CommandStream bad = withEffect;
      bad.draws[static_cast<std::size_t>(PassKind::Smoke)].back().indexCount = 12;
      CHECK(!kamata::tool::submitStream(*device, executor, bad, targets, 0).ok());
      bad = withEffect;
      bad.effects.indices[5] = 9;
      CHECK(!kamata::tool::submitStream(*device, executor, bad, targets, 0).ok());
      CHECK(draw(*device, executor, first->value.stream, targets, 0));   // the targets hold the still picture again for the checks that follow
    }

    // The cinematic's character shadow: two overlapping quads of the Character pass, nearer than the wall, darken the wall half way to black where they cover it, and once where both do (the mark the first leaves clear keeps
    // the second out: a second darkening would leave a quarter).
    {
      CommandStream shadowed = first->value.stream;
      const auto quad = [&](float left, float right) {   // the four slots' world positions, in the tick's table (one range of eight slots in all)
        for (int corner = 0; corner < 4; ++corner) {
          CharacterVertexGpu entry;
          entry.world[0] = (corner & 1) != 0 ? right : left;
          entry.world[1] = (corner & 2) != 0 ? -1.2f : -1.7f;
          entry.world[2] = 7.0f;
          shadowed.character.table.push_back(entry);
        }
      };
      quad(-1.5f, 0.5f);
      quad(-0.5f, 1.5f);
      shadowed.character.written = {{0, 8}};
      for (std::uint32_t first = 0; first < 2; ++first) {
        Draw part;
        part.mesh = scene.cinematic.character.geometry->mesh;
        part.firstIndex = 6 * first;
        part.indexCount = 6;
        part.material = MaterialId{kCharacterShadow};
        shadowed.draws[static_cast<std::size_t>(PassKind::Character)].push_back(part);
      }
      CHECK(draw(*device, executor, shadowed, targets, 0));
      for (const unsigned wanted : {2u, 3u, 64u}) checkPartsMatch(*device, executor, shadowed, targets, 0, wanted);   // the shadow volume's stencil steps and the character's table across the cuts
      const std::vector<std::uint8_t> shadowImage = readColourRgba8(*device, *targets.colour);
      CHECK(nearColour(pixel(shadowImage, 23, 20), 0, 128, 0, 4));   // the first quad alone
      CHECK(nearColour(pixel(shadowImage, 32, 20), 0, 128, 0, 4));   // both: darkened once
      CHECK(nearColour(pixel(shadowImage, 40, 20), 0, 128, 0, 4));   // the second alone
      CHECK(std::memcmp(pixel(shadowImage, 32, 12), pixel(image, 32, 12), 4) == 0);   // above them: as it was
      CHECK(draw(*device, executor, first->value.stream, targets, 0));   // the targets hold the still picture again for the checks that follow

      // The same two quads skinned on the GPU: a rigid part of eight vertices under identity matrices (the stream holds parts, not a table), through the skin pass the executor borrows. The picture is the table's.
      {
        CharacterSkinData data;
        data.slotCount = 8;
        const std::int16_t xs[2][4] = {{-15, 5, -15, 5}, {-5, 15, -5, 15}};   // (over ten: the quads' corners)
        for (int q = 0; q < 2; ++q) {
          for (int corner = 0; corner < 4; ++corner) {
            data.positions.push_back({xs[q][corner], static_cast<std::int16_t>((corner & 2) != 0 ? -12 : -17), 70});
            data.normals.push_back({0, 0, 4096});
          }
        }
        data.parts[0].vertexCount = 8;
        data.parts[0].runCount = 1;
        data.runs.push_back({0, 8, {static_cast<std::uint16_t>(kamata::assets::kCharacterRigidBone), 0, 0, 0}, false, false});
        CharacterSkinPass pass(*device, std::move(data), executor.frameSlots());
        executor.setCharacterSkin(&pass);
        CommandStream skinned = shadowed;
        skinned.character.table.clear();
        skinned.character.written.clear();
        CharacterSkinPart part;
        part.part = 0;
        part.positionScale = 0.1f;
        skinned.character.skinParts.push_back(part);
        skinned.character.matrices.skin.assign(kCharacterBones, kamata::core::identity());
        CHECK(pass.check(skinned.character).ok() && executor.check(skinned).ok());
        CHECK(draw(*device, executor, skinned, targets, 0));
        const std::vector<std::uint8_t> gpuImage = readColourRgba8(*device, *targets.colour);
        CHECK(nearColour(pixel(gpuImage, 23, 20), 0, 128, 0, 4) && nearColour(pixel(gpuImage, 32, 20), 0, 128, 0, 4) && nearColour(pixel(gpuImage, 40, 20), 0, 128, 0, 4));
        CHECK(std::memcmp(pixel(gpuImage, 32, 12), pixel(image, 32, 12), 4) == 0);
        CommandStream both = skinned;   // a table and parts together are refused, as is a part the pass has not
        both.character.table.resize(8);
        both.character.written = {{0, 8}};
        CHECK(!executor.check(both).ok());
        CommandStream noPass = skinned;
        skinned.character.skinParts[0].part = 99;
        CHECK(!executor.check(skinned).ok());
        executor.setCharacterSkin(nullptr);
        CHECK(!executor.check(noPass).ok());   // no pass: refused
        CHECK(draw(*device, executor, first->value.stream, targets, 0));
      }
    }

    // The halos and the glares (docs/behaviour/course-lamps.md): drawn without the depth attached, which they read as a texture (the executor ends the scene's pass around them and goes on with the depth after them: the
    // car and the other passes after them must be as they were).
    {
      const auto changedIn = [&](const std::vector<std::uint8_t>& other, std::uint32_t lo, std::uint32_t hi, std::size_t& inside, std::size_t& outside) {
        inside = outside = 0;
        for (std::uint32_t y = 0; y < kSize; ++y) {
          for (std::uint32_t x = 0; x < kSize; ++x) {
            const bool changed = std::memcmp(pixel(other, x, y), pixel(image, x, y), 4) != 0;
            (x >= lo && x < hi && y >= lo && y < hi ? inside : outside) += changed ? 1 : 0;
          }
        }
      };
      // A glare: a quad over the middle (clip x and y from -0.5 to 0.5) at the nearest depth is added over everything; at the far plane it fails the depth test everywhere (the sky is nearer) and adds nothing.
      for (const float depth : {1.0f, 0.0f}) {
        CommandStream glare = first->value.stream;
        for (int corner = 0; corner < 4; ++corner) {
          SceneVertex v;
          v.position[0] = (corner & 1) != 0 ? 0.5f : -0.5f;
          v.position[1] = (corner & 2) != 0 ? 0.5f : -0.5f;
          v.position[2] = depth;
          v.colour[3] = 1.0f;
          v.uv[0] = static_cast<float>(corner & 1);
          v.uv[1] = static_cast<float>((corner >> 1) & 1);
          glare.effects.vertices.push_back(v);
        }
        glare.effects.indices = {0, 1, 2, 2, 1, 3};
        Draw quad;
        quad.mesh = kEffectMesh;
        quad.indexCount = 6;
        quad.material = MaterialId{kWrapped};
        glare.draws[static_cast<std::size_t>(PassKind::CourseHalo3)].push_back(quad);
        CHECK(draw(*device, executor, glare, targets, 0));
        std::size_t inside = 0, outside = 0;
        changedIn(readColourRgba8(*device, *targets.colour), 16, 48, inside, outside);
        CHECK(outside == 0 && (depth > 0.5f ? inside > 0 : inside == 0));
        for (const unsigned wanted : {2u, 64u}) checkPartsMatch(*device, executor, glare, targets, 0, wanted);   // the depth is a texture for the glare's pass and attached again after it, across the cuts
      }
      // A lamp 68 units ahead: its disc (64 units nearer than it, 4 units from the camera) is in front of everything and its halo adds light round the middle; 700 units ahead the disc is behind the sky and the wall, no pixel passes, and the
      // halo, made from the disc, adds nothing at all.
      for (const float lampDepth : {68.0f, 700.0f}) {
        Scene lit = scene;
        lit.haloMaterial = MaterialId{kFlat};
        SceneBlockLamps block;
        SceneLamp lamp;
        lamp.position[2] = lampDepth;
        lamp.colour[0] = 255; lamp.colour[1] = 255; lamp.colour[2] = 255; lamp.colour[3] = 96;
        lamp.haloAlpha = 30;
        block.lamps.push_back(lamp);
        lit.courseLamps.push_back(block);
        auto frame = built({*still, *still, 1.0f, 0, layer}, {}, settings, lit);
        CHECK(frame->ok());
        if (!frame->ok()) continue;
        CHECK(!frame->value.stream.draws[static_cast<std::size_t>(PassKind::CourseGlow2)].empty());
        CHECK(draw(*device, executor, frame->value.stream, targets, 0));
        std::size_t inside = 0, outside = 0;
        changedIn(readColourRgba8(*device, *targets.colour), 24, 40, inside, outside);
        CHECK(lampDepth < 100.0f ? inside > 0 : inside + outside == 0);
        for (const unsigned wanted : {2u, 3u, 64u}) checkPartsMatch(*device, executor, frame->value.stream, targets, 0, wanted);   // the halo's pass (the depth read as a texture) between cuts
      }
      CHECK(draw(*device, executor, first->value.stream, targets, 0));   // the targets hold the still picture again
    }

    checkTurntableSweep(*device, scene, first->value.stream, targets, image);
    CHECK(draw(*device, executor, first->value.stream, targets, 0));   // the targets hold the still picture again

    // The motion vectors are zero for a still camera and the reactive mask is 1 where the course blended a translucent texel and 0 on the opaque wall.
    const std::vector<std::uint8_t> motion = readTexture(*device, *targets.motion);
    const std::vector<std::uint8_t> reactive = readTexture(*device, *targets.reactive);
    CHECK(motionX(motion, 32, 20) == 0.0f);
    CHECK(reactive[std::size_t{30} * kSize + 35] == 255 && reactive[std::size_t{20} * kSize + 32] == 0);

    // The camera moves one unit to the right (the other frame slot): the wall, seen at x = 0 ten units ahead, was at the picture's middle and is now left
    // of it by one over ten of the half width times the focal length, so the vector from where it is to where it was is half that in texture units.
    const auto moved = makeFacts(1.0f, false);
    auto second = built({*still, *moved, 1.0f, 1, layer}, first->value.history, settings, scene);
    CHECK(second->ok() && second->value.stream.frame.historyValid == 1);
    CHECK(draw(*device, executor, second->value.stream, targets, 1));
    const float expected = 0.5f * 1.0f / std::tan(0.5f) / 10.0f;
    CHECK(std::fabs(motionX(readTexture(*device, *targets.motion), 32, 20) - expected) < 0.002f);

    // The fog: the wall ten units away, the fog from 5 to 15 in magenta, is half the way: the wall's green and the fog's colour in equal parts.
    const auto foggyFacts = makeFacts(0.0f, true);
    auto fogged = built({*still, *foggyFacts, 1.0f, 2, layer}, second->value.history, settings, scene);
    CHECK(fogged->ok());
    CHECK(draw(*device, executor, fogged->value.stream, targets, 0));
    CHECK(nearColour(pixel(readColourRgba8(*device, *targets.colour), 32, 20), 128, 128, 128, 4));

    // A stream that names what the scene lacks is refused without drawing: a mesh, a range past its mesh, a material, a transform, a slot, a render size.
    const auto refused = [&](CommandStream bad, unsigned slot) { return !kamata::tool::submitStream(*device, executor, bad, targets, slot).ok(); };
    const Draw good = first->value.stream.draws[kCourse0][0];
    CommandStream bad = first->value.stream;
    bad.draws[kCourse0].push_back(good);
    bad.draws[kCourse0].back().mesh = MeshId{99};
    CHECK(refused(bad, 0));
    bad = first->value.stream;
    bad.draws[kCourse0].push_back(good);
    bad.draws[kCourse0].back().indexCount = 600;
    CHECK(refused(bad, 0));
    bad = first->value.stream;
    bad.draws[kCourse0].push_back(good);
    bad.draws[kCourse0].back().material = MaterialId{99};
    CHECK(refused(bad, 0));
    bad = first->value.stream;
    bad.draws[kCourse0].push_back(good);
    bad.draws[kCourse0].back().transform = 99;
    CHECK(refused(bad, 0));
    CHECK(refused(first->value.stream, 2));
    bad = first->value.stream;
    bad.frame.renderWidth = 32;
    CHECK(refused(bad, 0));
    bad = first->value.stream;
    bad.transforms.resize(1000);
    CHECK(refused(bad, 0));
    checkRecorderParts(*device, scene, first->value.stream, second->value.stream);
    if (stencilRef == rhi::ShaderStencilRef::Auto) {
      checkItemSteps(*device);
      checkSunVisibility(*device);
    }
    if (stencilRef == rhi::ShaderStencilRef::Auto) checkCarSplit(adapter);
    device->flush();
    for (const rhi::DebugMessage& m : device->takeDebugMessages()) CHECK(!m.clearValueMismatch());   // every pass clears to its target's creation value
  } catch (const rhi::Error& e) {
    std::printf("    ERROR: %s%s\n", e.what(), e.deviceLost ? " (the device was lost)" : "");
    return 1;
  }
  return g_failures == failuresBefore ? 0 : 1;
}

}  // namespace

int main() {
  const std::vector<std::string> adapters = rhi::Device::adapters();
  if (adapters.empty()) {
    std::printf("no hardware adapter\n");
    return 77;
  }
  int worst = 77;
  bool anyRan = false;
  for (std::size_t i = 0; i < adapters.size(); ++i) {
    std::printf("adapter %zu:\n", i);
    int code = runOn(i, rhi::ShaderStencilRef::Auto);
    if (code == 0) code = runOn(i, rhi::ShaderStencilRef::On);   // the fallback of a driver that refuses (or the one-step pairs of one that does not): the same picture, pinned below
    if (code == 1) worst = 1;
    if (code == 0) {
      anyRan = true;
      if (worst == 77) worst = 0;
    }
  }
  std::printf(anyRan && worst == 0 ? "execute_gpu: ok\n" : "execute_gpu: not ok or skipped\n");
  return worst;
}
