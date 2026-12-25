#include "core/hash.h"
#include "core/value_hash.h"
#include "render/frontend/character_geometry.h"
#include "render/frontend/scene.h"

namespace kamata::render {

namespace {

using core::mixValue;

// Each hasher unpacks its struct by structured binding, which names every member: one added to the struct stops the build until it is hashed. The
// size beside each is a second guard on the layout. A vector is hashed by its element count, never its capacity.
static_assert(sizeof(SceneVertex) == 60);
std::uint64_t mixVertex(std::uint64_t h, const SceneVertex& vertex) {
  const auto& [position, normal, colour, uv, colourB] = vertex;
  for (const float v : position) h = mixValue(h, v);
  for (const float v : normal) h = mixValue(h, v);
  for (const float v : colour) h = mixValue(h, v);
  for (const float v : uv) h = mixValue(h, v);
  for (const float v : colourB) h = mixValue(h, v);
  return h;
}

std::uint64_t mixMesh(std::uint64_t h, const SceneMesh& mesh) {
  const auto& [vertices, indices] = mesh;
  h = mixValue(h, static_cast<std::uint64_t>(vertices.size()));
  for (const SceneVertex& vertex : vertices) h = mixVertex(h, vertex);
  h = mixValue(h, static_cast<std::uint64_t>(indices.size()));
  for (const std::uint32_t index : indices) h = mixValue(h, index);
  return h;
}

static_assert(sizeof(MeshItem) == 28);
std::uint64_t mixDraws(std::uint64_t h, const MeshDraws& draws) {
  const auto& [mesh, items] = draws;
  h = mixValue(mixValue(h, mesh), static_cast<std::uint64_t>(items.size()));
  for (const MeshItem& item : items) {
    const auto& [firstIndex, indexCount, material, tableType, glass, glassPoint] = item;
    h = mixValue(mixValue(mixValue(mixValue(mixValue(h, firstIndex), indexCount), material), tableType), glass);
    for (const float x : glassPoint) h = mixValue(h, x);
  }
  return h;
}

std::uint64_t mixDrawList(std::uint64_t h, const std::vector<MeshDraws>& list) {
  h = mixValue(h, static_cast<std::uint64_t>(list.size()));
  for (const MeshDraws& draws : list) h = mixDraws(h, draws);
  return h;
}

std::uint64_t mixTexture(std::uint64_t h, const SceneTexture& texture) {
  const auto& [levels, crop, storage] = texture;
  h = mixValue(h, static_cast<std::uint64_t>(levels.size()));
  for (const SceneTextureLevel& level : levels) {
    const auto& [width, height, texels, blocks, alpha] = level;
    h = mixValue(mixValue(h, width), height);
    for (const std::uint32_t texel : texels) h = mixValue(h, texel);
    for (const std::uint8_t byte : blocks) h = mixValue(h, byte);   // (empty in an RGBA8 texture: it hashes as before)
    for (const std::uint8_t byte : alpha) h = mixValue(h, byte);
  }
  if (storage != TextureStorage::Rgba8) h = mixValue(h, static_cast<std::uint64_t>(storage));
  if (crop.cropped()) h = mixValue(mixValue(mixValue(mixValue(h, crop.x), crop.y), crop.fullWidth), crop.fullHeight);   // (a whole texture hashes as before)
  return h;
}

std::uint64_t mixCar(std::uint64_t h, const SceneCar& car) {
  const auto& [model, hinges, levels, shadow, trails, wheelRadius] = car;
  for (const SceneCarHinge& one : hinges) {
    const auto& [present, turn, hinge, hasFixedTurn, fixedTurn] = one;
    h = mixValue(mixValue(mixValue(mixValue(mixValue(mixValue(mixValue(h, present), turn), hinge[0]), hinge[1]), hinge[2]), hasFixedTurn), fixedTurn);
  }
  h = mixValue(mixValue(h, model), wheelRadius);
  h = mixValue(h, static_cast<std::uint64_t>(trails.size()));
  for (const SceneTrailRibbon& ribbon : trails) {
    h = mixValue(h, ribbon.channel);
    for (const float lane : ribbon.a) h = mixValue(h, lane);
    for (const float lane : ribbon.b) h = mixValue(h, lane);
    for (const std::uint8_t byte : ribbon.colourA) h = mixValue(h, byte);
    for (const std::uint8_t byte : ribbon.colourB) h = mixValue(h, byte);
  }
  for (const std::vector<SceneCarPart>& parts : levels) {
    h = mixValue(h, static_cast<std::uint64_t>(parts.size()));
    for (const SceneCarPart& part : parts) {
      const auto& [frame, frameIndex, draws, kind, pass, environment] = part;
      h = mixDraws(mixValue(mixDraws(mixValue(mixValue(h, frame), frameIndex), draws), kind), environment);
      h = mixValue(h, pass);
    }
  }
  return mixDraws(h, shadow);
}

std::uint64_t mixProps(std::uint64_t h, const SceneProps& props) {
  const auto& [parts, places] = props;
  h = mixDrawList(h, parts);
  h = mixValue(h, static_cast<std::uint64_t>(places.size()));
  for (const ScenePropPlace& place : places) {
    const auto& [kind, pose] = place;
    h = mixValue(h, kind);
    for (const core::Vec4& row : pose.row) h = mixValue(mixValue(mixValue(mixValue(h, row.x), row.y), row.z), row.w);
  }
  return h;
}

std::uint64_t mixScenery(std::uint64_t h, const SceneScenery& scenery) {
  const auto& [types] = scenery;
  h = mixValue(h, static_cast<std::uint64_t>(types.size()));
  for (const SceneSceneryType& type : types) {
    const auto& [present, parts] = type;
    h = mixValue(mixValue(h, present), static_cast<std::uint64_t>(parts.size()));
    for (const SceneSceneryPart& part : parts) {
      const auto& [draws, environment] = part;
      h = mixDraws(mixDraws(h, draws), environment);
    }
  }
  return h;
}

std::uint64_t mixLamps(std::uint64_t h, const SceneBlockLamps& block) {
  const auto& [lamps, glares, strips] = block;
  h = mixValue(h, static_cast<std::uint64_t>(lamps.size()));
  for (const SceneLamp& lamp : lamps) {
    const auto& [position, colour, haloAlpha] = lamp;
    for (const float v : position) h = mixValue(h, v);
    for (const std::uint8_t b : colour) h = mixValue(h, b);
    h = mixValue(h, haloAlpha);
  }
  h = mixValue(h, static_cast<std::uint64_t>(glares.size()));
  for (const SceneGlare& glare : glares) {
    const auto& [material, anchor, corner, uv, phase, selector] = glare;
    h = mixValue(h, material);
    for (const float v : anchor) h = mixValue(h, v);
    for (const auto& c : corner) for (const float v : c) h = mixValue(h, v);
    for (const auto& c : uv) for (const float v : c) h = mixValue(h, v);
    h = mixValue(mixValue(h, phase), selector);
  }
  h = mixValue(h, static_cast<std::uint64_t>(strips.size()));
  for (const SceneBlinkStrips& batch : strips) {
    const auto& [material, vertices, phase, indices] = batch;
    h = mixValue(mixValue(h, material), static_cast<std::uint64_t>(vertices.size()));
    for (const SceneVertex& vertex : vertices) {
      for (const float v : vertex.position) h = mixValue(h, v);
      for (const float v : vertex.uv) h = mixValue(h, v);
    }
    for (const std::int16_t p : phase) h = mixValue(h, p);
    h = mixValue(h, static_cast<std::uint64_t>(indices.size()));
    for (const std::uint32_t index : indices) h = mixValue(h, index);
  }
  return h;
}

// The scene's hash is made group by group, in the order the groups were added to it (a scene that lacks a group hashes as it did before the group: no version moved). A group that only one caller
// uses (the cinematic's, the menus') is hashed only when it is present.

// A list: its element count, then each element (never the capacity).
template <class T, class Mix>
std::uint64_t mixList(std::uint64_t h, const std::vector<T>& list, Mix mix) {
  h = mixValue(h, static_cast<std::uint64_t>(list.size()));
  for (const T& element : list) h = mix(h, element);
  return h;
}

std::uint64_t mixReflection(std::uint64_t h, const SceneReflection& reflection) {
  h = mixValue(h, reflection.sky);
  for (const TextureId strips : reflection.strips) h = mixValue(h, strips);
  if (reflection.hasMenu) h = mixValue(mixValue(h, reflection.menuCar), reflection.menuEngine);   // a scene with no menu maps hashes as it did before them (no version moved)
  if (reflection.hasMenuAward) h = mixValue(h, reflection.menuAward);   // (nor one without the awards' map)
  return h;
}

std::uint64_t mixEffects(std::uint64_t h, const view::EffectConstants& effects) {
  for (const float word : {effects.launch.sidewaysDivisor, effects.launch.verticalDivisor, effects.launch.verticalOffset, effects.gravity, effects.velocityFloor, effects.referenceFocal}) h = mixValue(h, word);
  return h;
}

std::uint64_t mixCharacter(std::uint64_t h, const SceneCharacter& character) {
  if (!character.present) return h;   // a scene with no character hashes as it did before the cinematic's (no version moved)
  for (const SceneCharacterPart& part : character.parts) h = mixValue(mixValue(mixValue(h, part.own), part.prelude), part.environment);
  h = mixValue(h, character.shadow);
  if (character.geometry != nullptr) {   // (the rows are the scene's mesh, hashed with the meshes: the slots' layout and whether the GPU may skin are what is left)
    const SceneCharacterGeometry& g = *character.geometry;
    h = mixValue(mixValue(h, g.mesh), g.slotCount);
    for (const CharacterPartLayout& p : g.parts) {
      for (const std::uint32_t word : {p.slotBase, p.slotCount, p.ownFirstIndex, p.ownIndexCount, p.environmentFirstIndex, p.environmentIndexCount}) h = mixValue(h, word);
    }
    h = mixValue(h, g.gpuRefusal.empty());   // (whether the GPU may skin, not the reason's text)
  }
  return h;
}

std::uint64_t mixMenuFloor(std::uint64_t h, const SceneMenuFloor& floor) {
  if (!floor.present) return h;   // a scene with no menu floor hashes as it did before the menus' scenes (no version moved)
  h = mixValue(mixValue(mixValue(h, floor.material), floor.tile), floor.tileIndexCount);
  if (floor.hasPlatform) h = mixValue(mixValue(mixValue(h, floor.platform), floor.platformGrid), floor.platformIndexCount);
  return h;
}

std::uint64_t mixMenuModels(std::uint64_t h, const std::vector<SceneMenuModel>& models) {
  if (models.empty()) return h;   // a scene with no menu engines hashes as it did before them (no version moved)
  h = mixValue(h, static_cast<std::uint64_t>(models.size()));
  for (const SceneMenuModel& engine : models) {
    h = mixValue(h, static_cast<std::uint64_t>(engine.parts.size()));
    for (const SceneSceneryPart& part : engine.parts) h = mixDraws(mixDraws(h, part.draws), part.environment);
  }
  return h;
}

std::uint64_t mixAnimation(std::uint64_t h, const SceneAnimation& animation) {
  if (animation.empty()) return h;   // a scene with no animated textures hashes as it did before them (no version moved)
  h = mixValue(h, static_cast<std::uint64_t>(animation.materials.size()));
  for (const SceneAnimatedMaterial& m : animation.materials) h = mixValue(mixValue(mixValue(h, m.base), m.patch), m.first);
  for (const MaterialId variant : animation.variants) h = mixValue(h, variant);
  return h;
}

std::uint64_t mixTurntableSweep(std::uint64_t h, const SceneTurntableSweep& sweep) {
  if (!sweep.present) return h;   // a scene with no turntable sweep hashes as it did before it (no version moved)
  const auto& [present, picture, material, sweepCars, sweepModels] = sweep;
  h = mixValue(mixValue(mixValue(h, present), picture), material);
  h = mixValue(h, static_cast<std::uint64_t>(sweepCars.size()));
  for (const std::vector<SceneSweepPart>& parts : sweepCars) {
    h = mixValue(h, static_cast<std::uint64_t>(parts.size()));
    for (const SceneSweepPart& part : parts) h = mixDraws(mixValue(mixValue(h, part.frame), part.frameIndex), part.draws);
  }
  h = mixValue(h, static_cast<std::uint64_t>(sweepModels.size()));
  for (const std::vector<MeshDraws>& parts : sweepModels) {
    h = mixValue(h, static_cast<std::uint64_t>(parts.size()));
    for (const MeshDraws& draws : parts) h = mixDraws(h, draws);
  }
  return h;
}

std::uint64_t mixWheelFacing(std::uint64_t h, const SceneWheelFacing& wheelFacing) {
  for (const auto& table : wheelFacing.points) {
    for (const auto& point : table) {
      for (const float coordinate : point) h = mixValue(h, coordinate);
    }
  }
  return h;
}

}  // namespace

std::uint64_t hashScene(const Scene& scene) {
  // Every field of the scene, and of the cinematic's and the menus' records, is named, so that one added does not compile until it is hashed here.
  const auto& [meshes, materials, textures, courseBlocks, sun, courseLamps, sky, cars, props, scenery, shadowMaterial, wheelFacing, reflection, smoke, haloMaterial, trails, sparks, effects, cinematic, menus, animation] = scene;
  const auto& [character] = cinematic;
  const auto& [floor, models, sweep] = menus;
  std::uint64_t h = mixValue(core::kFnvOffset, kSceneVersion);
  h = mixList(h, meshes, mixMesh);
  h = mixList(h, materials, [](std::uint64_t acc, const Material& material) { return mixValue(acc, hashMaterial(material)); });
  h = mixList(h, textures, mixTexture);
  h = mixList(h, courseBlocks, [](std::uint64_t acc, const std::array<MeshDraws, 2>& passes) { return mixDraws(mixDraws(acc, passes[0]), passes[1]); });
  if (sun.enabled) {
    for (float v : sun.position) h = mixValue(h, v);
    for (float v : sun.colour) h = mixValue(h, v);
  }
  h = mixList(h, courseLamps, mixLamps);
  h = mixDrawList(h, sky);
  h = mixList(h, cars, mixCar);
  h = mixProps(h, props);
  h = mixScenery(h, scenery);
  h = mixValue(mixValue(h, shadowMaterial), haloMaterial);
  h = mixReflection(h, reflection);
  h = mixValue(mixValue(mixValue(h, smoke.mask), smoke.layerOne), smoke.layerTwo);
  h = mixValue(h, trails.material);
  h = mixValue(h, sparks.material);
  h = mixEffects(h, effects);
  h = mixCharacter(h, character);
  h = mixMenuFloor(h, floor);
  h = mixMenuModels(h, models);
  h = mixAnimation(h, animation);
  h = mixTurntableSweep(h, sweep);
  return mixWheelFacing(h, wheelFacing);
}

}  // namespace kamata::render
