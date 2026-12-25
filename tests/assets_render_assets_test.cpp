// The renderer's tables over made-up data (src/assets/render_assets.h): the expansion of a course texture to 8-bit RGBA with its mip levels, the texture table by key and the
// material rows. The whole assembly from the disc is `load_whole_time` (and `assets_course_assets_disc` for the lifts it calls).
#include <cstdint>
#include <cstdio>

#include "assets/release.h"
#include "assets/render_assets.h"
#include "assets/sprite_sheet.h"
#include "assets/texture/cpu_texture.h"
#include "assets/texture/texture_rect.h"
#include "check.h"

using namespace kamata::assets;

int g_failures = 0;

namespace {

CpuTexture indexed(std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t> indices) {
  CpuTexture t;
  t.width = width;
  t.height = height;
  t.indexed = true;
  t.indices = std::move(indices);
  t.palette[0] = 0x80010203u;  // red 3, green 2, blue 1, opaque
  t.palette[1] = 0x40FF8040u;  // red 0x40, green 0x80, blue 0xFF, half transparent
  return t;
}

void testRgba8() {
  const CpuTexture paletted = indexed(2, 1, {1, 0});
  CpuTexture plain;
  plain.width = 2;
  plain.height = 1;
  plain.colours = {0x40FF8040u, 0x80010203u};
  const std::vector<std::uint8_t> expected = {0x40, 0x80, 0xFF, 127, 3, 2, 1, 255};
  CHECK(toRgba8(paletted) == expected);
  CHECK(toRgba8(plain) == expected);
  CHECK(sheetOfTexture(paletted).rgba == expected);
  CHECK(sheetOfTexture(plain).rgba == expected);
}

void testExpand() {
  CourseTexture texture;
  texture.levels.push_back(indexed(2, 2, {0, 1, 1, 0}));
  texture.levels.push_back(indexed(1, 1, {1}));
  const RenderTexture out = expandTexture(texture);
  CHECK(out.width == 2 && out.height == 2 && out.levels.size() == 2);
  CHECK(out.levels[0].size() == 4 && out.levels[1].size() == 1);
  CHECK(out.levels[0][0] == 0xFF010203u);                       // 0x80 is opaque: 255, the colour bytes unchanged
  CHECK(out.levels[0][1] == ((0x40u * 255 / 128) << 24 | 0xFF8040u));  // half: 127
  CHECK(out.levels[1][0] == out.levels[0][1]);
  CHECK(expandTexture(CourseTexture{}).levels.empty());
}

void testTables() {
  geometry::TextureKey a, b;
  b.base = 0x40;
  RenderTextures textures;
  CourseTexture one;
  one.levels.push_back(indexed(1, 1, {0}));
  textures.add(a, expandTexture(one));
  CHECK(textures.find(a) != nullptr && textures.find(b) == nullptr && textures.size() == 1);

  geometry::Material m1, m2;
  m2.texture = b;
  m2.primitive.textured = true;
  MaterialTable table;
  CHECK(table.rowOf(m1) == 0 && table.rowOf(m2) == 1 && table.rowOf(m1) == 0);
  CHECK(table.rows().size() == 2 && table.find(m2) == 1u && !table.find(geometry::Material{.alphaTest = {.enabled = true}}));
}

// The car's texture by level, state and key: the state must be one the level has, and hold the key.
void testCarTextureIndex() {
  geometry::TextureKey a, b;
  b.base = 0x40;
  RenderCar car;
  car.levels[0].push_back({5, {{a, 3}}});
  car.levels[0].push_back({6, {{a, 4}, {b, 7}}});
  CHECK(carTextureIndex(car, 0, 5, a) == 3u && carTextureIndex(car, 0, 6, a) == 4u && carTextureIndex(car, 0, 6, b) == 7u);
  CHECK(!carTextureIndex(car, 0, 5, b));   // the key is not in that state
  CHECK(!carTextureIndex(car, 0, 2, a));   // no such state at the level
  CHECK(!carTextureIndex(car, 1, 5, a));   // the level has no states
  CHECK(!carTextureIndex(car, 9, 5, a));   // no such level
}

void testCourseIndex() {
  const ReleaseInfo& release = knownReleases()[0];
  CHECK(courseIndexOf(release, 0, 0).ok() && courseIndexOf(release, 0, 0).value == 0);   // key 0 is entry 41
  CHECK(courseIndexOf(release, 2, 0).ok() && courseIndexOf(release, 2, 0).value == 5);   // key 6 is entry 47, the sixth course the game reads (46 is never read)
  CHECK(!courseIndexOf(release, 1, 2).ok());                                              // key 5 is entry 46: never read
  CHECK(!courseIndexOf(release, 0, 3).ok() && !courseIndexOf(release, -1, 0).ok() && !courseIndexOf(release, 7, 0).ok());
}

}  // namespace

int main() {
  testRgba8();
  testExpand();
  testTables();
  testCarTextureIndex();
  testCourseIndex();
  std::printf("%s\n", g_failures == 0 ? "render assets test OK" : "render assets test FAILED");
  return g_failures == 0 ? 0 : 1;
}
