#include "render/frontend/scene_animation.h"

#include <algorithm>
#include <tuple>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "assets/texture/texture_rect.h"
#include "core/contract.h"
#include "render/frontend/detail/scene_parts.h"
#include "render/frontend/texture_crop.h"
#include "view/view_facts.h"

namespace kamata::render {

static_assert(static_cast<std::int32_t>(variantCount(AnimatedPatch::Small)) == view::kPropSmallFrames && static_cast<std::int32_t>(variantCount(AnimatedPatch::Big)) == view::kPropBigPictures, "the scene's variants are the view's choice ranges");
static_assert(variantCount(AnimatedPatch::Small) + 1 == assets::kPropSmallChains && variantCount(AnimatedPatch::Big) + 1 == assets::kPropBigChains, "the scene's variants are the props file's chains less the defaults");

MaterialId SceneAnimation::choose(MaterialId material, std::int32_t smallFrame, std::int32_t bigPicture) const {
  const auto at = std::lower_bound(materials.begin(), materials.end(), material, [](const SceneAnimatedMaterial& m, MaterialId wanted) { return m.base < wanted; });
  if (at == materials.end() || at->base != material) return material;
  if (!inRange(smallFrame, bigPicture)) core::contractViolation("SceneAnimation::choose: the choice is outside the game's chains (buildFrame refuses such facts)");
  const std::int32_t chain = at->patch == AnimatedPatch::Small ? smallFrame : bigPicture;
  return chain == 0 ? material : variants[at->first + static_cast<std::uint32_t>(chain) - 1];
}

namespace {

using Box = assets::CourseTextureVariants::Box;
constexpr int kPatches = 2;
constexpr int kNone = -1;

// Where the patches change one course texture: the box of the page's texels each changes and whether it changes the palette (then every texel).
struct TextureInfo {
  std::vector<Box> boxes[kPatches];
  bool wholePalette[kPatches] = {false, false};
  bool animated() const { return !boxes[0].empty() || !boxes[1].empty() || wholePalette[0] || wholePalette[1]; }
};

// A rectangle of texels of a texture, as the triangles read it.
struct TexelBox {
  double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
  void add(const TexelBox& other) {
    u0 = std::min(u0, other.u0);
    u1 = std::max(u1, other.u1);
    v0 = std::min(v0, other.v0);
    v1 = std::max(v1, other.v1);
  }
};

// The texels one axis of a material reads between the coordinates lo and hi (0 to 1), by the material's wrap as `texture_crop.cpp` takes it: null when the read cannot be bounded.
std::optional<std::pair<double, double>> axisTexels(Wrap wrap, double lo, double hi, double size, std::uint16_t regionMin, std::uint16_t regionMax) {
  lo *= size;
  hi *= size;
  switch (wrap) {
    case Wrap::Repeat: return lo < 0.0 || hi > size ? std::nullopt : std::optional(std::make_pair(lo, hi));
    case Wrap::Clamp: return std::make_pair(std::clamp(lo, 0.0, size), std::clamp(hi, 0.0, size));
    case Wrap::RegionClamp: return std::make_pair(std::clamp(lo, regionMin + 0.5, regionMax + 0.5), std::clamp(hi, regionMin + 0.5, regionMax + 0.5));
    case Wrap::RegionRepeat: return std::nullopt;
  }
  return std::nullopt;
}

TexelBox texelsOf(const Material& m, const SceneVertex* const (&corners)[3], std::uint32_t width, std::uint32_t height) {
  double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
  for (const SceneVertex* v : corners) {
    u0 = std::min(u0, double{v->uv[0]});
    u1 = std::max(u1, double{v->uv[0]});
    v0 = std::min(v0, double{v->uv[1]});
    v1 = std::max(v1, double{v->uv[1]});
  }
  const auto u = axisTexels(m.wrapU, u0, u1, width, m.regionMinU, m.regionMaxU), v = axisTexels(m.wrapV, v0, v1, height, m.regionMinV, m.regionMaxV);
  if (!u || !v) return {0.0, static_cast<double>(width), 0.0, static_cast<double>(height)};   // a read that cannot be bounded takes the whole texture
  return {u->first, u->second, v->first, v->second};
}

// Whether the texels the box reads, with the crop's border, take a texel of the patch's box.
bool reaches(const TexelBox& texels, const Box& patch, double border) {
  return texels.u1 + border > patch.x0 && texels.u0 - border < patch.x1 && texels.v1 + border > patch.y0 && texels.v0 - border < patch.y1;
}

// Which patch a triangle reads (kNone, 0 or 1), or both (2).
int classOf(const TextureInfo& info, const TexelBox& texels, double border) {
  bool hit[kPatches];
  for (int g = 0; g < kPatches; ++g) hit[g] = info.wholePalette[g] || std::any_of(info.boxes[g].begin(), info.boxes[g].end(), [&](const Box& box) { return reaches(texels, box, border); });
  return hit[0] && hit[1] ? 2 : hit[0] ? 0 : hit[1] ? 1 : kNone;
}

std::vector<TextureInfo> infoOfTextures(const assets::CourseTextures& textures, const assets::CourseTextureVariants& variants) {
  std::vector<TextureInfo> infos(textures.size());
  for (std::size_t i = 0; i < textures.size(); ++i) {
    for (std::uint32_t g = 0; g < kPatches; ++g) {
      infos[i].boxes[g] = variants.patchBoxes(textures.keys()[i], g);
      infos[i].wholePalette[g] = variants.paletteChanges(textures.keys()[i], g);
    }
  }
  return infos;
}

// The mesh items of the course's blocks, sky and props, the draws the animation reaches (the other fields of the scene name no animated base: the glares and strips are checked apart).
template <class F>
void forEachDraws(Scene& scene, F&& f) {
  for (auto& passes : scene.courseBlocks) {
    for (MeshDraws& draws : passes) f(draws);
  }
  for (MeshDraws& draws : scene.sky) f(draws);
  for (MeshDraws& draws : scene.props.parts) f(draws);
}

struct Run {
  std::uint32_t firstIndex = 0, indexCount = 0;
  int patch = kNone;
};

// What the triangles that reach a patch read of a texture: the box and whether any of their materials repeats on an axis (then `cropAxis` keeps the axis whole where a repeat would cross its edge).
struct Reach {
  TexelBox box;
  bool repeatU = false, repeatV = false;
};

class Animator {
 public:
  Animator(Scene& scene, const assets::CourseTextures& textures, const assets::CourseTextureVariants& variants, const std::vector<bool>& translucent, TextureCropStats& stats, CropOptions crop)
      : scene_(scene), textures_(textures), variants_(variants), translucent_(translucent), stats_(stats), crop_(crop), infos_(infoOfTextures(textures, variants)), courseTextures_(textures.size()) {}

  core::Status run() {
    if (const core::Status s = planItems(); !s.ok()) return s;
    if (const core::Status s = checkOtherSamplers(); !s.ok()) return s;
    return applyPlan();
  }

 private:
  const TextureInfo* infoOf(const Material& m) const {
    if (m.texture == kNoTexture || static_cast<std::size_t>(m.texture) >= courseTextures_) return nullptr;
    const TextureInfo& info = infos_[static_cast<std::size_t>(m.texture)];
    return info.animated() ? &info : nullptr;
  }
  double borderOf(std::size_t texture) const { return cropBorder(static_cast<std::uint32_t>(textures_.textures()[texture].levels.size())) + 1.0; }

  // The runs of consecutive triangles of one class that make up an item; one run of kNone when the item reads no patch.
  core::Outcome<std::vector<Run>> runsOf(const MeshDraws& draws, const MeshItem& item) {
    using Result = core::Outcome<std::vector<Run>>;
    const Material& material = scene_.materials[static_cast<std::size_t>(item.material)];
    const TextureInfo* info = infoOf(material);
    if (info != nullptr && item.glass) return Result::failure("a window glass's redraw item reads the course texture " + std::to_string(static_cast<std::size_t>(material.texture)) + ", which a patch changes (its coordinates move at run time: it cannot be split)");
    if (info == nullptr) return Result::success({Run{item.firstIndex, item.indexCount, kNone}});
    const auto texture = static_cast<std::size_t>(material.texture);
    const assets::CourseTexture& base = textures_.textures()[texture];
    const std::uint32_t width = base.levels[0].width, height = base.levels[0].height;
    const SceneMesh& mesh = scene_.meshes[static_cast<std::size_t>(draws.mesh)];
    std::vector<Run> runs;
    for (std::uint32_t at = 0; at + 2 < item.indexCount; at += 3) {
      const std::uint32_t first = item.firstIndex + at;
      const SceneVertex* corners[3] = {&mesh.vertices[mesh.indices[first]], &mesh.vertices[mesh.indices[first + 1]], &mesh.vertices[mesh.indices[first + 2]]};
      const TexelBox texels = texelsOf(material, corners, width, height);
      const int patch = classOf(*info, texels, borderOf(texture));
      if (patch == 2) return Result::failure("a triangle of the course texture " + std::to_string(texture) + " (block " + std::to_string(textures_.keys()[texture].base) + ") reads both of the props' patches");
      if (patch != kNone) {
        Reach& reach = reach_[{texture, patch}];
        reach.box.add(texels);
        reach.repeatU = reach.repeatU || material.wrapU == Wrap::Repeat;
        reach.repeatV = reach.repeatV || material.wrapV == Wrap::Repeat;
      }
      if (!runs.empty() && runs.back().patch == patch) runs.back().indexCount += 3;
      else runs.push_back({first, 3, patch});
    }
    if (runs.empty()) runs.push_back({item.firstIndex, item.indexCount, kNone});   // (an item with no whole triangle)
    return Result::success(std::move(runs));
  }

  core::Status planItems() {
    core::Status status = core::done();
    forEachDraws(scene_, [&](MeshDraws& draws) {
      for (const MeshItem& item : draws.items) {
        auto runs = status.ok() ? runsOf(draws, item) : core::Outcome<std::vector<Run>>::success({});
        if (!runs.ok()) {
          status = core::failed(runs.error);
          return;
        }
        plan_.push_back(std::move(runs.value));
      }
    });
    return status;
  }

  // A glare or a blinking strip that reads a patch would show the default all race: refused rather than left static.
  core::Status checkOtherSamplers() const {
    // The cars, the scenery and the menus' models have textures of their own (the scene appends them after the course's): an item of theirs that names an animated course texture would be left static.
    const auto names = [&](const MeshDraws& draws) {
      for (const MeshItem& item : draws.items) {
        if (infoOf(scene_.materials[static_cast<std::size_t>(item.material)]) != nullptr) return true;
      }
      return false;
    };
    for (const SceneCar& car : scene_.cars) {
      for (const auto& level : car.levels) {
        for (const SceneCarPart& part : level) {
          if (names(part.draws) || names(part.environment)) return core::failed("a car's part reads an animated course texture");
        }
      }
      if (names(car.shadow)) return core::failed("a car's shadow reads an animated course texture");
    }
    for (const SceneSceneryType& type : scene_.scenery.types) {
      for (const SceneSceneryPart& part : type.parts) {
        if (names(part.draws) || names(part.environment)) return core::failed("a scenery object reads an animated course texture");
      }
    }
    for (const SceneMenuModel& model : scene_.menus.models) {
      for (const SceneSceneryPart& part : model.parts) {
        if (names(part.draws) || names(part.environment)) return core::failed("a menus' model reads an animated course texture");
      }
    }
    const auto reads = [&](MaterialId id, const TexelBox& texels) {
      const Material& m = scene_.materials[static_cast<std::size_t>(id)];
      const TextureInfo* info = infoOf(m);
      if (info == nullptr) return false;
      const auto texture = static_cast<std::size_t>(m.texture);
      const double w = textures_.textures()[texture].levels[0].width, h = textures_.textures()[texture].levels[0].height;
      return classOf(*info, {texels.u0 * w, texels.u1 * w, texels.v0 * h, texels.v1 * h}, borderOf(texture)) != kNone;
    };
    for (const SceneBlockLamps& block : scene_.courseLamps) {
      for (const SceneGlare& glare : block.glares) {
        const TexelBox uv{std::min(glare.uv[0][0], glare.uv[1][0]), std::max(glare.uv[0][0], glare.uv[1][0]), std::min(glare.uv[0][1], glare.uv[1][1]), std::max(glare.uv[0][1], glare.uv[1][1])};
        if (reads(glare.material, uv)) return core::failed("a glare of the course reads one of the props' patches");
      }
      for (const SceneBlinkStrips& strips : block.strips) {
        TexelBox uv;
        for (const std::uint32_t index : strips.indices) uv.add({strips.vertices[index].uv[0], strips.vertices[index].uv[0], strips.vertices[index].uv[1], strips.vertices[index].uv[1]});
        if (!strips.indices.empty() && reads(strips.material, uv)) return core::failed("a blinking strip of the course reads one of the props' patches");
      }
    }
    return core::done();
  }

  // The picture of texture `texture` under chain `chain` of `patch` in the rectangle the patch's triangles read: a new scene texture, or the base's id where the chain leaves it as it is.
  core::Outcome<TextureId> pictureOf(std::size_t texture, int patch, std::uint32_t chain) {
    const auto found = pictures_.find({texture, patch, chain});
    if (found != pictures_.end()) return core::Outcome<TextureId>::success(found->second);
    auto made = makePicture(texture, patch, chain);
    if (made.ok()) pictures_[{texture, patch, chain}] = made.value;
    return made;
  }

  core::Outcome<TextureId> makePicture(std::size_t texture, int patch, std::uint32_t chain) {
    using Result = core::Outcome<TextureId>;
    const assets::geometry::TextureKey& key = textures_.keys()[texture];
    const assets::CourseTexture& base = textures_.textures()[texture];
    const auto group = static_cast<std::uint32_t>(patch);
    const assets::PagePatch* runs = variants_.patchOf(key, group, chain);
    const auto* palette = variants_.paletteOf(key, group, chain);
    const Reach& reach = reach_.at({texture, patch});
    const auto levels = static_cast<std::uint32_t>(base.levels.size());
    const std::uint32_t width = base.levels[0].width, height = base.levels[0].height;
    std::uint32_t x = 0, y = 0, w = 0, h = 0;
    cropAxis(reach.box.u0, reach.box.u1, reach.repeatU, width, levels, x, w);
    cropAxis(reach.box.v0, reach.box.v1, reach.repeatV, height, levels, y, h);
    if (crop_.wholeRepeatAxes && (reach.repeatU || reach.repeatV)) {   // texture filtering: a repeating texture is kept whole, as the planner does (`CropOptions`)
      x = y = 0;
      w = width;
      h = height;
      ++stats_.keptWhole[static_cast<std::size_t>(KeptWhole::FilteredRepeat)];
    }
    if (palette == nullptr && (runs == nullptr || !touches(*runs, base, x, y, w, h))) return Result::success(TextureId{static_cast<std::uint32_t>(texture)});
    auto expanded = assets::expandVariantRect(base, runs, palette, x, y, w, h);
    if (!expanded.ok()) return Result::failure("the animated texture " + std::to_string(texture) + ": " + expanded.error);
    SceneTexture picture = detail::toSceneTexture(std::move(expanded.value));
    if (w != width || h != height) picture.crop = {x, y, width, height};
    if (detail::isTranslucent(picture) && !translucent_[texture]) return Result::failure("the animated texture " + std::to_string(texture) + " has a translucent texel its base picture has none of");
    ++stats_.variantTextures;
    for (const SceneTextureLevel& level : picture.levels) stats_.variantBytes += std::uint64_t{level.width} * level.height * 4;
    const auto id = TextureId{static_cast<std::uint32_t>(scene_.textures.size())};
    scene_.textures.push_back(std::move(picture));
    return Result::success(id);
  }

  static bool touches(const assets::PagePatch& patch, const assets::CourseTexture& base, std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) {
    return !assets::forEachRunTexelIn(base, patch, x, y, w, h, [](std::uint32_t, std::uint32_t, std::uint32_t, std::uint8_t) { return false; });   // (stops at the first texel)
  }

  // The animated base of `material` for `patch` (a copy of it that only the split-off items name) with its variants, made once.
  core::Outcome<MaterialId> animatedBaseOf(MaterialId material, int patch) {
    using Result = core::Outcome<MaterialId>;
    const auto found = bases_.find({static_cast<std::uint32_t>(material), patch});
    if (found != bases_.end()) return Result::success(found->second);
    const auto texture = static_cast<std::size_t>(scene_.materials[static_cast<std::size_t>(material)].texture);
    const auto animatedBase = MaterialId{static_cast<std::uint32_t>(scene_.materials.size())};
    scene_.materials.push_back(scene_.materials[static_cast<std::size_t>(material)]);
    SceneAnimatedMaterial entry;
    entry.base = animatedBase;
    entry.patch = static_cast<AnimatedPatch>(patch);
    entry.first = static_cast<std::uint32_t>(scene_.animation.variants.size());
    for (std::uint32_t chain = 1; chain <= variantCount(entry.patch); ++chain) {
      const auto picture = pictureOf(texture, patch, chain);
      if (!picture.ok()) return Result::failure(picture.error);
      if (static_cast<std::size_t>(picture.value) == texture) {
        scene_.animation.variants.push_back(animatedBase);   // the chain leaves the picture as it is: the base itself, no material of its own
      } else {
        Material variant = scene_.materials[static_cast<std::size_t>(animatedBase)];
        variant.texture = picture.value;
        scene_.animation.variants.push_back(MaterialId{static_cast<std::uint32_t>(scene_.materials.size())});
        scene_.materials.push_back(variant);
      }
    }
    scene_.animation.materials.push_back(entry);
    bases_[{static_cast<std::uint32_t>(material), patch}] = animatedBase;
    return Result::success(animatedBase);
  }

  // Replaces each item that read a patch by its runs, in order, the runs that read one with the animated base.
  core::Status applyPlan() {
    std::size_t next = 0;
    core::Status status = core::done();
    forEachDraws(scene_, [&](MeshDraws& draws) {
      std::vector<MeshItem> items;
      for (const MeshItem& item : draws.items) {
        const std::vector<Run>& runs = plan_[next++];
        for (const Run& run : runs) {
          MeshItem part = item;
          part.firstIndex = run.firstIndex;
          part.indexCount = run.indexCount;
          if (run.patch != kNone && status.ok()) {
            const auto base = animatedBaseOf(item.material, run.patch);
            if (!base.ok()) status = core::failed(base.error);
            else part.material = base.value;
          }
          items.push_back(part);
        }
      }
      draws.items = std::move(items);
    });
    return status;
  }

  Scene& scene_;
  const assets::CourseTextures& textures_;
  const assets::CourseTextureVariants& variants_;
  const std::vector<bool>& translucent_;
  TextureCropStats& stats_;
  CropOptions crop_;
  std::vector<TextureInfo> infos_;
  std::size_t courseTextures_;
  std::map<std::pair<std::size_t, int>, Reach> reach_;                   // (texture, patch): the texels its triangles read, and whether one of them repeats on an axis
  std::map<std::tuple<std::size_t, int, std::uint32_t>, TextureId> pictures_;   // (texture, patch, chain): the picture made, shared by every material that names the texture
  std::map<std::pair<std::uint32_t, int>, MaterialId> bases_;            // (material, patch): its animated base
  std::vector<std::vector<Run>> plan_;                                    // the runs of each item, in `forEachDraws` order
};

}  // namespace

core::Status addAnimatedVariants(Scene& scene, const assets::CourseTextures& textures, const assets::CourseTextureVariants& variants, const std::vector<bool>& translucent, TextureCropStats& stats, CropOptions crop) {
  if (variants.pages.empty() && variants.palettes.empty()) return core::done();
  if (scene.textures.size() < textures.size()) return core::failed("the scene has fewer textures than the course");
  return Animator(scene, textures, variants, translucent, stats, crop).run();
}

}  // namespace kamata::render
