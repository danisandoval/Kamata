#pragma once
// The paint and the race number of a car (docs/formats/CAR_PAINT.md). The game does not draw a car from the file it read: when it
// sets a race up it writes the car's colours into the palettes of its own copy of the car's texture file and the digits of its number
// into that file's upload packets (the per-car set-up `0x219FF8`, through `0x219EC8`, `0x22BE78`, `0x22BD90` and `0x22BC28`). This is
// that edit, made once at load on the bytes of the file as the disc holds them: a pure function of the file, the car's colours and
// number, and the user's executable (the order of the ramps and the number's glyphs are read from it).
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "assets/course_pack.h"
#include "assets/executable_image.h"
#include "assets/release.h"
#include "core/outcome.h"
#include "core/status.h"

namespace kamata::assets {

// The four colours of a car (red, green, blue each): the paint blends them in pairs into the palette ramps.
using CarColours = std::array<std::array<std::uint8_t, 3>, 4>;

// The first of the special cars' models (12 up): they carry no number, and the menus' loads take them with body variant and part set 0 (`0x274240`, `0x2694D0`).
inline constexpr std::int32_t kFirstSpecialCarModel = 12;

struct CarPaint {
  CarColours colours{};
  std::optional<std::uint32_t> number;  // none: the car carries no number (the entry's number word is negative); only its two lowest decimal digits are shown
};

// The entry of the course pack's colour table (section 6) a car's colours are: (model < 12 ? model * 18 + bodyVariant * 3 : (model - 12) * 6 + 216) + colour.
// Fails for a negative colour (the player's own colours come from the menu, not from the table) or an entry past the table.
core::Outcome<std::size_t> carColourEntry(std::int32_t model, std::int32_t bodyVariant, std::int32_t colour);

// Writes the paint into `file`, the bytes of a car's texture file (R5.ALL entry first car entry + entries per car x model + 4 + body variant): six sections
// of DMA chains, each starting with the palette upload. Fails, naming what is wrong, for a file that is not that shape or a table the executable cannot answer.
core::Status paintCarTextureFile(std::span<std::uint8_t> file, const CarPaint& paint, const ExecutableImage& image, const CarPaintRelease& release);

}  // namespace kamata::assets
