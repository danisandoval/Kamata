#pragma once
// The command stream (K3 plan 3.4, docs/behaviour/render-frontend.md 4): everything the executor needs to draw one frame, as plain data. Passes
// in a fixed order; draws by logical id into the scene's mesh and material tables; the transforms and constants as numbers; the 2D layer as it
// came. No graphics API type, no pointer, no descriptor slot, no wall-clock value: the same facts, alpha, frame index, history and settings give the
// same stream and the same `hashCommandStream`, on every compiler and every run (V7).
//
// The stream is hashed value by value: each hasher unpacks its struct by structured binding, so a member added without it stops the build, and a
// vector is hashed by its element count, never its capacity. The version is part of the hash.
#include <array>
#include <cstdint>
#include <vector>

#include "core/vec4.h"
#include "render/frontend/character_tick.h"
#include "render/frontend/layer2d.h"
#include "render/frontend/rt_record.h"
#include "render/frontend/scene_vertex.h"
#include "render/frontend/scene_ids.h"
#include "view/view_facts.h"

namespace kamata::render {

constexpr std::uint32_t kCommandStreamVersion = 22;  // 22: the scenery objects' lamps and the night beacon, glows of the frame's own geometry in the lamp-glow pass before the cars' (K3b W6 piece 3, docs/behaviour/scenery-objects.md 4); 21: the scenery objects, their base pass lit as a car is and their environment pass after the cars' (K3b W6 piece 2, docs/behaviour/scenery-objects.md 6); 20: the window glass proper has its own pass between the shadows and the cars' environment pass (D523, docs/behaviour/car-draw-passes.md 9.3); 19: the course's blinking strips, a pass after the glares (D501, docs/behaviour/course-lamps.md 4); 18: the cars' lamp glow, halos of the frame's own geometry in the lamp-glow pass (docs/behaviour/car-lamp-glow.md); 17: the cars' light trails follow the cars' environment pass, as the game's GS stream draws them (D499, docs/behaviour/render-trails.md 2.3); 16: the depth of field, a post record drawn after the executor and before the fades (K3b flyover F5, docs/behaviour/depth-of-field.md); 15: the screen fades, a post record drawn over the scene after the executor (K3b flyover F4, docs/behaviour/intro.md 7); 14: the sparks' lines, the last pass of the scene, after the smoke (K3b sparks PR B, D456, docs/behaviour/render-sparks.md 4); 13: the smoke's pass follows the lamp glow, as the game's GS stream draws it (K3b exhaust flames, docs/behaviour/render-smoke.md 3.2, D437); 12: the course glow and glare passes draw the lamps and the glares of a lit course (K3b lamps, docs/behaviour/course-lamps.md); 11: the pass of the cars' light trails between the scene objects and the car bodies (K3b B3d, docs/behaviour/render-trails.md 2.3); 10: a draw carries a shift of its texture coordinates, the window glass's (`Draw::uvShift`, K3b W7); 9: a frame's own geometry for the effects (`CommandStream::effects`, K3b W8 B3a); 8: the props pass draws the course's props lit, with constants of their own (K3b W5); 7: the frame constants carry the billboards' axes (this frame's and the last's) and weight (K3b W4, docs/behaviour/course-draw-passes.md 8); 6: the shadow is a volume, its prisms drawn in three steps by the executor (K3b W2 step 4, D314); 5: the passes follow the game's call order, every draw is made with its material's pass state and the course runs far to near (K3b W3, docs/K3B_GATE_PLAN.md U1 and U2); 4: the sky's third record is its own pass, drawn additively (K3b W1a, docs/behaviour/course-draw-passes.md 1); 3: every car has constants (its own light and its environment), and its draws name them; 2: the cars' environment pass and its per-car constants (K3b B1)

// The passes of the scene's render pass, in the order the game's GS stream draws them, which is the order of its calls except for the effects (the light trails and the smoke come after the cars: docs/behaviour/render-trails.md 2.3, D499; docs/behaviour/render-smoke.md 3.2, D437) (`CommandStream::draws` is indexed by `PassKind`; docs/behaviour/course-draw-passes.md 1 and
// 3, docs/status/k3b-scene-plan.md 3). Every draw of a pass is made with the pass state of its material (`Material::state`): the blend, the alpha test and what a failing pixel still writes, the
// depth test and its write, the masks and the mark; the pass only fixes the order and the vertex path. Within a pass the draws are in the game's list order: the course far to near.
//  Sky           the gradient (record +0x10), the clouds (+0x00) blended over, then the small third piece (+0x20) added: the blend is each material's (`behaviour::kSkyRecordBlend`)
//  Course0       pass 0 of the course's blocks, far to near (the game's far and near programs are one order of blocks)
//  Course1       pass 1, far to near
//  CourseGlow2, CourseHalo3   the lit courses' lamp halos and glares, both additive and drawn in screen space from the frame's own geometry, with the scene's depth read and none attached (`PassShading::Halo` and `Glare`;
//                             docs/behaviour/course-lamps.md)
//  CourseStrips3   the course's blinking strips (pass 3's strip batches of the program 0x60: additive, textured, depth tested and not written), the triangles of the strips that are on at the tick, from the
//                  frame's own geometry (docs/behaviour/course-lamps.md 4)
//  Props         the roadside props and the start signal, lit as the course is
//  SceneObjects  the scenery objects (the helicopter, the aeroplanes, the birds and the roadside traffic, docs/behaviour/scenery-objects.md 6): the parts of each live object, by type and then by slot, lit as a car is with the light of the node
//                the object stands at and the picture of the type's own chain; the game sends them before the cars (observed in the oracle's capture)
//  CarBodies     every car's parts, all cars before any shadow
//  Shadows       the car's shadow volume, after all the bodies and props so that a shadow falls on a neighbour; each draw is the car's prisms, which the executor draws in three steps
//  CarGlass      the window glass proper (the underbody's later call), every car's, after all the shadows: the game's GS stream draws it after each car's shadow volume and before the reflection passes, so every body is in the picture
//                before a window is blended over it (docs/behaviour/car-draw-passes.md 9.3; ours: all the shadows, then all the glass, where the game interleaves them per car)
//  CarEnvironment   each car's reflection
//  SceneObjectEnvironment   the objects' environment pass (the sky picture added over the parts of the types that have one), which follows the cars' own in the game's GS stream (observed)
//  LightTrails   the cars' light trails (additive, depth tested, not written): the game calls each car's ribbons right before its body, but its GS stream draws them after every car's body, shadow and environment pass
//                (observed in the oracle's capture, D499), so a ribbon, pulled towards the eye, is added over its own car (docs/behaviour/render-trails.md 2.3)
//  LampGlow      the glow of the lamps of a car that faces the camera with its lamps lit: halos like the course's (`PassShading::Halo`), tested against the scene's depth with the cars in it
//                (docs/behaviour/car-lamp-glow.md)
//  Smoke         the smoke's billboards, the exhaust flames among them (kind-2 particles; plan W8, D436 and D437): the game's GS stream draws them after the cars, their shadows and environment passes and the lamp glow
//                (docs/behaviour/render-smoke.md 3.2), so a flame behind a bumper is added over the body and not painted over by it
//  Sparks        the sparks' lines, the last of the scene (`0x2A2EF0` runs after the smoke's call; observed in the oracle's captures: every spark line follows the field's smoke sprites): one-pixel quads of the frame's own geometry,
//                added, depth tested and not written (docs/behaviour/render-sparks.md 4); the opening cinematic's particles of shots 13 and 36 are in it too (render-sparks.md 4.4, D2007)
//  Character     the opening cinematic's character and its shadow (docs/behaviour/cinematic.md 7.2, D875): the scene's character mesh with the tick's table (`CharacterTick`, `PassShading::Pulled`), each draw with the material of its part's pass; the cinematic's two cars
//                are in the scene's passes (`host::CinematicCars`), and its particles of shots 13 and 36 are in the sparks pass (`FrameInputs::cinematicParticles`, depth tested against those cars), so the character's place after the sparks is the
//                game's own order of the 3D tick (`0x233240`: the scene, then the cars, then the character's records) only in being last
//  MenuFloor     the menus' car scene's floor (K8 R1 part 2, docs/status/k8/r1.md; K10 car selection): the platforms' glows and the tiles, one draw each of the scene's static meshes at a transform of its own (`MenuFloorFrame`), the tile's fade step in the
//                draw's tint alpha, drawn after the cars as `0x266F40` draws them; no menu frame
//                has any in a race or the cinematic, and an empty pass does not enter the stream's hash
//  TurntableSweep   the status report's turntable sweep (docs/behaviour/menus/status_report.md, "The turntable sweep"): the turntable car's or engine's parts drawn again, last of the 3D, the sweep's alpha picture read at the coordinate the second matrix
//                makes of each vertex's place (`PassShading::Sweep`) and its black laid over the picture by its alpha; only a status report's frame has any, and an empty pass does not enter the stream's hash
// Sun glare shares LampGlow (course-draw-passes.md 1.5). The depth of field (intro and demo only) and HUD run after the scene
// (`post`, `hud_pass`; the 2D layer is `CommandStream::layer`). The entries with no producer yet are the slots the plan's packages fill; they draw nothing while their list is empty.
enum class PassKind : std::uint8_t { Sky, Course0, Course1, CourseGlow2, CourseHalo3, CourseStrips3, Props, SceneObjects, CarBodies, Shadows, CarGlass, CarEnvironment, SceneObjectEnvironment, LightTrails, LampGlow, Smoke, Sparks, Character, MenuFloor, TurntableSweep };
constexpr std::size_t kPassCount = static_cast<std::size_t>(PassKind::TurntableSweep) + 1;

// How the shader treats a pass's draws: `World` the draw's transform, the material's state alone; `Sky` the sky's own matrices (no translation of the eye, depth at the far plane); `Car` a car
// part, lit where it has normals and multiplied by the draw's tint; `Reflection` the car's environment map; `Shadow` the volume under a car, by its own pipelines (the stencil that counts the volume's faces and darkens a
// pixel once); `Halo` a lit course's lamp or a car's (clip-space vertices that carry the lamp's disc, which the shader evaluates against the scene's depth) and `Glare` its additive sprites (clip-space, tested against the depth in the shader: docs/behaviour/course-lamps.md); `Sweep` the turntable sweep: the draw's transform, and the texture coordinate made from the vertex's place in the world and its constants' rows 0 and 1 (`LitConstants`). The values are the shader's modes (execute_layout.h; the executor checks them).
// `MenuFloor` is `World` with the fade of the menus' floor (K10 car selection, shader `MODE_MENU_FLOOR`): the corners the static tile mesh marks as fading have the draw's tint alpha (the tile's step) taken off their colour's alpha byte.
// `Character` is `World` for a mesh whose rows name a slot of the tick's character table (shader `MODE_CHARACTER`): the shader takes the world position, and the colour and the picture's coordinates the row's flags say, from the table (`CharacterTick`).
enum class PassShading : std::uint8_t { World, Sky, Car, Reflection, Shadow, Halo, Glare, Sweep, Character, MenuFloor };

// The two shadings that draw with the scene's depth sampled instead of attached (the executor ends the scene's pass before them and begins it again after): a halo and a glare test their own depth against it in the shader.
constexpr bool readsDepthAsTexture(PassShading shading) { return shading == PassShading::Halo || shading == PassShading::Glare; }

// The shadings whose pixel shader is the world's (no car light, no environment map, no shadow): what the scene shader's world-mode build draws.
constexpr bool worldShading(PassShading shading) {
  return shading == PassShading::World || shading == PassShading::Sky || shading == PassShading::Sweep || shading == PassShading::Character || shading == PassShading::MenuFloor;
}

// `worldShading` is true for exactly the shadings whose scene-shader mode is not the car's, the environment map's, the shadow's, the halo's or the glare's (checked over every enumerator, the last being `MenuFloor`: a new
// shading must be placed in one of the two groups here, or this fails).
constexpr bool worldShadingMatchesModes() {
  for (int i = 0; i <= static_cast<int>(PassShading::MenuFloor); ++i) {
    const auto s = static_cast<PassShading>(i);
    const bool other = s == PassShading::Car || s == PassShading::Reflection || s == PassShading::Shadow || s == PassShading::Halo || s == PassShading::Glare;
    if (worldShading(s) == other) return false;
  }
  return static_cast<int>(PassShading::MenuFloor) == 9;
}
static_assert(worldShadingMatchesModes());

struct PassInfo {
  const char* name;                // for the tools and the tests that list the passes
  PassShading shading;
  bool readsLitConstants;       // the draws name their lit constants (`Draw::constants`): a car's, a prop's or a scenery part's; the shadows do not read them
};

// By `PassKind`: the one table the executor, the frame builder's checks and the tools read.
constexpr std::array<PassInfo, kPassCount> kPassInfo = {{
    {"sky", PassShading::Sky, false},
    {"course0", PassShading::World, false},
    {"course1", PassShading::World, false},
    {"course-glow2", PassShading::Halo, false},
    {"course-halo3", PassShading::Glare, false},
    {"course-strips3", PassShading::World, false},
    {"props", PassShading::Car, true},
    {"scene-objects", PassShading::Car, true},
    {"car-bodies", PassShading::Car, true},
    {"shadows", PassShading::Shadow, false},
    {"car-glass", PassShading::Car, true},
    {"car-environment", PassShading::Reflection, true},
    {"scene-object-environment", PassShading::Reflection, true},
    {"light-trails", PassShading::World, false},
    {"lamp-glow", PassShading::Halo, false},
    {"smoke", PassShading::World, false},
    {"sparks", PassShading::World, false},
    {"character", PassShading::Character, false},
    {"menu-floor", PassShading::MenuFloor, false},
    {"turntable-sweep", PassShading::Sweep, true},
}};

// RT lighting L3: the passes whose draws are lit by the objects' light (props, scenery objects, car bodies and glass, the environment passes): the car-shaded ones that read lit constants.
constexpr bool usesObjectLight(const PassInfo& info) { return info.readsLitConstants && (info.shading == PassShading::Car || info.shading == PassShading::Reflection); }

constexpr bool passNamesAreSet() {
  for (const PassInfo& info : kPassInfo) {
    if (info.name == nullptr) return false;
  }
  return true;
}
static_assert(passNamesAreSet(), "kPassInfo has fewer rows than PassKind has entries");

// The mesh a draw names to take its triangles from the frame's own geometry (`CommandStream::effects`) instead of the scene's: the effects' billboards, lines and fans change every frame (the
// particles' positions and sizes are the simulation's), so they cannot be load-time meshes. Its vertices are in the world (draw with the identity transform) and its indices are the draw's.
constexpr MeshId kEffectMesh{0xFFFFFFFFu};

// The room of a frame's own geometry: the smoke's three quads of a particle for every one of the pool's 0x380, the sparks' lines, the glow's fans (docs/behaviour/render-smoke.md 3).
// (ours, assumed: the room is 65,536 vertices and 131,072 indices. Measured most used (docs/BASELINES.md, "K8 character skinning on the GPU"): the owner's EXTRA GP replay 4,432 and 6,636, the menus' garage 41,088 and 41,472,
// the cinematic none. The smoke's worst case (0x380 particles of 12 vertices and 18 indices: 10,752 and 16,128) with the lamps (at most 256 and 1,024 glares: 20,224 and 43,008) is held by the `static_assert`s; the menus' floor is static meshes of the scene since K10 car selection and takes
// none of it (its 29 transforms are in the executor's); the sparks, the glow and the trails refuse a frame that is full. It was
// doubled for the cinematic's character in D875 and is back since the character is static rows and a table, D2000)
constexpr std::uint32_t kMaxEffectVertices = 1u << 16;
constexpr std::uint32_t kMaxEffectIndices = 1u << 17;
static_assert(view::kMaxParticles * 12u <= kMaxEffectVertices && view::kMaxParticles * 18u <= kMaxEffectIndices, "the effect room holds the smoke of a full pool");

struct EffectGeometry {
  std::vector<SceneVertex> vertices;
  std::vector<std::uint32_t> indices;   // triangles, indexing `vertices` from 0
};

// A transform pair: the object's world matrix in this frame and in the last frame the executor drew (equal for an object that has no last frame:
// its motion vector is zero). Both are the game's row matrices (a point is a row, `core::transform` applies one).
struct ObjectTransform {
  core::Mat4 world;
  core::Mat4 previousWorld;
};

// What the shader needs of one lit object (a car, the props, a scenery part, a menu model): the light it is lit with (the game lights each car by where it is on the course: `view::CarFacts::light`, in the world, towards the light) and, for
// the environment pass (docs/formats/ENV_MAP.md; docs/status/k3b-cars.md 9), the rows of the car's environment matrix `M610` (the view of the car's direction from the camera: the
// identity turned by minus its yaw and then a quarter turn about x; a reflected direction is the surface normal in the world as a row times the matrix) and the map's parameters.
// A draw names the light and environment it is shaded with by `Draw::constants`, an index in `CommandStream::constants`: a car's entry, a scenery part's, or the props' (no reflection, the frame's light).
constexpr std::uint32_t kSceneryEnvironmentMode = 3;   // `LitConstants::mode` of a scenery object's environment pass: the sky picture alone, as the picture it is (no strips, no fade)
constexpr std::uint32_t kTunnelEnvironmentMode = 1;    // of a car's: the tunnel's strips
constexpr std::uint32_t kOpenEnvironmentMode = 2;      // of a car's: the sky and the open road's strips (the game's modes 2 and 3 differ by their strip picture only)

// The room a scenery object's parts take in a frame's tables: every part has constants of its own (its environment matrix is made from its own place) and a transform.
constexpr std::uint32_t kSceneryPartSlots = view::kMaxSceneryObjects * view::kMaxSceneryParts;

// The turntable sweep's draws name constants of their own (`turntableSweepConstants`): rows 0 and 1 hold the second matrix's first two columns, so that a vertex's sweep coordinate is (world . row0, world . row1) + 0.5;
// nothing else of them is read.
constexpr std::uint32_t kLitPropMark = 1;   // `LitConstants::padding` of the props' constants (the shader's `lit.padding == 1u`)

struct LitConstants {
  core::Vec4 row0, row1, row2;     // M610's three rows (lane w 0)
  core::Vec4 map;                  // x: the course's angle at the car (radians), y: the fade (0 to 1), z: the strips' V offset (texels), w: their U offset (texels)
  std::uint32_t mode = 0;          // 0: no reflection map, 1: the tunnel's strips, 2: the sky and the open road's, 3: the sky picture alone (the scenery objects', unfaded: `kSceneryEnvironmentMode`)
  std::uint32_t decal = 0;         // 1: the map replaces the surface's colour, 0: it multiplies it
  std::uint32_t skyTexture = 0, stripTexture = 0;   // scene texture ids of the pictures (the strips' picture is the mode's)
  std::uint32_t lightCount = 0;
  // Ray-traced reflections (K9 RT3). Neither word is hashed (they are not the frame's facts): `rtSet` is written by the executor into the slot's upload copy (the heap index of the ray-tracing set plus one; 0: this draw
  // casts no mirror ray); `rtOwner` is the object the draw's surface is (`rtOwnerOf`: a car, or a scenery object's part; 0: none), which its mirror rays skip.
  std::uint32_t rtSet = 0, rtOwner = 0;
  std::uint32_t padding = 0;            // `kLitPropMark` on the props' constants (RT lighting L3: a prop's draws are lit like the course, not by their vertex colour); not hashed
  std::array<core::Vec4, view::kMaxLights> lightDirection;  // towards the light, in the world
  std::array<core::Vec4, view::kMaxLights> lightColour;
  core::Vec4 ambient;
};

// One draw: triangles [firstIndex, firstIndex + indexCount) of a mesh, with a material, at a transform (an index into `CommandStream::transforms`).
// `tint` multiplies the surface of a car part (white now: the paint is in the textures) and is black for a shadow, its alpha the shadow's strength (car-draw-passes.md 4); white for the course.
struct Draw {
  MeshId mesh{};
  std::uint32_t firstIndex = 0;
  std::uint32_t indexCount = 0;
  MaterialId material{};
  std::uint32_t transform = 0;
  core::Vec4 tint = {1.0f, 1.0f, 1.0f, 1.0f};
  float uvShift[2] = {0.0f, 0.0f}; // added to the texture coordinates of every vertex of the draw: a window glass's redraw is shifted by where the camera is (docs/behaviour/course-draw-passes.md 6.2); zero for every other draw
  std::uint32_t constants = 0;         // the index in `CommandStream::constants` of the lit constants the draw is shaded with, in the passes that read them (`PassInfo::readsLitConstants`: a car's, a prop's, a scenery part's or a menu model's); 0 in the others
};

// The frame's constants. Matrices are the game's row matrices; the projection is reversed-Z (1 at the near plane, 0 at the far one), jittered by the
// sub-pixel offset of the frame index. The sky's matrices turn the sky with the camera's rotation and sink it with the camera's height (the sky
// has no translation of the eye; its depth is the far plane).
struct FrameConstants {
  core::Mat4 viewProjection;                       // jittered: what the passes draw with
  core::Mat4 unjitteredViewProjection;
  core::Mat4 previousUnjitteredViewProjection;     // the last frame's (equal to the current when the camera cut: no motion)
  core::Mat4 skyViewProjection;                    // jittered
  core::Mat4 unjitteredSkyViewProjection;
  core::Mat4 previousUnjitteredSkyViewProjection;
  core::Vec4 cameraPosition;
  core::Vec4 jitter;                               // x, y: this frame's offset in clip units (before the divide by w); z, w: the last frame's
  core::Vec4 fog;                                  // x: the depth the fog starts from (255 up to it), y: far (0 there), z: 1 when the fog is on, w: 0
  core::Vec4 fogColour;
  // The frame's light is the default of a car whose facts carry none (`carConstantsOf`); the shader reads each car's own.
  std::uint32_t lightCount = 0;
  std::array<core::Vec4, view::kMaxLights> lightDirection;  // towards the light, in the world
  std::array<core::Vec4, view::kMaxLights> lightColour;
  core::Vec4 ambient;
  core::Vec4 background;                           // what the picture is cleared to, behind the sky (the fog's colour: ours)
  std::uint32_t renderWidth = 0;
  std::uint32_t renderHeight = 0;
  std::uint32_t frameIndex = 0;
  std::uint32_t historyValid = 0;                  // 1 when the last frame's picture may be reused (no cut of the scene or the camera)
  core::Vec4 billboardAxes;                        // the camera's right axis and forward axis in the ground plane, (x, z) each: what turns a billboard's corner offsets to face the camera (the game's: the world-to-view matrix's first and third columns without their y)
  float billboardWeight = 0.0f;                    // the blend of a billboard's two colours, 0 to 1 (`view::BillboardFacts`)
  core::Vec4 previousBillboardAxes;                // the same axes in the last frame the executor drew (equal to the current when the camera cut: no motion): the billboards' motion vectors
};

// The full-screen fades the picture goes through after the scene (the race-start flyover's: docs/behaviour/intro.md 7; the game draws them as the field's last sprites): each a colour blended over the whole
// picture by its alpha (`w`, 0 to 1; 0 draws nothing), in order. A post record, not a pass of the scene: `FadePass` draws it into the scene's colour before the temporal resolve. The game's sprite tests the
// picture's alpha (`0x5140D`), which the original's pixels pass nearly everywhere; Kamata has no such test (D476, docs/behaviour/intro.md 7).
struct ScreenFades {
  std::array<core::Vec4, view::kMaxScreenFades> colour;   // red, green, blue and alpha, each 0 to 1
};

// The depth of field the flyover's shots ask for (docs/behaviour/depth-of-field.md; `planDepthOfField`): the passes over the picture (0: none) and, for each of the far and the near band, the depths and alphas of
// its tests, in the order the game makes them (a pixel's mask is the alpha of the last test it passes: the far bands' pass where the depth is below theirs, the near bands' where it is at least theirs;
// the depths are the renderer's reversed depth). A post record, not a pass of the scene: `DofPass` grades the scene's colour by the mask and blurs it, once per round trip, before the fades.
inline constexpr std::uint32_t kDofBandsPerSide = 4;   // the original's four tests of alpha 15, 31, 63 and 127 on each side
inline constexpr float kGameAlphaOne = 128.0f;          // the byte the original's alpha is one at (the GS's 0x80): the fades' and the depth of field's alphas are over it
struct DepthOfField {
  std::uint32_t roundTrips = 0;
  std::uint32_t farCount = 0, nearCount = 0;
  std::array<float, kDofBandsPerSide> farDepth{}, nearDepth{};
  std::array<float, kDofBandsPerSide> farAlpha{}, nearAlpha{};   // the game's byte over `kGameAlphaOne`
  float scale = 1.0f;   // the kernel's spacing times this: the screen fill's zoom (screen_fill.h), so an enlarged picture is blurred as much against its scene as the game's; 1 for every other picture
};

// The opening cinematic's colour grade (docs/behaviour/cinematic.md 3.6; `planColourGrade`): the tone curve is applied to each of the picture's colour channels, then `mix[k]` (lanes x, y, z) is what curved channel k adds to
// the output's red, green and blue (the colour words times the gain, 1.0 the byte 0x80), and the three terms are added and held to 0 to 1. `curve` false is the identity curve (the game makes none for a zero pair);
// otherwise the curve is `s^3 + curveA s (1-s)^2 + curveB s^2 (1-s)` (curveA and curveB the game's numbers plus 1 and 2). A post record, not a pass of the scene: `GradePass` draws it before the depth of field.
struct ColourGrade {
  bool on = false;
  bool curve = false;
  float curveA = 1.0f, curveB = 2.0f;
  std::array<core::Vec4, 3> mix{};
  float flashAdd = 0.0f, flashMix = 0.0f;   // the picture's white before the curve: `c = saturate(c + flashAdd)`, then `c = c + (1 - c) * flashMix` (the cinematic's flashes are in the picture the grade takes)
};

struct CommandStream {
  FrameConstants frame;
  std::vector<ObjectTransform> transforms;         // [0] is the identity: the course and the sky
  std::vector<LitConstants> constants;  // one per visible car, scenery part and menu model, and the props' one, this frame
  EffectGeometry effects;                          // what the draws of `kEffectMesh` take their triangles from
  CharacterTick character;                         // the opening cinematic's character: the tick's table or skin jobs (its draws are in the `Character` pass); empty elsewhere and not hashed then
  std::array<std::vector<Draw>, kPassCount> draws; // by PassKind
  ColourGrade grade;                               // the opening cinematic's colour grade over the scene's picture, before the depth of field (off elsewhere)
  DepthOfField depthOfField;                       // the depth of field of the scene's picture, before the fades
  ScreenFades fades;                               // the fades over the scene's picture, before the temporal resolve
  Layer2d layer;                                   // the 2D layer, drawn after the upscaler
  Layer2d preGradeLayer;                           // a 2D layer drawn into the scene's colour before the grade (the cinematic's effects, which the game draws into the picture before its post list); empty elsewhere
  bool mirrored = false;                           // the rear mirror's view (iew::ViewFacts::mirrored): the picture is put on the output left to right reversed
  RayTracingFrame rayTracing;                      // the instances of the frame's ray-traced world (K9 RT1): empty and not hashed unless ray tracing is on
};

// The value-by-value hash of the whole stream (version, constants, transforms, the draws of each pass in order, the 2D layer).
std::uint64_t hashCommandStream(const CommandStream& stream);

}  // namespace kamata::render
