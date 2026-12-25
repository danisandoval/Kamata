#pragma once
// What the renderer is given at load (docs/K3_PLAN.md, 3.6): the meshes the geometry lifters made, the textures expanded to 8-bit RGBA with every mip level made
// (the game's own levels, not filtered), the table that finds a texture by the key a draw names it with, and the material rows. Plain CPU data with no graphics API in it;
// the renderer uploads it. Made once, from the user's disc, by `buildRenderAssets` (render_assets_build.h); nothing here changes during a race (D55).
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "assets/car_extra_hinges.h"
#include "assets/cinematic_character.h"
#include "assets/cinematic_character_draw.h"
#include "assets/effect_words.h"
#include "assets/geometry/car_model.h"
#include "assets/geometry/course_geometry.h"
#include "assets/geometry/car_lod_tables.h"
#include "assets/geometry/course_props.h"
#include "assets/prop_placements.h"
#include "assets/geometry/material.h"
#include "assets/geometry/texture_key.h"
#include "assets/texture/car_lod_rule.h"
#include "assets/texture/course_texture_table.h"
#include "assets/texture/course_texture_variants.h"

namespace kamata::assets {

// A texture with all its mip levels: levels[i] is (width >> i) x (height >> i) texels (at least one), row after row, a word per texel with red in the low byte and
// alpha 0 to 255 (the game's 0x80 is opaque and becomes 255). (A course's textures are not: they stay indexed, `RenderAssets::courseTextures`, and the renderer expands only the rectangle
// their draws sample, `assets::expandTextureRect`; docs/status/k8/memory.md P1.)
struct RenderTexture {
  std::uint32_t width = 0, height = 0;
  std::vector<std::vector<std::uint32_t>> levels;
};

// Textures found by key.
class RenderTextures {
 public:
  void add(const geometry::TextureKey& key, RenderTexture texture);
  const RenderTexture* find(const geometry::TextureKey& key) const;
  std::size_t size() const { return textures_.size(); }
  const std::map<geometry::TextureKey, RenderTexture>& all() const { return textures_; }

 private:
  std::map<geometry::TextureKey, RenderTexture> textures_;
};

// The distinct materials of everything, each once, in the order they were first named.
class MaterialTable {
 public:
  // The row of `material`, adding it when new.
  std::size_t rowOf(const geometry::Material& material);
  std::optional<std::size_t> find(const geometry::Material& material) const;
  const std::vector<geometry::Material>& rows() const { return rows_; }

 private:
  std::vector<geometry::Material> rows_;
  std::map<geometry::Material, std::size_t> index_;
};

// What a car's draw at one level of detail sees in the texture cache once some of its chains have played (car_lod_rule.h): the textures of the keys the parts
// that draw then name, by the index of each in `RenderAssets::carTextures`.
struct RenderCarState {
  unsigned chainsPlayed = 0;
  std::map<geometry::TextureKey, std::uint32_t> textures;
};

// One car of the race: its model and, per level of detail, the cache states its parts draw with (the model's paint, number and colours are in the textures).
// `carTextureIndex` finds a part's texture.
struct RenderCar {
  std::int32_t model = 0;
  std::int32_t bodyVariant = 0;
  std::int32_t partSet = 0;
  std::array<std::vector<RenderCarState>, geometry::kCarLodLevels> levels;
};

// The three points of each of the two tables the car draw projects to find which side of a wheel faces the camera, in the wheel's own frame (docs/formats/CAR_PAINT.md 6):
// table 0 is the wheels 0 and 2's, table 1 the wheels 1 and 3's.
struct WheelFacingPoints {
  std::array<std::array<std::array<float, 3>, 3>, 2> points{};
};

// The sky point projected by the race camera and the glare tint in byte units (COURSE_MODEL.md 12).
struct RenderSun {
  std::array<float, 3> position{};
  std::array<float, 3> colour{};
  bool enabled = false;
};

struct RenderCourse {
  geometry::CourseGeometry geometry;
  geometry::CourseProps props;
  std::vector<PropPlacement> propPlacements;   // where the props stand, in the game's draw order (the course group's list in the executable)
  geometry::TextureKey redrawTexture;          // the picture the window glass's redraw batches are drawn with (`geometry::readRedrawTexture`; it is in `RenderAssets::courseTextures`)
  RenderSun sun;
};

// The pictures the reflection map of every car is made of (docs/formats/ENV_MAP.md 2), expanded to colour with one level: the sky (mode 2's base), and the strips of modes 1, 2 and 3.
// The strips are indexed by the game's reflection mode, as its word table is (`ReflectionRelease::stripTex0`); entry 0 is unused.
struct ReflectionPictures {
  RenderTexture sky;
  std::array<RenderTexture, kReflectionStripEntries> strips;
  bool hasModeThree = false;   // the course's file uploads mode 3's strip picture; when false, `strips[3]` is empty and no race that draws mode 3 is loaded with it (`load::checkModeThreePicture`)
};

// The smoke's three pictures (docs/behaviour/render-smoke.md 2), colour with one level each, 32 x 32: the mask, whose alpha the first sprite of a particle writes into the picture's alpha, and the
// two tint layers the others add through it.
struct SmokeTextures {
  RenderTexture mask, layerOne, layerTwo;
};

// A type of scenery object the race draws (docs/behaviour/scenery-objects.md 2.1): its parts are `RenderScenery::parts[firstPart, firstPart + parts)`, drawn again with the environment pass when `environment`, and its
// textures are found by the key its parts' ranges name (the pictures are cut to what the parts sample, and the parts' coordinates say so: `liftScenery`).
struct RenderSceneryType {
  std::uint32_t type = 0;           // the game's type number, 0 to 0x13
  std::uint32_t firstPart = 0;
  std::uint32_t parts = 0;
  bool environment = false;
  RenderTextures textures;
};

// The scenery objects of the race: entry 0 of the course group's pack as a part set, and the types the race's table of events names, ascending. Empty for a course with no events.
struct RenderScenery {
  std::vector<geometry::CarPart> parts;
  std::vector<RenderSceneryType> types;
};

// The state a menus' model's base draw runs under, as the GS stream of the screen that draws it shows it. `Unset`: no evidence named; the scene refuses the model (`render::detail::addMenuModels`).
// `Blended`: the menus' own context, ALPHA 0x44 and TEST 0x5140D before the base run (prim 0x27C, blended). `Replace`: the race scenery's base (ALPHA 0x64 with FIX 0x80, the alpha test always passing:
// docs/behaviour/scenery-objects.md 6.2), the state the menu models were drawn in before any capture was read.
enum class MenuModelBase : std::uint8_t { Unset, Blended, Replace };

// A menus' model (K8 R1 part 4, `liftMenuEngine`, `liftMenuModel`): the car select's engines, the status report's turntable engine and the awards. The parts of one file, drawn together at one matrix, and the
// pictures its parts' keys name (cut and the parts' coordinates moved, as a scenery type's are). Each part's environment pass adds the map at the part's `reflectionStrength` (docs/formats/MENU_REFLECTION.md 2).
// `base` is chosen by the host that adds the model to a menu set, with the capture that shows it (host/menu_car_set.cpp); the lift leaves it `Unset`.
struct RenderMenuModel {
  std::vector<geometry::CarPart> parts;
  RenderTextures textures;
  MenuModelBase base = MenuModelBase::Unset;
};

// The menus' environment maps (docs/formats/MENU_REFLECTION.md): the 256 x 256 pictures the car select's environment pass reads, expanded to colour with one level: the cars' (entry 744, a studio ceiling's ring of lamps) and the
// engines' (entry 745, a sphere picture of the same studio).
struct MenuReflectionPictures {
  RenderTexture car, engine, award;   // entries 744, 745 and 748 (the trophies' and medals')
};

// The menus' floor as static meshes (K10 car selection): the tile the car select draws along its list and the grid of a platform's glow, each made once at load and drawn by the frame once for every tile or platform
// with the draw's own transform (`render::MenuFloorFrame`). A vertex has the world position the mesh is drawn from (the tile's turned by its pose, the platform's grid in grid units), the vertex colour over 128 (the colour
// table's entry), the platform picture's coordinates, and for a tile's corner whether the colour entry is one `0x257F00` fades by the tile's step and the entry's alpha byte that step is taken off.
struct RenderMenuFloorVertex {
  float position[3] = {};
  float colour[4] = {};
  float uv[2] = {};
  bool fades = false;
  float alphaByte = 0.0f;
};
struct RenderMenuFloorMesh {
  std::vector<RenderMenuFloorVertex> vertices;
  std::vector<std::uint32_t> indices;   // triangles over `vertices`
};

struct RenderAssets {
  RenderCourse course;
  CourseTextures courseTextures;     // the course's own, the props' and the redraw batches' texture, indexed (the renderer expands each in the rectangle its draws sample: docs/status/k8/memory.md P1)
  CourseTextureVariants courseVariants;   // what each of the props file's 24 chains changes in the course's texture pages and palettes (the animated props' textures, D65: `sim::animatedPropsChoice` chooses; empty for a course with none)
  std::map<std::int32_t, geometry::CarModel> carModels;  // by model number, the models of the race only
  std::vector<RenderCar> cars;       // in the race's order
  WheelFacingPoints wheelFacing;     // read from the executable
  CarExtraHinges carExtraHinges{};   // read from the executable: every model's, whichever cars the race has
  geometry::CarLodTables carLod;     // the levels of detail's part ids and chain rows (the same for every model)
  std::vector<RenderTexture> carTextures;  // the cars' textures, each distinct picture once
  MaterialTable materials;           // every material of the course, the props and the car models
  ReflectionPictures reflection;     // the pictures of the cars' reflection map (docs/formats/ENV_MAP.md): the course's file
  SmokeTextures smoke;                // the particles' pictures (docs/formats/SMOKE.md): one file for every course
  EffectWords effects;                // the sparks' constants, read from the executable
  RenderScenery scenery;              // the scenery objects' parts and pictures (K3b W6)
  CinematicCharacterDraw characterDraw;   // the opening cinematic's character: how its passes are drawn and their pictures (docs/formats/CINEMATIC.md 7.7); empty (no pictures, no pass) in a race
  std::vector<RenderMenuModel> menuModels;   // every menus' model (the car select's engines, the turntable's engine, the awards), by the slot the menu set gave it (K8 R1 part 4); empty in a race and in every scene but a menu set's
  RenderMenuFloorMesh menuFloorTile;     // the car select's floor tile (K10): both of the menus' tile meshes in the order they are drawn; empty in a race and in every scene but a menu set's
  RenderMenuFloorMesh menuPlatformGrid;  // the platform glow's 8 by 8 quads in grid units (-4 to 4 in x and z, the platform's height in y), drawn at each platform's place and size; empty without the glow's picture
  RenderTexture menuPlatform;          // the car select's platform glow (K8 R1 part 3, docs/status/k8/r1.md): one picture, no levels below the first; empty (no levels) in a race and in every scene but a menu set's
  MenuReflectionPictures menuReflection;   // the menus' two environment maps (docs/formats/MENU_REFLECTION.md); empty (no levels) in a race and in every scene but a menu set's
  RenderTexture turntableSweep;            // entry 747 (`ReflectionRelease::turntableSweepEntry`): the status report's turntable sweep, an alpha picture with black texels (docs/behaviour/menus/status_report.md,
                                           // "The turntable sweep"); empty in every scene but a menu set that draws the turntable
};

// The index in `RenderAssets::carTextures` of the texture a car's draw at `level` samples for `key` (the key a part's material names) once `chainsPlayed` leading chains
// of the level's list have played (`CarDrawnPart::chainsPlayed`), or nothing when the car has no such state at the level or the state holds no such key.
std::optional<std::uint32_t> carTextureIndex(const RenderCar& car, unsigned level, unsigned chainsPlayed, const geometry::TextureKey& key);

}  // namespace kamata::assets
