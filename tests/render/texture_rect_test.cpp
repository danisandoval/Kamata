// A course texture expanded only inside a rectangle (assets/texture/texture_rect.h, docs/status/k8/memory.md P1) over made-up textures: the rectangle's expansion of an indexed or a colour texture is
// the whole expansion cut to the rectangle (`render::cropTexture`), every level; the whole rectangle is the whole expansion; a rectangle off the last level's texels, empty or past a level is refused;
// and the translucency read from the indices and the palette (`assets::hasTranslucentTexel`, level by level) is the expansion's (`isTranslucent`), a palette entry no texel uses included.
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

#include "assets/texture/cpu_texture.h"
#include "assets/texture/texture_rect.h"
#include "render/frontend/detail/scene_parts.h"
#include "render/frontend/texture_crop.h"

namespace assets = kamata::assets;
using namespace kamata::render;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      std::printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
      ++g_failures;                                                    \
    }                                                                  \
  } while (0)

std::uint32_t next(std::uint32_t& state) {
  state = state * 1664525u + 1013904223u;
  return state >> 8;
}

// A texture of `size` x `size` with `levels` levels: indexed (each texel its own index, a palette of opaque colours and, when `translucentEntry`, one entry of game alpha 0x40 used by one
// texel of the last level) or the game's colour words. `unusedTranslucent`: a palette entry of alpha 0x40 that no texel uses.
assets::CourseTexture made(std::uint32_t size, std::uint32_t levels, bool indexed, bool translucentEntry, bool unusedTranslucent, std::uint32_t seed) {
  assets::CourseTexture t;
  for (std::uint32_t l = 0; l < levels; ++l) {
    assets::CpuTexture level;
    level.width = level.height = std::max(1u, size >> l);
    level.indexed = indexed;
    const std::size_t texels = std::size_t{level.width} * level.height;
    for (std::size_t i = 0; i < 256; ++i) level.palette[i] = (next(seed) & 0x00FFFFFFu) | 0x80000000u;
    if (unusedTranslucent) level.palette[255] = 0x40FFFFFFu;
    for (std::size_t i = 0; i < texels; ++i) {
      if (indexed) level.indices.push_back(static_cast<std::uint8_t>(next(seed) % 255));   // (never 255)
      else level.colours.push_back((next(seed) & 0x00FFFFFFu) | 0x80000000u);
    }
    if (translucentEntry && l + 1 == levels) {
      if (indexed) {
        level.palette[7] = 0x40102030u;
        level.indices[0] = 7;
      } else {
        level.colours[0] = 0x40102030u;
      }
    }
    t.levels.push_back(std::move(level));
  }
  return t;
}

bool translucentByIndices(const assets::CourseTexture& t) {
  for (const assets::CpuTexture& level : t.levels) {
    if (assets::hasTranslucentTexel(level)) return true;
  }
  return false;
}

void temporaryMipBuffersPassToTheScene() {
  auto texture = assets::expandTexture(made(64, 4, true, false, false, 1u));
  const SceneTexture copied = detail::toSceneTexture(texture);
  std::vector<const std::uint32_t*> buffers;
  for (const auto& level : texture.levels) buffers.push_back(level.data());
  const SceneTexture moved = detail::toSceneTexture(std::move(texture));
  CHECK(buffers.size() == 4 && copied.levels.size() == 4 && moved.levels.size() == 4);
  if (buffers.size() != 4 || copied.levels.size() != 4 || moved.levels.size() != 4) return;
  for (std::size_t l = 0; l < buffers.size(); ++l) {
    CHECK(moved.levels[l].texels.data() == buffers[l]);
    CHECK(copied.levels[l].texels.data() != buffers[l]);
    CHECK(moved.levels[l].texels == copied.levels[l].texels);
    CHECK(moved.levels[l].width == copied.levels[l].width && moved.levels[l].height == copied.levels[l].height);
  }
}

void aRectangleIsTheWholeExpansionCut() {
  for (const bool indexed : {true, false}) {
    const assets::CourseTexture t = made(64, 4, indexed, false, false, indexed ? 1u : 2u);   // the last level a texel of 8
    const SceneTexture whole = detail::toSceneTexture(assets::expandTexture(t));
    for (const CropRect r : {CropRect{8, 16, 32, 16}, CropRect{0, 0, 64, 64}, CropRect{56, 48, 8, 16}, CropRect{0, 56, 64, 8}}) {
      const auto rect = assets::expandTextureRect(t, r.x, r.y, r.width, r.height);
      CHECK(rect.ok());
      if (!rect.ok()) continue;
      CHECK(rect.value.width == r.width && rect.value.height == r.height);
      const SceneTexture fromRect = detail::toSceneTexture(rect.value), cut = cropTexture(whole, r);
      CHECK(fromRect.levels.size() == cut.levels.size());
      for (std::size_t l = 0; l < std::min(fromRect.levels.size(), cut.levels.size()); ++l) {
        CHECK(fromRect.levels[l].width == cut.levels[l].width && fromRect.levels[l].height == cut.levels[l].height && fromRect.levels[l].texels == cut.levels[l].texels);
      }
    }
    // The whole rectangle is the whole expansion.
    const auto all = assets::expandTextureRect(t, 0, 0, 64, 64);
    CHECK(all.ok() && all.value.levels == assets::expandTexture(t).levels);
  }
}

void aRectangleOffTheLevelsIsRefused() {
  const assets::CourseTexture t = made(64, 4, true, false, false, 3u);
  CHECK(!assets::expandTextureRect(t, 4, 0, 8, 8).ok());     // a corner off the last level's texels (8)
  CHECK(!assets::expandTextureRect(t, 0, 0, 0, 8).ok());     // empty
  CHECK(!assets::expandTextureRect(t, 56, 0, 16, 8).ok());   // past the first level's edge
  CHECK(!assets::expandTextureRect(assets::CourseTexture{}, 0, 0, 8, 8).ok());   // no level
  assets::CourseTexture short_ = t;
  short_.levels[2].indices.pop_back();   // a level short of its size
  CHECK(!assets::expandTextureRect(short_, 0, 0, 8, 8).ok());
}

void theTranslucencyReadFromTheIndicesIsTheExpansions() {
  std::uint32_t seed = 10;
  for (const bool indexed : {true, false}) {
    for (const bool translucent : {false, true}) {
      for (const bool unused : {false, true}) {
        const assets::CourseTexture t = made(32, 3, indexed, translucent, unused, ++seed);
        const bool expanded = detail::isTranslucent(detail::toSceneTexture(assets::expandTexture(t)));
        CHECK(expanded == translucent);
        CHECK(translucentByIndices(t) == expanded);
      }
    }
  }
}

}  // namespace

int main() {
  temporaryMipBuffersPassToTheScene();
  aRectangleIsTheWholeExpansionCut();
  aRectangleOffTheLevelsIsRefused();
  theTranslucencyReadFromTheIndicesIsTheExpansions();
  if (g_failures == 0) std::printf("assets_texture_rect_unit: all checks passed\n");
  return g_failures == 0 ? 0 : 1;
}
