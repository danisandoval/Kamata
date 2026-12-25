#pragma once
// What every picture-and-sprite reader of the game's art shares (the race HUD's `assets/hud` and the menus' `assets/menu`): the sprite table's record (the executable keeps one record type for both: 24 bytes,
// docs/formats/HUD.md 2), the test of whether an upload wrote a sprite's cell, and the picture as RGBA8. Neither user owns them; `HudSprite` and `HudSheet` are this file's types under the HUD's names.
#include <cstdint>
#include <vector>

#include "assets/executable_image.h"
#include "assets/texture/cpu_texture.h"
#include "assets/texture/gs_image_memory.h"
#include "assets/texture/register_texture.h"
#include "core/outcome.h"

namespace kamata::assets {

// One record of a sprite table: the picture's texture register value (the sheet it is cut from), the offset the sprite is drawn at, the corner of its cell in the sheet and the size of one cell.
struct SpriteRecord {
  std::uint64_t texture = 0;
  std::int16_t x = 0, y = 0;
  std::int16_t u = 0, v = 0;
  std::int16_t width = 0, height = 0;
};

// `count` records from `address`. Fails when the image does not hold them all.
core::Outcome<std::vector<SpriteRecord>> readSpriteRecords(const ExecutableImage& image, std::uint32_t address, std::uint32_t count);

// The first cell of `sprite` read from both fills of one image memory (one made with fill 0, one with 0xFF, both played with the same files): the picture the register names, when every texel of the cell and the
// palette is the same in both, that is, was written by the files. False otherwise (the cell or the palette is not written, or lies outside the picture).
bool cellWritten(const gs::ImageMemory& zeros, const gs::ImageMemory& ones, const SpriteRecord& sprite, CpuTexture& picture);

// The same test over two textures already read (the register's texture of each fill), for a caller that tests many cells of one register: indexed, of one size and palette, the cell's texels equal and inside.
bool cellWritten(const CpuTexture& zeros, const CpuTexture& ones, const SpriteRecord& cell);

// The register's picture of each fill, read once for a caller that tests many cells of it.
struct RegisterPictures {
  core::Outcome<CpuTexture> zeros, ones;
};
RegisterPictures readRegisterPictures(const gs::ImageMemory& zeros, const gs::ImageMemory& ones, std::uint64_t texture);
// The picture the cell is cut from when the files wrote it (the test above), else null. It points into `pictures`.
const CpuTexture* writtenCell(const RegisterPictures& pictures, const SpriteRecord& cell);

// The rectangle (u, v, width, height) of an indexed texture, with its palette; a texel outside the texture reads index 0.
CpuTexture cropTexture(const CpuTexture& from, std::int32_t u, std::int32_t v, std::int32_t width, std::int32_t height);

// The same two over parts of the register's texture (`readRegisterTextureRect`; the forms above are the case of a window that is the whole texture), by the rule of the whole texture: a cell or rectangle
// outside the full texture is outside, as above. A texel inside the full texture but outside the window was never read, so asking for it is a contract violation (it aborts), not a blank or a "no".
bool cellWritten(const RegisterWindow& zeros, const RegisterWindow& ones, const SpriteRecord& cell);
CpuTexture cropTexture(const RegisterWindow& from, std::int32_t u, std::int32_t v, std::int32_t width, std::int32_t height);

// One picture: `width` x `height` texels of RGBA8, bytes red, green, blue, alpha, the game's alpha (0x80 opaque) scaled to 0 to 255 by `expandGameColour`.
struct RgbaSheet {
  std::uint32_t width = 0, height = 0;
  std::vector<std::uint8_t> rgba;
};

// A texture of the image memory as RGBA8: its palette applied, the game's colours expanded.
RgbaSheet sheetOfTexture(const CpuTexture& source);

}  // namespace kamata::assets
