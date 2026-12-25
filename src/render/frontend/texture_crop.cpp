#include "render/frontend/texture_crop.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>

#include "assets/texture/texture_rect.h"
#include "render/frontend/detail/scene_parts.h"

namespace kamata::render {

const char* keptWholeName(KeptWhole why) {
  switch (why) {
    case KeptWhole::Unsampled: return "no sampler";
    case KeptWhole::OtherSampler: return "a sampler outside the meshes, glares and strips";
    case KeptWhole::ShiftedCoordinates: return "coordinates shifted at run time";
    case KeptWhole::RegionRepeat: return "region repeat";
    case KeptWhole::RepeatPastEdge: return "a repeat past an edge";
    case KeptWhole::NotPowerOfTwo: return "a size that is not a power of two";
    case KeptWhole::NoSmaller: return "the rectangle is the whole";
    case KeptWhole::FilteredRepeat: return "a repeat (texture filtering)";
    case KeptWhole::Count: break;
  }
  return "?";
}

double cropBorder(std::uint32_t levels) { return 1.5 * static_cast<double>(1u << (levels - 1)); }

void cropAxis(double lo, double hi, bool repeats, std::uint32_t size, std::uint32_t levels, std::uint32_t& origin, std::uint32_t& extent) {
  const std::uint32_t align = 1u << (levels - 1);   // a texel of the chain's last level
  if (size < align || lo > hi) {                    // (an axis the last levels have stopped halving: whole)
    origin = 0;
    extent = size;
    return;
  }
  const double border = cropBorder(levels);
  const double first0 = std::floor((lo - border) / align) * align, last0 = std::ceil((hi + border) / align) * align;
  if (repeats && (first0 < 0.0 || last0 > size)) {   // a repeat would cross the edge there: the axis whole
    origin = 0;
    extent = size;
    return;
  }
  const auto first = static_cast<std::uint32_t>(std::max(0.0, first0)), last = static_cast<std::uint32_t>(std::min(double(size), last0));
  std::uint32_t power = align;
  while (power < last - first) power <<= 1;
  extent = std::min(power, size);
  origin = std::min(first, size - extent);   // (a multiple of the extent's alignment: both are powers of two no larger than the size)
}

namespace {

// One axis of a texture's box: the texel coordinates its samplers read, and whether one of them repeats on the axis (then the rectangle may not stop short of an edge it would cross).
struct AxisBox {
  double lo = std::numeric_limits<double>::infinity();
  double hi = -std::numeric_limits<double>::infinity();
  bool repeats = false;
};

struct TextureBox {
  AxisBox u, v;
  bool sampled = false;
  std::optional<KeptWhole> whole;   // a sampler that cannot be bounded
};

// The boxes of every texture of a scene, sampler by sampler.
class SamplerBoxes {
 public:
  SamplerBoxes(const Scene& scene, CropOptions options) : scene_(scene), options_(options), boxes_(scene.textures.size()) {}

  void keepWhole(MaterialId material, KeptWhole why) {
    if (const auto t = textureOf(material)) mark(*t, why);
  }
  void keepTextureWhole(TextureId texture, KeptWhole why) {
    if (texture != kNoTexture && static_cast<std::size_t>(texture) < boxes_.size()) mark(static_cast<std::size_t>(texture), why);
  }
  // Every item of `draws` kept whole (a draw whose coordinates the frame or the shader makes).
  void keepWhole(const MeshDraws& draws, KeptWhole why) {
    for (const MeshItem& item : draws.items) keepWhole(item.material, why);
  }
  // A sampler of `material` reading the coordinates [uMin, uMax] x [vMin, vMax] (0 to 1 across the texture).
  void sample(MaterialId material, double uMin, double uMax, double vMin, double vMax) {
    const auto t = textureOf(material);
    if (!t) return;
    const Material& m = scene_.materials[static_cast<std::size_t>(material)];
    const SceneTexture& texture = scene_.textures[*t];
    if (texture.levels.empty()) return;
    TextureBox& box = boxes_[*t];
    box.sampled = true;
    const auto axis = [&](AxisBox& to, Wrap wrap, double lo, double hi, double size, std::uint16_t regionMin, std::uint16_t regionMax) {
      lo *= size;
      hi *= size;
      switch (wrap) {
        case Wrap::Repeat:
          if (lo < 0.0 || hi > size) return mark(*t, KeptWhole::RepeatPastEdge);
          if (options_.wholeRepeatAxes) return mark(*t, KeptWhole::FilteredRepeat);
          to.repeats = true;
          break;
        case Wrap::Clamp:
          lo = std::clamp(lo, 0.0, size);
          hi = std::clamp(hi, 0.0, size);
          break;
        case Wrap::RegionClamp: {
          const double first = regionMin + 0.5, last = regionMax + 0.5;   // the shader clamps to the region's texels' centres
          lo = std::clamp(lo, first, last);
          hi = std::clamp(hi, first, last);
          break;
        }
        case Wrap::RegionRepeat: return mark(*t, KeptWhole::RegionRepeat);
      }
      to.lo = std::min(to.lo, lo);
      to.hi = std::max(to.hi, hi);
    };
    axis(box.u, m.wrapU, uMin, uMax, texture.levels[0].width, m.regionMinU, m.regionMaxU);
    axis(box.v, m.wrapV, vMin, vMax, texture.levels[0].height, m.regionMinV, m.regionMaxV);
  }
  void sampleVertices(MaterialId material, std::span<const SceneVertex> vertices, std::span<const std::uint32_t> indices) {
    if (!textureOf(material) || indices.empty()) return;
    double u0 = std::numeric_limits<double>::infinity(), u1 = -u0, v0 = u0, v1 = -u0;
    for (const std::uint32_t index : indices) {
      if (index >= vertices.size()) continue;   // (an index past the vertices: the frame and the executor refuse it when it is drawn; it samples nothing)
      const float* uv = vertices[index].uv;
      u0 = std::min(u0, double{uv[0]});
      u1 = std::max(u1, double{uv[0]});
      v0 = std::min(v0, double{uv[1]});
      v1 = std::max(v1, double{uv[1]});
    }
    sample(material, u0, u1, v0, v1);
  }
  void draws(const MeshDraws& draws) {
    if (static_cast<std::size_t>(draws.mesh) >= scene_.meshes.size()) return;   // (a mesh the scene lacks: the executor refuses the draw; it samples nothing)
    const SceneMesh& mesh = scene_.meshes[static_cast<std::size_t>(draws.mesh)];
    for (const MeshItem& item : draws.items) {
      if (item.glass) {   // shifted by where the camera is (`Draw::uvShift`)
        keepWhole(item.material, KeptWhole::ShiftedCoordinates);
        continue;
      }
      const std::size_t first = std::min<std::size_t>(item.firstIndex, mesh.indices.size());
      const std::size_t count = std::min<std::size_t>(item.indexCount, mesh.indices.size() - first);
      sampleVertices(item.material, mesh.vertices, std::span<const std::uint32_t>(mesh.indices).subspan(first, count));
    }
  }

  TextureCrops finish() const {
    TextureCrops out(boxes_.size());
    for (std::size_t t = 0; t < boxes_.size(); ++t) {
      const TextureBox& box = boxes_[t];
      if (box.whole) {
        out[t].why = *box.whole;
        continue;
      }
      if (!box.sampled) continue;
      const SceneTexture& texture = scene_.textures[t];
      const std::uint32_t width = texture.levels[0].width, height = texture.levels[0].height;
      const auto pow2 = [](std::uint32_t n) { return n != 0 && (n & (n - 1)) == 0; };
      if (!pow2(width) || !pow2(height)) {
        out[t].why = KeptWhole::NotPowerOfTwo;
        continue;
      }
      const std::uint32_t levels = static_cast<std::uint32_t>(texture.levels.size());
      CropRect rect;
      cropAxis(box.u.lo, box.u.hi, box.u.repeats, width, levels, rect.x, rect.width);
      cropAxis(box.v.lo, box.v.hi, box.v.repeats, height, levels, rect.y, rect.height);
      if (rect.width == width && rect.height == height) {
        out[t].why = KeptWhole::NoSmaller;
        continue;
      }
      out[t].rect = rect;
    }
    return out;
  }

 private:
  std::optional<std::size_t> textureOf(MaterialId material) const {
    if (material == kNoMaterial || static_cast<std::size_t>(material) >= scene_.materials.size()) return std::nullopt;   // (a material the scene lacks: the executor refuses it)
    const TextureId texture = scene_.materials[static_cast<std::size_t>(material)].texture;
    if (texture == kNoTexture || static_cast<std::size_t>(texture) >= boxes_.size()) return std::nullopt;   // (an untextured material, or a texture the scene lacks: `materialRows` refuses it)
    return static_cast<std::size_t>(texture);
  }
  void mark(std::size_t texture, KeptWhole why) {
    if (!boxes_[texture].whole) boxes_[texture].whole = why;
  }

  const Scene& scene_;
  CropOptions options_;
  std::vector<TextureBox> boxes_;
};

std::uint64_t wholeBytes(std::uint32_t width, std::uint32_t height, std::size_t levels) {
  std::uint64_t bytes = 0;
  for (std::size_t l = 0; l < levels; ++l) bytes += std::uint64_t{std::max(1u, width >> l)} * std::max(1u, height >> l) * 4;
  return bytes;
}
std::uint64_t heldBytes(const SceneTexture& texture) {
  std::uint64_t bytes = 0;
  for (const SceneTextureLevel& level : texture.levels) bytes += std::uint64_t{level.width} * level.height * 4;
  return bytes;
}

// The meshes' items of the scene's draw tables: their coordinates.
void sampleMeshDraws(SamplerBoxes& boxes, const std::vector<std::array<MeshDraws, 2>>& courseBlocks, const std::vector<MeshDraws>& sky, const SceneProps& props, const std::vector<SceneCar>& cars, const SceneScenery& scenery,
                     const std::vector<SceneMenuModel>& menuModels) {
  for (const auto& passes : courseBlocks) {
    for (const MeshDraws& draws : passes) boxes.draws(draws);
  }
  for (const MeshDraws& draws : sky) boxes.draws(draws);
  for (const MeshDraws& draws : props.parts) boxes.draws(draws);
  for (const SceneCar& car : cars) {
    for (const auto& level : car.levels) {
      for (const SceneCarPart& part : level) boxes.draws(part.draws);   // (the environment draws read the reflection map, not their material's picture: below)
    }
    boxes.draws(car.shadow);
  }
  for (const SceneSceneryType& type : scenery.types) {
    for (const SceneSceneryPart& part : type.parts) boxes.draws(part.draws);   // (and the environment draws: the reflection map)
  }
  for (const SceneMenuModel& model : menuModels) {
    for (const SceneSceneryPart& part : model.parts) boxes.draws(part.draws);   // (and the environment draws: the menus' maps)
  }
}

// The course's glares (their rectangle of the picture) and blinking strips (their own vertices).
void sampleLamps(SamplerBoxes& boxes, const std::vector<SceneBlockLamps>& courseLamps) {
  for (const SceneBlockLamps& block : courseLamps) {
    for (const SceneGlare& glare : block.glares) {
      boxes.sample(glare.material, std::min(glare.uv[0][0], glare.uv[1][0]), std::max(glare.uv[0][0], glare.uv[1][0]), std::min(glare.uv[0][1], glare.uv[1][1]), std::max(glare.uv[0][1], glare.uv[1][1]));
    }
    for (const SceneBlinkStrips& strips : block.strips) boxes.sampleVertices(strips.material, strips.vertices, strips.indices);
  }
}

// The samplers whose coordinates the frame or the shader makes, of the race's parts: their pictures whole. The cars' reflection maps are read by the cars' and the scenery's environment draws and the menus'
// models (a scene with none of them reads none, and its ids are the defaults: 0); the smoke's pictures by the cars' smoke.
void keepRaceSamplersWhole(SamplerBoxes& boxes, const std::vector<SceneCar>& cars, const SceneScenery& scenery, const std::vector<SceneMenuModel>& menuModels, const SceneReflection& reflection, const SceneSmoke& smoke,
                           const SceneTrails& trails, const SceneSparks& sparks) {
  if (!cars.empty() || !scenery.types.empty() || !menuModels.empty()) {
    boxes.keepTextureWhole(reflection.sky, KeptWhole::OtherSampler);
    for (std::size_t mode = 1; mode < reflection.strips.size(); ++mode) boxes.keepTextureWhole(reflection.strips[mode], KeptWhole::OtherSampler);   // (entry 0 is no picture)
  }
  if (reflection.hasMenu) {
    boxes.keepTextureWhole(reflection.menuCar, KeptWhole::OtherSampler);
    boxes.keepTextureWhole(reflection.menuEngine, KeptWhole::OtherSampler);
  }
  if (reflection.hasMenuAward) boxes.keepTextureWhole(reflection.menuAward, KeptWhole::OtherSampler);
  if (!cars.empty()) {
    for (const MaterialId material : {smoke.mask, smoke.layerOne, smoke.layerTwo, trails.material, sparks.material}) boxes.keepWhole(material, KeptWhole::OtherSampler);
  }
}

void keepCinematicWhole(SamplerBoxes& boxes, const SceneCharacter& character) {
  if (!character.present) return;
  for (const SceneCharacterPart& part : character.parts) {
    for (const MaterialId material : {part.own, part.prelude, part.environment}) boxes.keepWhole(material, KeptWhole::OtherSampler);
  }
  boxes.keepWhole(character.shadow, KeptWhole::OtherSampler);
}

void keepMenusWhole(SamplerBoxes& boxes, const SceneMenuFloor& floor, const SceneTurntableSweep& sweep) {
  if (floor.present) {
    boxes.keepWhole(floor.material, KeptWhole::OtherSampler);
    if (floor.hasPlatform) boxes.keepWhole(floor.platform, KeptWhole::OtherSampler);
  }
  if (sweep.present) {   // its coordinates come from the world (the sweep's band of light)
    boxes.keepTextureWhole(sweep.picture, KeptWhole::OtherSampler);
    boxes.keepWhole(sweep.material, KeptWhole::OtherSampler);
    for (const auto& parts : sweep.cars) {
      for (const SceneSweepPart& part : parts) boxes.keepWhole(part.draws, KeptWhole::OtherSampler);
    }
    for (const auto& parts : sweep.models) {
      for (const MeshDraws& draws : parts) boxes.keepWhole(draws, KeptWhole::OtherSampler);
    }
  }
}

}  // namespace

TextureCrops planTextureCrops(const Scene& scene, CropOptions options) {
  // Every field of the scene, so that a new one does not compile until it is handled here (as `hashScene` binds them).
  const auto& [meshes, materials, textures, courseBlocks, sun, courseLamps, sky, cars, props, scenery, shadowMaterial, wheelFacing, reflection, smoke, haloMaterial, trails, sparks, effects, cinematic, menus,
               animation] = scene;
  static_cast<void>(animation);   // the animated variants are made after the plan (`addAnimatedVariants`), each cut with the same rule (`cropAxis`)
  // Read through the samplers below, not samplers themselves: the meshes, the materials and the textures.
  static_cast<void>(meshes), static_cast<void>(materials), static_cast<void>(textures);
  // Sample no texture: the shadow volumes and the course glow's halo (their passes read none; an untextured material each in every scene the builder makes), the wheels' facing points and the effects'
  // numbers.
  static_cast<void>(sun), static_cast<void>(shadowMaterial), static_cast<void>(haloMaterial), static_cast<void>(wheelFacing), static_cast<void>(effects);
  SamplerBoxes boxes(scene, options);
  const auto& [character] = cinematic;
  const auto& [floor, models, sweep] = menus;
  sampleMeshDraws(boxes, courseBlocks, sky, props, cars, scenery, models);
  sampleLamps(boxes, courseLamps);
  keepRaceSamplersWhole(boxes, cars, scenery, models, reflection, smoke, trails, sparks);
  keepCinematicWhole(boxes, character);
  keepMenusWhole(boxes, floor, sweep);
  return boxes.finish();
}

std::string TextureCropStats::summary() const {
  const auto mb = [](std::uint64_t bytes) { return static_cast<double>(bytes) / 1048576.0; };
  char text[600];
  int at = std::snprintf(text, sizeof text, "textures cut to what their draws sample: %zu; course %.1f MB of %.1f whole, others %.1f MB of %.1f; kept whole:", cropped, mb(course.held), mb(course.whole), mb(other.held),
                         mb(other.whole));
  for (std::size_t i = 0; i < kKeptWholeReasons && at > 0 && static_cast<std::size_t>(at) < sizeof text; ++i) {
    if (keptWhole[i] == 0) continue;
    at += std::snprintf(text + at, sizeof text - static_cast<std::size_t>(at), " %zu (%.1f MB) %s;", keptWhole[i], mb(keptWholeBytes[i]), keptWholeName(static_cast<KeptWhole>(i)));
  }
  if (variantTextures != 0 && at >= 0 && static_cast<std::size_t>(at) < sizeof text) std::snprintf(text + at, sizeof text - static_cast<std::size_t>(at), " animated variants: %zu textures, %.1f MB;", variantTextures, mb(variantBytes));
  return text;
}

core::Outcome<TextureCropStats> applyTextureCrops(Scene& scene, std::span<const IndexedTexture> indexed, CropOptions options) {
  using Result = core::Outcome<TextureCropStats>;
  std::vector<const assets::CourseTexture*> sources(scene.textures.size(), nullptr);
  for (const IndexedTexture& source : indexed) {
    const auto id = static_cast<std::size_t>(source.id);
    if (source.texture == nullptr || id >= scene.textures.size()) return Result::failure("indexed texture " + std::to_string(id) + ": the scene has " + std::to_string(scene.textures.size()) + " textures");
    const SceneTexture& sized = scene.textures[id];
    bool fits = sized.levels.size() == source.texture->levels.size() && sources[id] == nullptr;
    for (std::size_t l = 0; fits && l < sized.levels.size(); ++l) {
      fits = sized.levels[l].texels.empty() && sized.levels[l].width == source.texture->levels[l].width && sized.levels[l].height == source.texture->levels[l].height;
    }
    if (!fits) return Result::failure("indexed texture " + std::to_string(id) + ": the scene's texture there is not its levels' sizes without texels (or it is named twice)");
    sources[id] = source.texture;
  }
  const TextureCrops crops = planTextureCrops(scene, options);
  TextureCropStats stats;
  for (std::size_t t = 0; t < scene.textures.size(); ++t) {
    const TextureCrop& crop = crops[t];
    const std::uint32_t width = scene.textures[t].levels.empty() ? 0u : scene.textures[t].levels[0].width, height = scene.textures[t].levels.empty() ? 0u : scene.textures[t].levels[0].height;
    const std::size_t levels = scene.textures[t].levels.size();
    if (sources[t] != nullptr && levels != 0) {
      const CropRect area = crop.rect ? *crop.rect : CropRect{0, 0, width, height};
      auto expanded = assets::expandTextureRect(*sources[t], area.x, area.y, area.width, area.height);
      if (!expanded.ok()) return Result::failure("texture " + std::to_string(t) + ": " + expanded.error);
      scene.textures[t] = detail::toSceneTexture(std::move(expanded.value));
      if (crop.rect) scene.textures[t].crop = {crop.rect->x, crop.rect->y, width, height};
    } else if (crop.rect) {
      scene.textures[t] = cropTexture(scene.textures[t], *crop.rect);
    }
    TextureCropStats::Bytes& bytes = sources[t] != nullptr ? stats.course : stats.other;
    const std::uint64_t whole = wholeBytes(width, height, levels);
    bytes.whole += whole;
    bytes.held += heldBytes(scene.textures[t]);
    if (crop.rect) {
      ++stats.cropped;
    } else {
      ++stats.keptWhole[static_cast<std::size_t>(crop.why)];
      stats.keptWholeBytes[static_cast<std::size_t>(crop.why)] += whole;
    }
  }
  return Result::success(stats);
}

SceneTexture cropTexture(const SceneTexture& texture, const CropRect& rect) {
  SceneTexture out;
  out.crop = {rect.x, rect.y, texture.levels.empty() ? 0u : texture.levels[0].width, texture.levels.empty() ? 0u : texture.levels[0].height};
  for (std::size_t l = 0; l < texture.levels.size(); ++l) {
    const SceneTextureLevel& from = texture.levels[l];
    SceneTextureLevel level;
    level.width = std::max(1u, rect.width >> l);
    level.height = std::max(1u, rect.height >> l);
    if (!from.texels.empty()) {   // (a level with no texels stays without: never zeros an upload would take for the picture)
      const std::uint32_t x = rect.x >> l, y = rect.y >> l;
      level.texels.resize(std::size_t{level.width} * level.height);
      for (std::uint32_t row = 0; row < level.height; ++row) {
        const std::uint32_t* src = from.texels.data() + std::size_t{y + row} * from.width + x;
        std::copy(src, src + level.width, level.texels.data() + std::size_t{row} * level.width);
      }
    }
    out.levels.push_back(std::move(level));
  }
  return out;
}

}  // namespace kamata::render
