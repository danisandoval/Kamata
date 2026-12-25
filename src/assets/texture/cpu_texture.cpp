#include "assets/texture/cpu_texture.h"

#include <algorithm>
#include <array>

namespace kamata::assets {

std::uint32_t expandGameColour(std::uint32_t word) {
  const std::uint32_t alpha = std::min<std::uint32_t>(255u, ((word >> 24) & 0xFF) * 255u / kGameOpaqueAlpha);
  return (word & 0x00FFFFFFu) | (alpha << 24);
}

bool hasTranslucentTexel(const CpuTexture& texture) {
  const auto translucent = [](std::uint32_t word) { return (expandGameColour(word) >> 24) != 255u; };
  if (!texture.indexed) return std::any_of(texture.colours.begin(), texture.colours.end(), translucent);
  std::array<bool, 256> used{};
  for (const std::uint8_t index : texture.indices) used[index] = true;
  for (std::size_t i = 0; i < used.size(); ++i) {
    if (used[i] && translucent(texture.palette[i])) return true;
  }
  return false;
}

std::vector<std::uint32_t> toColours(const CpuTexture& texture) {
  if (!texture.indexed) return texture.colours;
  std::vector<std::uint32_t> colours(texture.indices.size());
  for (std::size_t i = 0; i < colours.size(); ++i) colours[i] = texture.palette[texture.indices[i]];
  return colours;
}

std::vector<std::uint8_t> toRgba8(const CpuTexture& texture) {
  const auto count = texture.indexed ? texture.indices.size() : texture.colours.size();
  std::vector<std::uint8_t> bytes(count * 4);
  for (std::size_t i = 0; i < count; ++i) {
    const auto colour = texture.indexed ? texture.palette[texture.indices[i]] : texture.colours[i];
    const std::uint32_t word = expandGameColour(colour);
    for (std::size_t c = 0; c < 4; ++c) bytes[i * 4 + c] = static_cast<std::uint8_t>(word >> (8 * c));
  }
  return bytes;
}

}  // namespace kamata::assets
