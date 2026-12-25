#include "assets/sprite_sheet.h"

#include <optional>

#include "assets/texture/register_texture.h"
#include "core/contract.h"

namespace kamata::assets {
namespace {

constexpr std::uint32_t kRecordBytes = 24;

}  // namespace

core::Outcome<std::vector<SpriteRecord>> readSpriteRecords(const ExecutableImage& image, std::uint32_t address, std::uint32_t count) {
  using Result = core::Outcome<std::vector<SpriteRecord>>;
  ImageReader reader(image);
  std::vector<SpriteRecord> sprites(count);
  for (std::uint32_t i = 0; i < count; ++i) {
    const std::uint32_t at = address + i * kRecordBytes;
    SpriteRecord& sprite = sprites[i];
    sprite.texture = std::uint64_t{reader.u32(at)} | std::uint64_t{reader.u32(at + 4)} << 32;
    sprite.x = static_cast<std::int16_t>(reader.u16(at + 8));
    sprite.y = static_cast<std::int16_t>(reader.u16(at + 10));
    sprite.u = static_cast<std::int16_t>(reader.u16(at + 12));
    sprite.v = static_cast<std::int16_t>(reader.u16(at + 14));
    sprite.width = static_cast<std::int16_t>(reader.u16(at + 16));
    sprite.height = static_cast<std::int16_t>(reader.u16(at + 18));
  }
  if (!reader.status().ok()) return Result::failure(reader.status().error);
  return Result::success(std::move(sprites));
}

namespace {

// A texture seen as the window `u`, `v` of a texture of `fullWidth` x `fullHeight`: the whole of a CpuTexture, or the part a RegisterWindow holds. The one place the two forms of cellWritten and cropTexture differ.
struct View {
  const CpuTexture& texture;
  std::int32_t u, v;
  std::int32_t fullWidth, fullHeight;

  // The index at (x, y) of the full texture, which must be inside it. A texel inside the texture but outside the window was never read: a contract violation, not a blank.
  std::uint8_t at(std::int32_t x, std::int32_t y) const {
    const std::int32_t wx = x - u, wy = y - v;
    if (wx < 0 || wy < 0 || wx >= static_cast<std::int32_t>(texture.width) || wy >= static_cast<std::int32_t>(texture.height)) core::contractViolation("a texel outside the part of the texture that was read");
    return texture.indices[static_cast<std::size_t>(wy) * texture.width + static_cast<std::size_t>(wx)];
  }
  bool inside(std::int32_t x, std::int32_t y) const { return x >= 0 && y >= 0 && x < fullWidth && y < fullHeight; }
};

View viewOf(const CpuTexture& t) { return {t, 0, 0, static_cast<std::int32_t>(t.width), static_cast<std::int32_t>(t.height)}; }
View viewOf(const RegisterWindow& w) { return {w.texture, static_cast<std::int32_t>(w.u), static_cast<std::int32_t>(w.v), static_cast<std::int32_t>(w.fullWidth), static_cast<std::int32_t>(w.fullHeight)}; }

bool cellWrittenIn(const View& zeros, const View& ones, const SpriteRecord& cell) {
  const CpuTexture& a = zeros.texture;
  const CpuTexture& b = ones.texture;
  if (!a.indexed || !b.indexed || zeros.fullWidth != ones.fullWidth || zeros.fullHeight != ones.fullHeight || a.width != b.width || a.height != b.height || a.palette != b.palette) return false;
  for (std::int32_t y = cell.v; y < cell.v + cell.height; ++y) {
    for (std::int32_t x = cell.u; x < cell.u + cell.width; ++x) {
      if (!zeros.inside(x, y)) return false;
      if (zeros.at(x, y) != ones.at(x, y)) return false;
    }
  }
  return true;
}

CpuTexture cropIn(const View& from, std::int32_t u, std::int32_t v, std::int32_t width, std::int32_t height) {
  CpuTexture out;
  out.indexed = true;
  out.palette = from.texture.palette;
  out.width = static_cast<std::uint32_t>(width);
  out.height = static_cast<std::uint32_t>(height);
  out.indices.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
  for (std::int32_t y = 0; y < height; ++y) {
    for (std::int32_t x = 0; x < width; ++x) {
      if (from.inside(u + x, v + y)) out.indices[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] = from.at(u + x, v + y);   // outside the texture: index 0
    }
  }
  return out;
}

}  // namespace

bool cellWritten(const CpuTexture& zeros, const CpuTexture& ones, const SpriteRecord& cell) { return cellWrittenIn(viewOf(zeros), viewOf(ones), cell); }

bool cellWritten(const RegisterWindow& zeros, const RegisterWindow& ones, const SpriteRecord& cell) { return cellWrittenIn(viewOf(zeros), viewOf(ones), cell); }

bool cellWritten(const gs::ImageMemory& zeros, const gs::ImageMemory& ones, const SpriteRecord& sprite, CpuTexture& picture) {
  const RegisterPictures pictures = readRegisterPictures(zeros, ones, sprite.texture);
  const CpuTexture* written = writtenCell(pictures, sprite);
  if (written == nullptr) return false;
  picture = *written;
  return true;
}

RegisterPictures readRegisterPictures(const gs::ImageMemory& zeros, const gs::ImageMemory& ones, std::uint64_t texture) {
  const RegisterFields fields = parseTextureRegister(texture);
  return {readRegisterTexture(zeros, fields, std::nullopt), readRegisterTexture(ones, fields, std::nullopt)};
}

const CpuTexture* writtenCell(const RegisterPictures& pictures, const SpriteRecord& cell) {
  if (!pictures.zeros.ok() || !pictures.ones.ok() || !cellWritten(pictures.zeros.value, pictures.ones.value, cell)) return nullptr;
  return &pictures.zeros.value;
}

CpuTexture cropTexture(const CpuTexture& from, std::int32_t u, std::int32_t v, std::int32_t width, std::int32_t height) { return cropIn(viewOf(from), u, v, width, height); }

CpuTexture cropTexture(const RegisterWindow& from, std::int32_t u, std::int32_t v, std::int32_t width, std::int32_t height) { return cropIn(viewOf(from), u, v, width, height); }

RgbaSheet sheetOfTexture(const CpuTexture& source) {
  RgbaSheet sheet;
  sheet.width = source.width;
  sheet.height = source.height;
  sheet.rgba = toRgba8(source);
  return sheet;
}

}  // namespace kamata::assets
