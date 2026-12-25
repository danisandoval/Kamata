#include <algorithm>
#include <utility>

#include "assets/texture/cpu_texture.h"
#include "render/frontend/detail/scene_parts.h"

namespace kamata::render::detail {

namespace {

SceneTexture mipLayout(const assets::RenderTexture& texture) {
  SceneTexture out;
  out.levels.resize(texture.levels.size());
  for (std::size_t l = 0; l < texture.levels.size(); ++l) {
    SceneTextureLevel& level = out.levels[l];
    level.width = std::max(1u, texture.width >> l);
    level.height = std::max(1u, texture.height >> l);
  }
  return out;
}

}  // namespace

SceneTexture toSceneTexture(const assets::RenderTexture& texture) {
  SceneTexture out = mipLayout(texture);
  for (std::size_t l = 0; l < texture.levels.size(); ++l) out.levels[l].texels = texture.levels[l];
  return out;
}

SceneTexture toSceneTexture(assets::RenderTexture&& texture) {
  SceneTexture out = mipLayout(texture);
  for (std::size_t l = 0; l < texture.levels.size(); ++l) out.levels[l].texels = std::move(texture.levels[l]);
  return out;
}

bool isTranslucent(const SceneTexture& texture) {
  for (const SceneTextureLevel& level : texture.levels) {
    for (const std::uint32_t texel : level.texels) {
      if ((texel >> 24) != 255u) return true;
    }
  }
  return false;
}

TextureTable buildTextures(const assets::CourseTextures& source) {
  TextureTable table;
  for (std::size_t i = 0; i < source.size(); ++i) {   // ascending key order: the ids
    const assets::CourseTexture& texture = source.textures()[i];
    SceneTexture scene;   // its levels' sizes; the texels come with its rectangle (`applyTextureCrops`)
    for (const assets::CpuTexture& level : texture.levels) scene.levels.push_back({level.width, level.height, {}});
    table.textures.push_back(std::move(scene));
    table.keys.push_back(source.keys()[i]);
    table.translucent.push_back(std::any_of(texture.levels.begin(), texture.levels.end(), [](const assets::CpuTexture& level) { return assets::hasTranslucentTexel(level); }));
  }
  return table;
}

}  // namespace kamata::render::detail
