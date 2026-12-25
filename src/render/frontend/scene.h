#pragma once
// The scene: what the renderer holds of the game, prepared once at load from the lifted assets (K3 plan 3.6) and read by every frame. Plain data
// with no graphics API in it: meshes, a material table and textures, each addressed by a logical id assigned here in a fixed order (the course's textures in
// the ascending order of their keys and the cars' after them, meshes by block, pass and part, materials by first use), never by a descriptor slot. The executor uploads the
// tables and maps ids to resources; the frontend reads the draws a frame needs from the structure below and copies ids into the command stream.
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "assets/geometry/car_lod_tables.h"
#include "core/vec4.h"
#include "render/frontend/car_frame.h"
#include "render/frontend/material.h"
#include "render/frontend/scene_ids.h"
#include "render/frontend/scene_vertex.h"
#include "render/frontend/texture_id.h"
#include "view/effects/effect_constants.h"

namespace kamata::render {

struct SceneMesh {
  std::vector<SceneVertex> vertices;
  std::vector<std::uint32_t> indices;  // triangles, 3 to a triangle; no culling by winding (the strips alternate)
};

// Triangles [firstIndex, firstIndex + indexCount) of a mesh, drawn with one material.
struct MeshItem {
  std::uint32_t firstIndex = 0;
  std::uint32_t indexCount = 0;
  MaterialId material{};
  std::uint8_t tableType = 0;  // a car part's range of a block of type 10 to 16, which takes its colour from the car's table (`view::CarFacts::tableColours`): that type; 0 for any other
  bool glass = false;          // the redraw of a window's glass (program 0xA0, docs/behaviour/course-draw-passes.md 6): its draw is shifted by what `detail::glassShift` makes of `glassPoint` and the camera, and it is never joined to a neighbour
  float glassPoint[3] = {};    // the batch's point in the world, the redraw's own; zero for any other item
};

// A mesh and what is drawn of it, in the order the data states.
struct MeshDraws {
  MeshId mesh{};
  std::vector<MeshItem> items;
};

// A texture as the executor uploads it: RGBA8 words (red in the low byte, alpha in the high byte, 255 opaque) in mip levels, the first at the
// texture's own size and each next half as wide and as high down to one texel (the game's own pictures, not filtered from the first).
// A compressed texture's levels (`TextureStorage::Bc7`, render/texture_codec) hold no texels: their colour as BC7 blocks (row by row, ceil(width / 4) x ceil(height / 4) blocks of 16
// bytes; each block's alpha 255) and their alpha exactly, one byte a texel (row by row). Made after everything that reads or changes the texels (crops, texture filtering's levels).
struct SceneTextureLevel {
  std::uint32_t width = 0, height = 0;
  std::vector<std::uint32_t> texels;   // `TextureStorage::Rgba8`
  std::vector<std::uint8_t> blocks;    // `TextureStorage::Bc7`: the colour
  std::vector<std::uint8_t> alpha;     // `TextureStorage::Bc7`: the alpha plane
};
enum class TextureStorage : std::uint8_t { Rgba8, Bc7 };
// A texture cut to the rectangle its draws sample (docs/status/k8/memory.md P1, `planTextureCrops`): the rectangle's corner and the whole texture's size, in the first level's texels; the levels hold the
// rectangle's texels (each level's: the rectangle shifted right by the level). `fullWidth` 0: the texture is whole. The coordinates and the materials' region words stay in the whole texture's texel space.
struct SceneTextureCrop {
  std::uint32_t x = 0, y = 0;
  std::uint32_t fullWidth = 0, fullHeight = 0;
  bool cropped() const { return fullWidth != 0; }
  bool operator==(const SceneTextureCrop&) const = default;
};
struct SceneTexture {
  std::vector<SceneTextureLevel> levels;
  SceneTextureCrop crop;
  TextureStorage storage = TextureStorage::Rgba8;
};

// Whether `level` of a texture of `storage` holds what its size needs (texels, or blocks and a plane): not released, not cut short.
inline bool holdsLevel(TextureStorage storage, const SceneTextureLevel& level) {
  const std::size_t texels = std::size_t{level.width} * level.height;
  if (storage == TextureStorage::Rgba8) return level.texels.size() == texels;
  return level.alpha.size() == texels && level.blocks.size() == std::size_t{(level.width + 3) / 4} * ((level.height + 3) / 4) * 16;
}

// The alpha of texel `index` (row by row) of `level`, whichever the storage: the texel's high byte, or the plane's byte. `holdsLevel` must be true.
inline std::uint8_t texelAlpha(TextureStorage storage, const SceneTextureLevel& level, std::size_t index) {
  return storage == TextureStorage::Rgba8 ? static_cast<std::uint8_t>(level.texels[index] >> 24) : level.alpha[index];
}

// One part a car draws: its place and its draws. The mesh is the model's part (shared by every car of the model); the materials are this car's, each with the texture
// the car's paint and number made for the part at this level.
// A wheel of a car is drawn as its wheel part (tread and rim face) or, in the pictures where the game draws it so, as a hub face part instead (the tread alone, untextured; the
// game's choice per wheel and per picture, docs/formats/CAR_PAINT.md 6); `Plain` parts are drawn always, the environment piece for a car with a reflection map. The wheel part and the hub face of a wheel have the same `wheel` and frame.
enum class SceneCarPartKind : std::uint8_t { Plain, Wheel, HubFace, EnvironmentPiece };   // the environment piece (part 14) is drawn for a car that has a reflection map (`0x227298` sends it for a draw whose record flag is set, the flag that makes the map)

// The pass a part's own draws go to: the bodies, or the window glass proper (the underbody's later call), which the game's GS stream draws after the shadows (docs/behaviour/car-draw-passes.md 9.3).
enum class SceneCarPartPass : std::uint8_t { Bodies, Glass };

struct SceneCarPart {
  CarFrame frame = CarFrame::Car;
  std::uint8_t frameIndex = 0;  // which frame of the kind `frame` names: the wheel (0 to 3) for the wheel frames, the car's hinge for `CarFrame::ExtraPiece`; 0 for the car's own frame (D965)
  MeshDraws draws;
  SceneCarPartKind kind = SceneCarPartKind::Plain;
  SceneCarPartPass pass = SceneCarPartPass::Bodies;
  MeshDraws environment;  // the ranges of the blocks of types 6 to 9 again, for the environment pass (no draws when the part has none; the same mesh)
};

// The points the frame projects to tell which side of a wheel faces the camera (`assets::WheelFacingPoints`): table 0 for the wheels 0 and 2, table 1 for 1 and 3, three
// points each, in the wheel's frame.
struct SceneWheelFacing {
  std::array<std::array<std::array<float, 3>, 3>, 2> points{};
};

// One ribbon of a car's light trails (`assets::geometry::TrailRecord`, docs/behaviour/render-trails.md 1.4): the lamp channel that gates it, the two points in the car's own frame and the colour of each end as the byte.
struct SceneTrailRibbon {
  std::uint8_t channel = 0;
  std::array<float, 3> a{}, b{};
  std::array<std::uint8_t, 3> colourA{}, colourB{};
};

// One car of the race, in the race's order (the index of the view's `cars`): its model and, per level of detail, the parts it draws in the order they are drawn, and its shadow.
struct SceneCar {
  std::uint8_t model = 0;
  std::array<SceneCarHinge, kCarHinges> hinges{};   // by the piece's number; a model with no extra piece has none, and hashes as it did before them
  std::array<std::vector<SceneCarPart>, assets::geometry::kCarLodLevels> levels;
  MeshDraws shadow;  // the shadow's volume: a closed prism per footprint piece, its cap on the plane y = 0 of the car's frame and its end below it (the frame then puts the cap on the road: `wheelRadius`)
  std::vector<SceneTrailRibbon> trails;  // the model's ribbons of light trail, in the file's order
  float wheelRadius = 0.0f;  // the farthest a vertex of the model's first wheel part is from the wheel's axle (the car's mesh units): the road is this far below a wheel's centre
};

constexpr std::uint32_t kSceneVersion = 23;  // 23: the reflection pictures add the strips of mode 3 (`SceneReflection::strips`, one picture a mode, D1133); 22: a texture may be cut to the rectangle its draws sample (`SceneTexture::crop`, docs/status/k8/memory.md P1); 21: a car carries the hinges of its model's extra pieces and a part may sit at one (`CarFrame::ExtraPiece`, docs/behaviour/car-draw-passes.md 10; D962); 20: the scenery objects' parts, pictures and the two passes' materials (K3b W6 piece 2, docs/behaviour/scenery-objects.md 6); 19: a car part names the pass its draws go to, the window glass proper's own (D523, docs/behaviour/car-draw-passes.md 9.3); 18: the course blocks' blinking strips (D501, docs/behaviour/course-lamps.md 4); 17: the sparks' line material and the effects' constants (K3b sparks PR B, D456, docs/behaviour/render-sparks.md); 16: the course blocks' lamps and glares (K3b lamps, docs/behaviour/course-lamps.md); 15: the cars carry their model's trail ribbons and the scene the trails' material (K3b B3d); 14: the window glass's redraws are items of the course's passes, the redrawn batches write the picture's alpha (K3b W7); 13: the smoke's three pictures and materials (K3b W8 B3a); 12: the course's props, their parts and places (K3b W5); 11: the course's billboards are in the scene, their corners carry a second colour (K3b W4, docs/behaviour/course-draw-passes.md 8); 10: the shadow mesh is a prism per piece, not a flat footprint (K3b W2 step 4, D314); 9: one pass state for every material, the course's and the sky's too, and no alpha split (K3b W3, U1); 8: the environment piece is a car part (K3b W2, D147); 7: a draw item names the table colour it takes (K3b W2, D115); 6: the car's wheel radius (the footprint's height above the road, K3b B1); 5: the car parts' environment draws and the reflection pictures (K3b B1); 3: the cars have their own parts and textures (the scene's cars, `assets::RenderAssets::cars`); 4: the kind of a car part (wheel or hub face) and the points of the facing test  // part of hashScene: a change to the scene's layout or meaning bumps it

// The pictures the cars' reflection map is made of (docs/formats/ENV_MAP.md 2): the sky of modes 2 and 3 and the strips of modes 1, 2 and 3, in the scene's textures.
// `hasMenu`: the scene also holds the menus' two maps (`assets::RenderAssets::menuReflection`, docs/formats/MENU_REFLECTION.md): `menuCar` for a car of mode `Menu`, `menuEngine` for the engines' environment pass. False in every
// scene but a menu set's, which hashes as it did before the field (no version moved).
struct SceneReflection {
  TextureId sky{};
  std::array<TextureId, 4> strips{};   // indexed by the game's reflection mode (entry 0 unused): `assets::kReflectionStripEntries` entries, checked where the scene is made
  bool hasMenu = false;
  TextureId menuCar{}, menuEngine{};
  bool hasMenuAward = false;   // playtest 4: the awards' map too (`menuAward`, entry 748); a menu set built without it hashes as before
  TextureId menuAward{};
};

// The smoke's sprites: the mask's material and the two layers' (docs/behaviour/render-smoke.md 2); their pictures are in the scene's textures.
struct SceneSmoke {
  MaterialId mask{}, layerOne{}, layerTwo{};
};

// The light trails' ribbon material: untextured, the byte as the colour, added through the vertex alpha, depth tested and not written (docs/behaviour/render-trails.md 2.3).
struct SceneTrails {
  MaterialId material{};
};

// The sparks' lines: one untextured material, the vertex colour the byte as it is and the alpha added to the picture (docs/behaviour/render-sparks.md 4).
struct SceneSparks {
  MaterialId material{};
};

// A prop of the course: what kind of record it is (`prop_parts.h` says which part it draws on a tick) and its matrix, the identity turned about y by the record's yaw, at the record's place.
struct ScenePropPlace {
  std::uint32_t kind = 0;
  core::Mat4 pose;
};

// The props of the course (the file's part set, lifted once, drawn at each place that names it) and their places, in the order the game draws them.
struct SceneProps {
  std::vector<MeshDraws> parts;      // by part number of the props file
  std::vector<ScenePropPlace> places;
};

// A lit course's lamp (pass 2, docs/behaviour/course-lamps.md 2): where it is in the world, the bytes its disc is drawn in and the alpha at the centre of its halo.
struct SceneLamp {
  float position[3] = {};
  std::uint8_t colour[4] = {};   // the disc's colour over 255 and its alpha over 128
  std::uint8_t haloAlpha = 0;    // over 128
};

// A lit course's glare (pass 3, docs/behaviour/course-lamps.md 3): a small additive sprite at an anchor in the world, its two corners as offsets in the camera's frame, the rectangle of the picture it
// shows, and the pair that says when it blinks (`phase`, `selector`: the lifted sprite's parameter).
struct SceneGlare {
  MaterialId material{};
  float anchor[3] = {};
  float corner[2][3] = {};
  float uv[2][2] = {};
  std::int16_t phase = 0, selector = 0;   // x: the phase, y: below 0 always on, 0 the 90-frame cycle, above 0 the 120-frame one
};

// One batch of a block's blinking strips (pass 3, the program 0x60 with strip tags; docs/behaviour/course-lamps.md 4): additive textured strips, each with a blink phase of its own. The frame
// builder copies the triangles of the strips that are on into the frame's own geometry with the tick's alpha (`stripAlpha`); the scene's GPU buffers do not hold them.
struct SceneBlinkStrips {
  MaterialId material{};
  std::vector<SceneVertex> vertices;    // world; the colour is the frame's (white at the blink's alpha)
  std::vector<std::int16_t> phase;      // for each vertex: its strip's blink phase, 0 to 59
  std::vector<std::uint32_t> indices;   // triangles over `vertices`; the three vertices of a triangle are of one strip
};

struct SceneBlockLamps {
  std::vector<SceneLamp> lamps;     // in the order the game draws them
  std::vector<SceneGlare> glares;
  std::vector<SceneBlinkStrips> strips;   // every course has them, lit or not
};

// One part of a scenery object (docs/behaviour/scenery-objects.md 6): its draws in the base pass and, for a type that has the environment pass, its draws in that one (no draws otherwise).
struct SceneSceneryPart {
  MeshDraws draws;
  MeshDraws environment;
};

// A type of scenery object that the race's events name: its parts in the order the object's bones draw them (part `i` with bone `i`). `present` is false for a type the race does not name.
struct SceneSceneryType {
  bool present = false;
  std::vector<SceneSceneryPart> parts;
};

// The scenery objects of the race, by the game's type number (0 to 0x13).
struct SceneScenery {
  std::vector<SceneSceneryType> types;
};

// A menus' model (K8 R1 part 4, `assets::RenderMenuModel`: the car select's engines, the turntable's engine, the awards): its parts, all drawn at the one matrix a frame gives the model (`MenuModelFrame`), in the
// scenery objects' pass with the base state its host chose (`assets::MenuModelBase`), then in the scenery's environment pass.
struct SceneMenuModel {
  std::vector<SceneSceneryPart> parts;
};

// How the opening cinematic's character is drawn (docs/behaviour/cinematic.md 7.2, D875): the materials of its passes. A part's pass that the part does not have is `kNoMaterial`; its geometry is static (`geometry`: rows and
// indices as one mesh of this scene, character_geometry.h) and the skinned vertices the tick's table gives (`CharacterTick`). `present` is false in every race's scene.
inline constexpr MaterialId kNoMaterial{0xFFFFFFFFu};
struct SceneCharacterPart {
  MaterialId own = kNoMaterial, prelude = kNoMaterial, environment = kNoMaterial;
};
struct SceneCharacterGeometry;
struct SceneCharacter {
  bool present = false;
  std::array<SceneCharacterPart, 44> parts{};   // the 44 parts of the character pack's section 0, in its order
  MaterialId shadow = kNoMaterial;               // section 1's part, the shadow
  std::shared_ptr<const SceneCharacterGeometry> geometry;   // the static rows, slots and skin data; null when the scene was made with no character parts (a test of the materials alone)
};

// The menus' car scene's floor (K8 R1 part 2; K10 car selection): the one material its tiles' strips are drawn with (untextured Gouraud, source over, the race's alpha test) and the tile's triangles as a static mesh of the scene,
// which a frame draws once for each tile at the tile's transform, the fade step in the draw's tint (`PassShading::MenuFloor`). The platform glow likewise: its textured material and its grid of quads as a mesh. A mesh's index
// count is kept here so that the frame builder needs no mesh table. `present` is false in every scene but a menu set's, which hashes as it did before the field (no version moved).
struct SceneMenuFloor {
  bool present = false;
  MaterialId material{};
  MeshId tile{};                         // the tile's triangles (both of the game's tile meshes, in the order they are drawn)
  std::uint32_t tileIndexCount = 0;      // 0: the scene has no tile mesh (a frame with a tile is refused)
  bool hasPlatform = false;   // the platform glow's picture is in the scene (`assets::RenderAssets::menuPlatform`): its textured quads are drawn with `platform`
  MaterialId platform{};
  MeshId platformGrid{};                 // the glow's 8 by 8 quads in grid units
  std::uint32_t platformIndexCount = 0;  // 0: no grid (a frame with a platform is refused)
};

// The status report's turntable sweep (docs/behaviour/menus/status_report.md, "The turntable sweep"; `PassKind::TurntableSweep`): the parts the game replays through the second matrix, with the sweep's material (the alpha picture of
// `assets::MenuReflectionPictures::turntableSweep`, decal, clamped, linear; source over, depth greater or equal, not written). A part keeps only its blocks of types 3 to 9: the builder `0x2247C8` transforms those and
// steps over the others (1 and 2 untextured, 10 to 16 the table's colours).
struct SceneSweepPart {
  CarFrame frame = CarFrame::Car;
  std::uint8_t frameIndex = 0;   // as `SceneCarPart::frameIndex`
  MeshDraws draws;
};
// `present` is false in every scene but a menu set's, which hashes as it did before the field (no version moved).
struct SceneTurntableSweep {
  bool present = false;
  TextureId picture{};
  MaterialId material{};
  std::vector<std::vector<SceneSweepPart>> cars;   // by the scene's car: the parts of `assets::turntableSweepParts` (`0x2282D0`)
  std::vector<std::vector<MeshDraws>> models;      // by menu model slot (`Scene::menuModels`): every part of the model's set (`0x22A0D0` with `0x224770`)
};

// The animated props' textures (D65, `sim::animatedPropsChoice`, docs/formats/COURSE_MODEL.md 9): a material whose picture one of the props file's two patches changes has, for each non-default chain of that patch's
// group, a material of its own that names the picture the chain makes of it (`assets::CourseTextureVariants`; built at load, `addAnimatedVariants`). A frame draws the material of the chain the facts name, so nothing is
// written during a race. The mesh items whose triangles read a patch are split off at load into items of a material of their own, an animated BASE (`SceneAnimatedMaterial::base`: a copy of the material the item had,
// which no other item uses), so that no animated material reads both patches and each variant picture is cut to the box those triangles read (a few tens of kilobytes), not to the page. Empty in every scene
// but a course with the props' chains whose draws sample the patches (so it hashes as it did before: no version moved).
enum class AnimatedPatch : std::uint8_t { Small, Big };   // the 28 x 12 radio-wave icon (8 frames), the 96 x 64 board of the race's track (14 pictures)

// How many non-default chains a patch has: the variants of an animated base.
constexpr std::uint32_t variantCount(AnimatedPatch patch) { return patch == AnimatedPatch::Small ? 8u : 14u; }

struct SceneAnimatedMaterial {
  MaterialId base{};
  AnimatedPatch patch = AnimatedPatch::Small;
  std::uint32_t first = 0;   // the index in `SceneAnimation::variants` of the variant of chain 1; chain c is at first + c - 1 (the base itself where the chain leaves the picture as it is)
};
struct SceneAnimation {
  std::vector<SceneAnimatedMaterial> materials;   // ascending by `base`
  std::vector<MaterialId> variants;               // `variantCount(patch)` ids for each material, in the materials' order
  bool empty() const { return materials.empty(); }
  // Whether the facts' choice is one the game makes: the small frame 0 to 8, the big picture 0 to 14.
  static bool inRange(std::int32_t smallFrame, std::int32_t bigPicture) {
    return smallFrame >= 0 && smallFrame <= static_cast<std::int32_t>(variantCount(AnimatedPatch::Small)) && bigPicture >= 0 && bigPicture <= static_cast<std::int32_t>(variantCount(AnimatedPatch::Big));
  }
  // The material to draw `material` with when the small patch shows frame `smallFrame` and the big one picture `bigPicture` (0: the default, the base itself). The choice must be `inRange`
  // (`buildFrame` refuses a frame whose facts are not); a material that is no animated base is drawn as it is.
  MaterialId choose(MaterialId material, std::int32_t smallFrame, std::int32_t bigPicture) const;
};

// The parts of a scene that only one caller of `buildFrame` uses (D2005). The race's parts are the scene's own members below: the menus draw its cars and the cinematic its sparks, so they are shared, not the race's alone.
struct SceneCinematic {
  SceneCharacter character;   // the opening cinematic's character (not present in a race)
};
struct SceneMenus {
  SceneMenuFloor floor;                // the menus' car scene's floor (not present in a race or the cinematic)
  std::vector<SceneMenuModel> models;  // every menus' model (the car select's engines, the turntable's engine, the awards), by slot (empty in a race, the cinematic and every menu set that has none; hashed only when present)
  SceneTurntableSweep sweep;           // the status report's turntable sweep (not present but in a menu set's scene)
};

struct SceneSun {
  std::array<float, 3> position{};  // lifted sky coordinates
  std::array<float, 3> colour{};    // linear factors
  bool enabled = false;
};

struct Scene {
  std::vector<SceneMesh> meshes;
  std::vector<Material> materials;
  std::vector<SceneTexture> textures;                  // the course's (ascending key order), then the cars' (the order of `assets::RenderAssets::carTextures`)
  std::vector<std::array<MeshDraws, 2>> courseBlocks;  // per block, passes 0 and 1
  SceneSun sun;
  std::vector<SceneBlockLamps> courseLamps;            // per block: the lamps of pass 2 and the glares of pass 3 (empty for a course that is not lit)
  std::vector<MeshDraws> sky;                          // one per sky record (at most `behaviour::kSkyRecordCount`, pass_behaviour.h: the gradient, the clouds, the added piece)
  std::vector<SceneCar> cars;                          // in the race's order
  SceneProps props;
  SceneScenery scenery;
  MaterialId shadowMaterial{};
  SceneWheelFacing wheelFacing;
  SceneReflection reflection;
  SceneSmoke smoke;
  MaterialId haloMaterial{};                           // (a pipeline is made for its default state, none is drawn with it) the material the course glow's draws name (an untextured one: the halo shader reads none of it)
  SceneTrails trails;
  SceneSparks sparks;
  view::EffectConstants effects{};                     // the game's numbers the effects' picture reads: the sparks' launch and ageing
  SceneCinematic cinematic;                            // what only the opening cinematic draws (not present in a race)
  SceneMenus menus;                                    // what only a menus' scene draws (not present in a race or the cinematic)
  SceneAnimation animation;                            // the animated props' textures (empty unless a course has them)
};

// The value-by-value hash of a scene: the meshes' vertices and indices, the materials, the texels, the draw tables (the tests and `kamatatool
// frame-hash` compare it; two runs and two compilers give the same value).
std::uint64_t hashScene(const Scene& scene);

}  // namespace kamata::render
