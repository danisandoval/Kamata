#pragma once
// The pieces of `prepareScene`, one per subject (internal to the frontend): the textures, the course and its sky, the cars.
#include <optional>
#include <vector>

#include "assets/render_assets.h"
#include "core/status.h"
#include "render/frontend/detail/scene_builder.h"
#include "render/frontend/mip_rule.h"

namespace kamata::render::detail {

// The course's textures in the ascending order of their keys (the order of `assets::CourseTextures`), each as the scene's texture, with the key that finds its id (its position) and whether any
// texel is translucent (expanded alpha below 255). The course's textures stay indexed in the assets: here each has its levels' sizes and no texels; the scene expands only the rectangle its draws
// sample (`applyTextureCrops`, docs/status/k8/memory.md P1), so its translucency is the whole texture's, read from its indices and palette (`assets::hasTranslucentTexel`).
struct TextureTable {
  std::vector<assets::geometry::TextureKey> keys;
  std::vector<SceneTexture> textures;
  std::vector<bool> translucent;
};
TextureTable buildTextures(const assets::CourseTextures& textures);

// The texture id of a key: its position in the ascending list the texture table was made in. Fails for a key the table does not hold.
core::Outcome<TextureId> findTexture(const std::vector<assets::geometry::TextureKey>& keys, const assets::geometry::TextureKey& key);

// One texture as the scene holds it, and whether any texel's alpha is below 255.
SceneTexture toSceneTexture(const assets::RenderTexture& texture);
// A freshly expanded texture hands its mip buffers to the scene.
SceneTexture toSceneTexture(assets::RenderTexture&& texture);
bool isTranslucent(const SceneTexture& texture);

// The course's blocks (passes 0 and 1: the strips, the billboards and the window glass's redraws; the glow and the flares are K3b's) and its sky. Fails for a draw whose texture
// the table lacks.
core::Status addCourse(SceneBuilder& builder, const assets::RenderCourse& course, const TextureTable& textures, MipRule rule);

// The course's props (docs/behaviour/course-draw-passes.md 9): each part of the props file as a mesh and its draws, with the course's textures, and the places the placements put them at. Fails for a part
// whose texture the table lacks, a placement whose kind the game's draw does not handle (`isPlacementKind`) and a props file that lacks a part a lamp, a board or a sign can name (`kLastPropPart`).
core::Status addProps(SceneBuilder& builder, const assets::RenderCourse& course, const TextureTable& textures);

// The cars of the race (`assets.cars`, in the race's order). Call it after the course's textures are in the scene: the cars' textures are appended to the scene's, in the order of `assets.carTextures`; each model's
// parts become meshes once; each car gets, per level of detail, the parts the game's draw sends (`assets::carDrawnParts`) with the textures its paint made for them, and its
// shadow. Fails for a part a model lacks and for a texture a part names that the car's level does not hold (checked for every part the game can send, the hub faces and the
// environment piece included, so no frame meets one).
// `sweep`: the turntable sweep's material (`addTurntableSweepMaterial`), when the scene has the sweep: each car then also gets the sweep's parts (`SceneTurntableSweep::cars`).
core::Status addCars(SceneBuilder& builder, const assets::RenderAssets& assets, std::optional<MaterialId> sweep);

// The status report's turntable sweep (docs/behaviour/menus/status_report.md, "The turntable sweep"): when `assets.turntableSweep` holds the picture, appends it to the scene's textures, adds the sweep's material and marks
// `Scene::menus.sweep` present; returns the material, for `addCars` and `addMenuModels` to build the sweep's parts with. None for assets without the picture (every scene but a turntable set's).
std::optional<MaterialId> addTurntableSweepMaterial(SceneBuilder& builder, const assets::RenderAssets& assets);

// The scenery objects of the race (`assets.scenery`): the pictures of each named type appended to the scene's textures (call it after the cars'), and each part of each type as a mesh with its base draws and, for a type with the
// environment pass, its environment draws. Fails for a key a part's range names that the type's pictures lack.
core::Status addScenery(SceneBuilder& builder, const assets::RenderScenery& scenery);

// The car select's engines (K8 R1 part 4): each engine's parts as the scenery's base pass draws them, its pictures appended to the scene's, in `Scene::menus.models` by slot. Nothing for no engine. With `sweep` (the turntable
// sweep's material), every part's sweep draws too, in `SceneTurntableSweep::models` by slot (`0x224770`).
core::Status addMenuModels(SceneBuilder& builder, const std::vector<assets::RenderMenuModel>& engines, std::optional<MaterialId> sweep);

// The effects' pictures and materials (the smoke's three; K3b W8): appended to the scene's textures after the cars'. Their geometry is not in the scene: a frame makes it (`CommandStream::effects`).
void addEffects(SceneBuilder& builder, const assets::RenderAssets& assets);

// The opening cinematic's character (D875): its pictures appended to the scene's textures after the effects', and a material for each pass of each part and for the shadow (`Scene::cinematic.character`). Nothing for assets with no
// pictures (every race). With the character's parts (`character`, which `prepareScene`'s argument lends) also its static rows and skin data, a mesh of the scene (`render::buildCharacterGeometry`). The skinned vertices are
// the tick's (`CharacterTick`). Fails when the parts do not build.
core::Status addCharacter(SceneBuilder& builder, const assets::CinematicCharacterDraw& draw, const assets::CinematicCharacter* character);

// The menus' car scene's floor (K8 R1 part 2): the material of its tiles' strips (`Scene::menus.floor`) and, when `assets.menuPlatform` holds a picture, the platform glow's (its picture appended to the scene's textures after
// the character's), and the tile's and the platform's static meshes (`assets.menuFloorTile`, `menuPlatformGrid`; K10). Only a menu set asks for it; a frame's requests are `MenuFloorFrame`'s.
void addMenuFloor(SceneBuilder& builder, const assets::RenderAssets& assets);

}  // namespace kamata::render::detail
