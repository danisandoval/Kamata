#include "render/menu/menu_race_helpers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "core/rotation.h"
#include "core/trig.h"
#include "core/vec4.h"
#include "render/menu/menu_colour.h"
#include "view/menu_scene_kinds.h"

namespace kamata::render::menu {
namespace {

// The helpers' addresses in the game (docs/status/k8/r6.md 1).
constexpr std::uint32_t kSprite = 0x25B868, kPanel = 0x25B028, kLine = 0x25B960, kRing = 0x25FFF0, kLetter = 0x258CD8, kFade = 0x21E968, kBars = 0x25B730, kDigits = 0x25B588, kScroll = 0x25B2F8;
constexpr std::uint32_t kSwitch = 0x2583A0, kAlpha = 0x2581B8, kFilter = 0x258220;
// K8 R7 (docs/status/k8/r7.md 1): the box, the oval and the send, and the send's table slots.
constexpr std::uint32_t kBox = 0x252CC0, kOval = 0x25A110, kSend = 0x21F980;
constexpr std::uint32_t kScreenFill = 0x259D98;   // K8 U6: the menus' whole-screen fill (the course card)
// K8 music player: the packet writer (`0x258350(n)`: the file of slot n of `0x1E30670`), the help's arrow (`0x2A5450`) and the filter switch (`0x258298(1)` bilinear, `(0)` nearest, with the test and alpha registers).
constexpr std::uint32_t kWriter = view::packet_writer::kKind, kHelpArrow = 0x2A5450, kRoomFilter = 0x258298;
constexpr std::uint32_t kSlotPacket0 = 0x1E30AE8, kSlotSection10 = 0x1E30674, kSlotPlate = 0x1E307A4, kSlotCourse0 = 0x1E30798;
constexpr std::uint32_t kSlotInfoSheet = 0xFFFFA998;   // gp - 0x5668: the information line's glyph sheet (entry 0x20D, which the menus load too: kit/info_line.cpp)
constexpr std::uint32_t kSection10Packet = 8;
// Helpers the race-side screens record that draw nothing: the sound driver (`0x2993E0`, `0x2993C8`, `0x29A370`), the music table (`0x2A5E20`, `0x2A5E90`, `0x2A5FB8`, `0x2A5F90`), the generator (`0x211AA0`), the
// animation table (`0x2B6678`, `0x2B6720`, `0x2B69E8`, `0x2B6AA0`, `0x2B6AC0`, `0x2C2B58`, `0x2C2FF8`), the history and the award (`0x28B990`, `0x251240`), the leave page's marker (`0x25C7E8`: its drawing is
// the kit calls that follow it).
constexpr std::uint32_t kNotDrawing[] = {0x2993E0, 0x2993C8, 0x29A370, 0x2A5E20, 0x2A5E90, 0x2A5FB8, 0x2A5F90, 0x211AA0, 0x2B6678, 0x2B6720,
                                         0x2B69E8, 0x2B6AA0, 0x2B6AC0, 0x2C2B58, 0x2C2FF8, 0x28B990, 0x251240, 0x25C7E8};

// The depths the packets write [observed in each helper].
constexpr std::uint32_t kNearest = 0xFFFFFF, kPanelDepth = 0xFFFFFC, kFlatDepth = 0xFFFFFE, kScreenFillDepth = 1;
// A line is one field line thick, two lines of the frame (as the builder's own lines).
constexpr float kLineDown = 2.0f;
// The screen the packets address: 640 by 448 (the fade's sprite reaches further down; the layer is 448 high).
constexpr float kScreenWide = 640.0f, kScreenHigh = 448.0f;
// The colour table's entries the helpers fetch themselves.
constexpr std::uint32_t kRingColour = 0xEB, kDigitColour = 0xEB, kScrollColour = 0xE8;

std::int32_t asInt(std::uint32_t word) { return static_cast<std::int32_t>(word); }
std::int16_t asShort(std::uint32_t word) { return static_cast<std::int16_t>(word & 0xFFFF); }
float floatOf(std::uint32_t bits) {
  float f;
  std::memcpy(&f, &bits, sizeof f);
  return f;
}
// The table's word, or none past it.
std::optional<std::uint32_t> tableWord(const MenuRaceArt& art, std::uint32_t id) { return id < art.colours.size() ? std::optional<std::uint32_t>(art.colours[id]) : std::nullopt; }
// An untextured vertex colour with its own alpha (0x80 opaque).
Rgba withAlpha(std::uint32_t word, std::int32_t alpha) {
  Rgba c = plainColourOf(word);
  c.alpha = std::min(1.0f, static_cast<float>(alpha) / 128.0f);
  return c;
}

// A textured quad of `cell`'s picture for `packet`: `x, y` on the screen, `width, height` on the screen, the texels `u, v` to `u + uw, v + vh` of the cell.
bool cellQuad(const MenuRaceCellArt& cell, std::uint32_t packet, float x, float y, float width, float height, float u, float v, float uw, float vh, std::uint32_t colour, RaceDraw& out) {
  if (packet >= kRacePackets || cell.byPacket[packet] == kNoTexture || cell.width <= 0 || cell.height <= 0) return false;
  if (u < 0.0f || v < 0.0f || u + uw > cell.width || v + vh > cell.height || width <= 0.0f || height <= 0.0f) return false;
  Quad2d q;
  q.x = x, q.y = y, q.width = width, q.height = height;
  const float w = static_cast<float>(cell.width), h = static_cast<float>(cell.height);
  q.u0 = u / w, q.u1 = (u + uw) / w, q.v0 = v / h, q.v1 = (v + vh) / h;
  q.texture = cell.byPacket[packet];
  q.colour = colourOf(colour);
  q.blend = Blend2d::Alpha;
  q.filter = Filter2d::Point;   // the pause's draw state turns on bilinear filtering (`0x258220`); the cells are drawn one texel a pixel, so the point sample is the same at 640 (D1704)
  out.quads.push_back(q);
  return true;
}

// An untextured segment from (x0, y0) to (x1, y1), shaded from `a` to `b`: a horizontal one is two frame lines thick, any other one pixel across.
void segment(float x0, float y0, const Rgba& a, float x1, float y1, const Rgba& b, RaceDraw& out) {
  Triangle2d t;
  t.blend = Blend2d::Alpha;
  if (y0 == y1) {
    t.x0 = x0, t.y0 = y0, t.colour0 = a;
    t.x1 = x1, t.y1 = y0, t.colour1 = b;
    t.x2 = x0, t.y2 = y0 + kLineDown, t.colour2 = a;
    out.triangles.push_back(t);
    t.x0 = x1, t.y0 = y0, t.colour0 = b;
    t.x1 = x1, t.y1 = y0 + kLineDown, t.colour1 = b;
    t.x2 = x0, t.y2 = y0 + kLineDown, t.colour2 = a;
    out.triangles.push_back(t);
    return;
  }
  const float dx = x1 - x0, dy = y1 - y0, length = std::sqrt(dx * dx + dy * dy);
  if (length == 0.0f) return;
  const float nx = -dy / length * 0.5f, ny = dx / length * 0.5f;
  t.x0 = x0 + nx, t.y0 = y0 + ny, t.colour0 = a;
  t.x1 = x0 - nx, t.y1 = y0 - ny, t.colour1 = a;
  t.x2 = x1 + nx, t.y2 = y1 + ny, t.colour2 = b;
  out.triangles.push_back(t);
  t.x0 = x0 - nx, t.y0 = y0 - ny, t.colour0 = a;
  t.x1 = x1 - nx, t.y1 = y1 - ny, t.colour1 = b;
  t.x2 = x1 + nx, t.y2 = y1 + ny, t.colour2 = b;
  out.triangles.push_back(t);
}

// `0x25B868(row, x, y, colour)`: the row's cell at (x, y) (the row's offset is not added), one texel a pixel, depth 0xFFFFFF.
bool sprite(const view::MenuCall& c, const MenuRaceArt& art, std::uint32_t packet, RaceDraw& out) {
  const std::uint32_t row = c.ints[1];
  if (row >= art.sprites.size()) return false;
  const MenuRaceCellArt& cell = art.sprites[row];
  out.depth = kNearest;
  return cellQuad(cell, packet, asShort(c.ints[2]), asShort(c.ints[3]), cell.width, cell.height, 0.0f, 0.0f, cell.width, cell.height, c.ints[4], out);
}

// `0x25B028(scale, row, colour)`: the row's cell scaled about its centre, `trunc(size * scale)`, at the row's offset less one pixel, depth 0xFFFFFC.
bool panel(const view::MenuCall& c, const MenuRaceArt& art, std::uint32_t packet, RaceDraw& out) {
  const std::uint32_t row = c.ints[1];
  if (row >= art.sprites.size()) return false;
  const MenuRaceCellArt& cell = art.sprites[row];
  const float scale = floatOf(c.floats[0]);
  const std::int32_t w = static_cast<std::int32_t>(static_cast<float>(cell.width) * scale), h = static_cast<std::int32_t>(static_cast<float>(cell.height) * scale);
  const std::int32_t x = cell.x + (cell.width - w) / 2, y = cell.y + (cell.height - h) / 2;
  out.depth = kPanelDepth;
  return cellQuad(cell, packet, static_cast<float>(x - 1), static_cast<float>(y - 1), static_cast<float>(w), static_cast<float>(h), 0.0f, 0.0f, cell.width, cell.height, c.ints[2], out);
}

// `0x25B960(x0, y0, x1, y1, t, colour)`: a strip of two segments through a middle point that runs from the first end to the second while `t mod 128` is below 64 and back after; alpha 0 at the ends, 0x80 at the middle.
bool line(const view::MenuCall& c, RaceDraw& out) {
  const std::int32_t x0 = asInt(c.ints[1]), y0 = asInt(c.ints[2]), x1 = asInt(c.ints[3]), y1 = asInt(c.ints[4]), t = asInt(c.ints[5]) % 128;
  std::int32_t first = 0, second = 0;   // the weights of the first and the second end, out of 64
  if (t < 64) {
    second = t % 64;
    first = 64 - second;
  } else {
    first = t % 64;
    second = 64 - first;
  }
  const float mx = static_cast<float>((first * x0 + second * x1) / 64), my = static_cast<float>((first * y0 + second * y1) / 64);
  const std::uint32_t colour = c.ints[6];
  segment(static_cast<float>(x0), static_cast<float>(y0), withAlpha(colour, 0), mx, my, withAlpha(colour, 0x80), out);
  segment(mx, my, withAlpha(colour, 0x80), static_cast<float>(x1), static_cast<float>(y1), withAlpha(colour, 0), out);
  out.depth = kNearest;
  return !out.triangles.empty();
}

// `0x25FFF0(start, radius, width)`: the ring about (319, 223) from 360 degrees down to `max(start, 0)`, inner radius `radius`, outer `radius + width`, the table's cosines (x from degree + 180, y from degree + 270,
// `r * T >> 12`), the colour the table's 0xEB with an alpha of `min(2 (degree - start) / 3, 0x80)` at each degree.
bool ring(const view::MenuCall& c, const MenuRaceArt& art, RaceDraw& out) {
  constexpr std::int32_t kSteps = 360, kCentreX = 0x7FF - 0x6C0, kCentreY = 0xFFF - 0xF20;
  const auto word = tableWord(art, kRingColour);
  if (art.ringCosines.size() != static_cast<std::size_t>(kSteps) || !word) return false;
  const std::int32_t start = asInt(c.ints[1]), inner = asInt(c.ints[2]), outer = inner + asInt(c.ints[3]);
  const std::int32_t last = start < 0 ? 0 : start;
  out.depth = kNearest;
  if (last >= kSteps) return true;   // the routine's loop does not run: nothing drawn, as the game draws it
  const auto at = [&](std::int32_t degree, std::int32_t radius) {
    const std::int32_t cx = art.ringCosines[static_cast<std::size_t>((degree + 180) % kSteps)], cy = art.ringCosines[static_cast<std::size_t>((degree + 270) % kSteps)];
    return std::array<float, 2>{static_cast<float>(kCentreX + ((radius * cx) >> 12)), static_cast<float>(kCentreY + ((radius * cy) >> 12))};
  };
  const auto alpha = [&](std::int32_t degree) { return withAlpha(*word, std::min((2 * (degree - start)) / 3, 0x80)); };
  for (std::int32_t d = kSteps; d > last; --d) {
    const auto i0 = at(d, inner), o0 = at(d, outer), i1 = at(d - 1, inner), o1 = at(d - 1, outer);
    const Rgba a0 = alpha(d), a1 = alpha(d - 1);
    Triangle2d t;
    t.blend = Blend2d::Alpha;
    t.x0 = i0[0], t.y0 = i0[1], t.colour0 = a0;
    t.x1 = o0[0], t.y1 = o0[1], t.colour1 = a0;
    t.x2 = i1[0], t.y2 = i1[1], t.colour2 = a1;
    out.triangles.push_back(t);
    t.x0 = o0[0], t.y0 = o0[1], t.colour0 = a0;
    t.x1 = o1[0], t.y1 = o1[1], t.colour1 = a1;
    t.x2 = i1[0], t.y2 = i1[1], t.colour2 = a1;
    out.triangles.push_back(t);
  }
  return true;
}

// `0x21E968(red, green, blue, alpha)`: when alpha is above 0, the whole screen in that colour. [read] It writes its sprite into the packet `0x3470A0` and links it with `0x21FCE8` into the list whose head is
// `*(gp - 0x5888) + 0x30` (0x347250 in every trace), the same head every 2D call of the menus' and results' pages links into (the traces' `0x21FCE8` records: one argument, 0x347250, at every site of a page);
// `0x21F9C0` puts each new batch first (the head is rewritten to point at it and the batch goes on to the old first), so the list is drawn last in, first out: the fill covers the 3D picture and what its frame
// called after it, and lies under what it called before (the results' award pages call it after their title, list and information line: those stay bright in the oracle's frames, docs/status/k8/results-scenes.md
// 6.2; the pause's closing fade is called before its list and its turning letters and covers them). As `screenFill`: `coversLaterCalls`, which the layer orders by the chain (`menuDrawOrder`), its own depth
// the lowest.
bool fade(const view::MenuCall& c, RaceDraw& out) {
  const std::int32_t alpha = asInt(c.ints[4]) & 0xFF;
  if (asInt(c.ints[4]) <= 0) return true;   // the routine writes nothing: drawn as the game draws it
  Quad2d q;
  q.width = kScreenWide, q.height = kScreenHigh;
  q.colour = withAlpha((c.ints[1] & 0xFF) | (c.ints[2] & 0xFF) << 8 | (c.ints[3] & 0xFF) << 16, alpha);
  q.blend = Blend2d::Alpha;
  out.quads.push_back(q);
  out.depth = kScreenFillDepth;
  out.coversLaterCalls = true;
  return true;
}

// `0x259D98(colour, blend)` (K8 U6): one untextured sprite over the whole screen and past it (x from -20 to 660, y from -20 to 468), in the colour as it is (red, green and blue 8-bit, the alpha on the 0x80
// scale), alpha-blended unless `blend` is 0. The packet's z is 1, but the menus' 2D sprites write no depth that would hide it: the chain draws the calls last in, first out, so the fill covers what the frame
// called after it and lies under what it called before. It is marked so (`coversLaterCalls`), and the layer orders it over the pieces after it in the chain (`menuDrawOrder`): the round list's fade to black covers the
// course roll's photo, oval, lines and texts and lies under the name sliding to the middle (`0x264BE0`, owner playtest 8); the course card's background, its frame's last call, keeps depth 1, under the whole card.
// [ours] On a layer wider than 4:3 the fill goes on to the layer's edges (two screens each side), as the game's covers the whole 4:3 screen.
bool screenFill(const view::MenuCall& c, RaceDraw& out) {
  constexpr float kOver = 20.0f;
  Quad2d q;
  q.x = -2.0f * kScreenWide, q.y = -kOver;
  q.width = 5.0f * kScreenWide, q.height = kScreenHigh + 2.0f * kOver;
  q.colour = plainColourOf(c.ints[1]);
  q.blend = c.ints[2] != 0 ? Blend2d::Alpha : Blend2d::Opaque;
  out.quads.push_back(q);
  out.depth = kScreenFillDepth;
  out.coversLaterCalls = true;
  out.anchor = view::MenuAnchor::Centre;
  return true;
}

// `0x25B730(count, row, colour, x, y)`: `count` squares of 14 at `(x + 18 i, y + 18 row)`, untextured, depth 0xFFFFFF.
bool bars(const view::MenuCall& c, RaceDraw& out) {
  constexpr std::int32_t kSide = 14, kStep = 18;
  const std::int32_t count = asInt(c.ints[1]), row = asInt(c.ints[2]), x = asInt(c.ints[4]), y = asInt(c.ints[5]);
  for (std::int32_t i = 0; i < count; ++i) {
    Quad2d q;
    q.x = static_cast<float>(x + kStep * i), q.y = static_cast<float>(y + kStep * row);
    q.width = q.height = static_cast<float>(kSide);
    q.colour = plainColourOf(c.ints[3]);
    q.blend = Blend2d::Alpha;
    out.quads.push_back(q);
  }
  out.depth = kNearest;
  return true;   // no square: the routine draws none
}

// `0x25B588(n)`: for n above 0 the two digits `n / 10` and `n % 10`, 20 by 16 cells of the sheet (u `20 d`, v 197) at (154, 224) and (174, 224), the table's 0xEB.
bool digits(const view::MenuCall& c, const MenuRaceArt& art, std::uint32_t packet, RaceDraw& out) {
  constexpr float kWide = 20.0f, kHigh = 16.0f, kRow = 197.0f, kX = 154.0f, kY = 224.0f;
  const std::int32_t n = asInt(c.ints[1]);
  out.depth = kNearest;
  if (n <= 0) return true;
  const auto word = tableWord(art, kDigitColour);
  if (!word) return false;
  const std::int32_t figures[2] = {n / 10, n % 10};
  for (int k = 0; k < 2; ++k) {
    if (!cellQuad(art.sheet, packet, kX + kWide * static_cast<float>(k), kY, kWide, kHigh, kWide * static_cast<float>(figures[k]), kRow, kWide, kHigh, *word, out)) return false;
  }
  return true;
}

// The glyph index of `0x25B2F8`'s own mapping: space 0, digits 1 to 10, capitals 11 to 36, `.` 63, `,` 64, `[` 65, `]` 66, anything else `c - 0x3C`.
std::int32_t scrollGlyph(unsigned char ch) {
  const std::int32_t c = static_cast<std::int8_t>(ch);
  if (c == 0x20) return 0;
  if (static_cast<unsigned char>(ch - 0x30) <= 9) return c - 0x2F;
  if (static_cast<unsigned char>(ch - 0x41) <= 0x19) return c - 0x36;
  if (c == 0x2E) return 0x3F;
  if (c == 0x2C) return 0x40;
  if (c == 0x5B) return 0x41;
  if (c == 0x5D) return 0x42;
  return c - 0x3C;
}

// `0x25B2F8(string, x)`: the string from x in the sheet's 20 by 28 grid (12 a row) at y 179, each glyph advancing by its table's word plus 3, shown only between x 124 and 516 (a glyph across an edge is cut), the
// table's 0xE8, depth 0xFFFFFC.
bool scroll(const view::MenuCall& c, const MenuRaceArt& art, std::uint32_t packet, const std::string& text, RaceDraw& out) {
  constexpr std::int32_t kCell = 20, kHigh = 28, kPerRow = 12, kLeft = 0x7C, kRight = 0x204, kY = 179, kGap = 3;
  out.depth = kPanelDepth;
  const auto word = tableWord(art, kScrollColour);
  if (!word || text.empty()) return false;
  std::int32_t x = asInt(c.ints[2]);
  for (const char raw : text) {
    const std::int32_t glyph = scrollGlyph(static_cast<unsigned char>(raw));
    if (glyph < 0 || static_cast<std::size_t>(glyph) >= art.glyphAdvances.size()) return false;
    const std::int32_t advance = art.glyphAdvances[static_cast<std::size_t>(glyph)];
    if (x > kRight) break;
    const std::int32_t width = x + kCell < kRight + 1 ? kCell : kRight - x;
    if (x + advance >= kLeft) {
      const std::int32_t cut = x < kLeft ? kLeft - x : 0;
      const float u = static_cast<float>((glyph % kPerRow) * kCell), v = static_cast<float>((glyph / kPerRow) * kHigh);
      if (width > cut && !cellQuad(art.sheet, packet, static_cast<float>(x + cut), static_cast<float>(kY), static_cast<float>(width - cut), static_cast<float>(kHigh), u + static_cast<float>(cut), v,
                                   static_cast<float>(width - cut), static_cast<float>(kHigh), *word, out))
        return false;
    }
    x += kGap + advance;
  }
  return true;
}

// `0x252CC0(row, x, y, column, row, colour)` (K8 R7): the cell (column, row) of the HUD's row at `(x + row.x + 1, y + row.y + 1)`, textured, alpha blended, depth 0xFFFFFF. The row's picture is the race's title plate,
// which the screen names in `extra[0]` (plate + 1: the send `0x1E307A4` that closes the box's batch uploads it). Only the cell (0, 0) is drawn: the plates hold one cell (the race-side callers pass 0, 0). The two-player
// race's move of a sprite below row 0xE0 (`y - 0xDF`) is not modelled: the row lies at y 0.
// A call that names no plate (`extra[0]` 0: the results' boxes, HUD rows 0x10B and 0x10C, whose batch a send of the common file's packet closes) draws its row's cell from the batch's packet
// (`MenuRaceArt::resultBoxRows`), as `0x25B868`'s rows are drawn. [measured: `rs-duellost-a`'s "SORRY, YOU LOSE", row 0x10B]
// The row's cell (0, 0) with the picture `cell.byPacket[packet]`, at (x + row.x + 1, y + row.y + 1): the results' and the player's rows.
bool boxRow(const view::MenuCall& c, const MenuRaceCellArt& cell, std::uint32_t packet, RaceDraw& out) {
  if (asShort(c.ints[4]) != 0 || asShort(c.ints[5]) != 0) return false;
  out.depth = kNearest;
  return cellQuad(cell, packet, static_cast<float>(asShort(c.ints[2]) + cell.x + 1), static_cast<float>(asShort(c.ints[3]) + cell.y + 1), cell.width, cell.height, 0.0f, 0.0f, cell.width, cell.height, c.ints[6], out);
}

bool box(const view::MenuCall& c, const MenuRaceArt& art, std::uint32_t packet, RaceDraw& out) {
  if (c.extra[0] == 0 && (packet & kRaceUploadKind) == kRaceUploadWriter) {   // K8 music player: a row of the player's overlay, from the file its batch's writer call sends
    const std::uint32_t slot = packet & ~kRaceUploadKind;
    const auto found = std::find_if(art.writerBoxRows.begin(), art.writerBoxRows.end(), [&](const auto& r) { return r.first == c.ints[1]; });
    if (found == art.writerBoxRows.end() || slot < art.writerFirstSlot || slot - art.writerFirstSlot >= kRaceWriterFiles) return false;
    const MenuRaceArt::WriterCell& own = found->second;
    MenuRaceCellArt cell{own.x, own.y, own.width, own.height};
    cell.byPacket[0] = own.byFile[slot - art.writerFirstSlot];
    return boxRow(c, cell, 0, out);
  }
  if (c.extra[0] == 0) {
    const auto found = std::find_if(art.resultBoxRows.begin(), art.resultBoxRows.end(), [&](const auto& r) { return r.first == c.ints[1]; });
    return found != art.resultBoxRows.end() && boxRow(c, found->second, packet, out);
  }
  const MenuRaceCellArt& cell = art.box;
  const std::uint32_t plate = c.extra[0];
  if (plate == 0 || plate - 1 >= art.boxPlates.size() || art.boxPlates[plate - 1] == kNoTexture || cell.width <= 0 || cell.height <= 0) return false;
  if (asShort(c.ints[4]) != 0 || asShort(c.ints[5]) != 0) return false;
  Quad2d q;
  q.x = static_cast<float>(asShort(c.ints[2]) + cell.x + 1);
  q.y = static_cast<float>(asShort(c.ints[3]) + cell.y + 1);
  q.width = static_cast<float>(cell.width), q.height = static_cast<float>(cell.height);
  q.texture = art.boxPlates[plate - 1];
  q.colour = colourOf(c.ints[6]);
  q.blend = Blend2d::Alpha;
  q.filter = Filter2d::Point;
  out.quads.push_back(q);
  out.depth = kNearest;
  return true;
}

// `0x25A110(a, b, x, y)` (K8 R7): the oval round (x, y) as three untextured, Gouraud, alpha-blended strips of 24 steps of 15 degrees (each step's corners truncated to whole pixels, as the packet's integers): black opaque
// from the ellipse of radii (640, 448) in to (a, b); black from alpha 0x80 at (a, b) to 0x28 at three fifths of them; a fan of black alpha 0x28 inside. Depth 0xFFFFFF. Always drawn.
bool oval(const view::MenuCall& c, RaceDraw& out) {
  constexpr int kSteps = 24;
  constexpr float kStep = 15.0f * 3.14159265358979f / 180.0f;
  constexpr std::int32_t kOpaque = 0x80, kInner = 0x28;
  const float a = static_cast<float>(asInt(c.ints[1])), b = static_cast<float>(asInt(c.ints[2]));
  const std::int32_t x = asInt(c.ints[3]), y = asInt(c.ints[4]);
  // No guard on the half-axes (the game has none): at a = b = 0, the first tick of the round list's pick panel (`gauge(0, ..)`), the outer band closes on the centre and the whole 4:3 screen is opaque
  // black (playtest 3.2: refusing it drew nothing, and the course's picture flashed at full level for that tick). The inner bands and the fan are then of no area.
  struct Corner {
    float x, y;
  };
  const auto at = [&](int i, float rx, float ry) {
    const float angle = static_cast<float>(i % kSteps) * kStep;
    return Corner{static_cast<float>(x + static_cast<std::int32_t>(core::gameCos(angle) * rx)), static_cast<float>(y + static_cast<std::int32_t>(core::gameSin(angle) * ry))};
  };
  const auto band = [&](float ox, float oy, std::int32_t outerAlpha, float ix, float iy, std::int32_t innerAlpha) {
    const Rgba outer = withAlpha(0, outerAlpha), inner = withAlpha(0, innerAlpha);
    for (int i = 0; i < kSteps; ++i) {
      const Corner o0 = at(i, ox, oy), n0 = at(i, ix, iy), o1 = at(i + 1, ox, oy), n1 = at(i + 1, ix, iy);
      Triangle2d t;
      t.blend = Blend2d::Alpha;
      t.x0 = o0.x, t.y0 = o0.y, t.colour0 = outer;
      t.x1 = n0.x, t.y1 = n0.y, t.colour1 = inner;
      t.x2 = o1.x, t.y2 = o1.y, t.colour2 = outer;
      out.triangles.push_back(t);
      t.x0 = n0.x, t.y0 = n0.y, t.colour0 = inner;
      t.x1 = o1.x, t.y1 = o1.y, t.colour1 = outer;
      t.x2 = n1.x, t.y2 = n1.y, t.colour2 = inner;
      out.triangles.push_back(t);
    }
  };
  band(kScreenWide, kScreenHigh, kOpaque, a, b, kOpaque);
  band(a, b, kOpaque, a * 3.0f / 5.0f, b * 3.0f / 5.0f, kInner);
  const Rgba centre = withAlpha(0, kInner);
  for (int i = 0; i < kSteps; ++i) {
    const Corner p0 = at(i, a * 3.0f / 5.0f, b * 3.0f / 5.0f), p1 = at(i + 1, a * 3.0f / 5.0f, b * 3.0f / 5.0f);
    Triangle2d t;
    t.blend = Blend2d::Alpha;
    t.x0 = static_cast<float>(x), t.y0 = static_cast<float>(y), t.colour0 = centre;
    t.x1 = p0.x, t.y1 = p0.y, t.colour1 = centre;
    t.x2 = p1.x, t.y2 = p1.y, t.colour2 = centre;
    out.triangles.push_back(t);
  }
  // [ours] A layer wider than 4:3: the oval keeps its shape in the middle (the builder anchors it Centre) and the opaque black goes on to the layer's edges, as the outer ring covers the 4:3 screen.
  for (const float left : {-2.0f * kScreenWide, kScreenWide}) {
    Quad2d q;
    q.x = left, q.y = 0.0f, q.width = 2.0f * kScreenWide, q.height = kScreenHigh;
    q.colour = withAlpha(0, kOpaque);
    q.blend = Blend2d::Alpha;
    out.quads.push_back(q);
  }
  out.depth = kNearest;
  out.anchor = view::MenuAnchor::Centre;
  return true;
}

// `0x2A5450(x, y, size, direction, colour)` (K8 music player, the help's arrows): one flat, alpha-blended triangle (the GIF tag's strip of three vertices) in the colour as it is (red, green, blue, the alpha on the 0x80
// scale), depth 0xFFFFFF. Its tip is `5 size / 6` above (direction 0) or below (1) the point, or `size` left (2) or right (3) of it; its base is `size` across through the point, at right angles to the tip. The
// routine's loop writes the same triangle twice (its counter runs from 1 down past 0 and nothing in it changes), so the arrow is blended twice. Another direction is not one the player draws: refused.
bool helpArrow(const view::MenuCall& c, RaceDraw& out) {
  constexpr std::int32_t kTipNumerator = 5, kTipDenominator = 6;   // the vertical tip's reach: 5 size / 6
  constexpr int kPasses = 2;                                        // the routine's loop writes the triangle twice
  const std::int32_t x = asInt(c.ints[1]), y = asInt(c.ints[2]), size = asInt(c.ints[3]), direction = asInt(c.ints[4]);
  if (direction < 0 || direction > 3 || size <= 0) return false;
  const bool vertical = direction < 2;
  std::int32_t tipX = 0, tipY = 0;
  switch (direction) {
    case 0: tipY = -(size * kTipNumerator) / kTipDenominator; break;
    case 1: tipY = (size * kTipNumerator) / kTipDenominator; break;
    case 2: tipX = -size; break;
    default: tipX = size; break;
  }
  const std::int32_t half = size / 2;
  Triangle2d t;
  t.x0 = static_cast<float>(x + tipX), t.y0 = static_cast<float>(y + tipY);
  t.x1 = static_cast<float>(vertical ? x - half : x), t.y1 = static_cast<float>(vertical ? y : y - half);
  t.x2 = static_cast<float>(vertical ? x + half : x), t.y2 = static_cast<float>(vertical ? y : y + half);
  t.colour0 = t.colour1 = t.colour2 = plainColourOf(c.ints[5]);
  t.blend = Blend2d::Alpha;
  for (int pass = 0; pass < kPasses; ++pass) out.triangles.push_back(t);
  out.depth = kNearest;
  return true;
}

}  // namespace

bool isRaceSend(const view::MenuCall& call) { return call.primitive == view::MenuPrimitive::DirectPacket && call.ints[0] == kSend && call.intCount >= 2; }

std::optional<std::uint32_t> raceUploadOf(const view::MenuCall& call) {
  if (call.primitive != view::MenuPrimitive::DirectPacket) return std::nullopt;
  if (call.ints[0] == kSwitch) {
    const std::uint32_t n = call.intCount >= 2 ? call.ints[1] : call.extra[0];   // the pause's switches carry n as an argument; the hint strip's (`kit.directPacket`) in `extra`
    return n < kRacePackets ? n : kRaceUploadNone;
  }
  if (!isRaceSend(call)) return std::nullopt;
  const std::uint32_t slot = call.ints[1], extra = call.extra[0];
  if (slot >= kSlotPacket0 && slot < kSlotPacket0 + 4 * kSection10Packet && (slot - kSlotPacket0) % 4 == 0) return (slot - kSlotPacket0) / 4;
  if (slot == kSlotSection10) return kSection10Packet;
  if (slot == kSlotInfoSheet) return kRaceUploadMenus;
  if (slot == kSlotCourse0 + 2 * 4 && extra > 0 && extra <= kCourseSlotCount) return kRaceUploadCourseName | (extra - 1);
  if (slot == kSlotPlate && extra > 0) return kRaceUploadPlate | (extra - 1);
  if (slot >= kSlotCourse0 && slot < kSlotCourse0 + 4 * kMenuSlots && (slot - kSlotCourse0) % 4 == 0) return kRaceUploadSlot | (slot - kSlotCourse0) / 4;
  return kRaceUploadNone;
}

std::optional<std::uint32_t> writerUploadOf(const view::MenuCall& call) {
  const auto n = view::packet_writer::slotOf(call);
  if (!n || (*n & kRaceUploadKind) != 0) return std::nullopt;   // (a slot past the upload's field is none the race's loader fills)
  return kRaceUploadWriter | *n;
}

RaceHelperKind raceHelperKind(std::uint32_t address) {
  switch (address) {
    case kSprite: case kPanel: case kLine: case kRing: case kFade: case kBars: case kDigits: case kScroll: case kBox: case kOval: case kScreenFill: case kHelpArrow: return RaceHelperKind::Drawing;
    case kLetter: return RaceHelperKind::Letter;
    case kSwitch: case kSend: case kWriter: return RaceHelperKind::Switch;
    case kAlpha: case kFilter: case kRoomFilter: return RaceHelperKind::StateOnly;
    default: break;
  }
  for (const std::uint32_t a : kNotDrawing)
    if (a == address) return RaceHelperKind::NotDrawing;
  return RaceHelperKind::Unknown;
}

// K8 U5: the records page's oval (`0x277860`'s first call) is drawn over the menus too; K8 U6: the box `0x252CC0` with its title plate (the course card), from the plates the menus' conversion holds.
bool raceHelperDrawsOnMenuLayer(std::uint32_t address) { return address == kBars || address == kOval || address == kBox || address == kScreenFill; }

std::optional<std::uint32_t> racePacketOf(const view::MenuCall& call) {
  if (call.primitive != view::MenuPrimitive::DirectPacket || call.ints[0] != kSwitch || call.ints[1] >= kRacePackets) return std::nullopt;
  return call.ints[1];
}

// The integers (the address and its arguments) a drawing helper reads: a call recorded with fewer (the arguments in `extra` through `MenuKit::directPacket`, or lost) reads zeros as its arguments and would draw a
// degenerate shape (the status report's oval of half-axes 0 round (0, 0)); it is not drawn, so that it counts among the calls not drawn. 0 for a helper that reads no integer or has its own checks.
std::uint8_t integersRead(std::uint32_t address) {
  switch (address) {
    case kOval: return 5;         // a, b, x, y
    case kBars: return 6;         // count, row, colour, x, y
    case kScreenFill: return 3;   // colour, blend
    case kBox: return 7;          // the row, x, y, two zero words, the colour
    default: return 0;
  }
}

bool drawRaceHelper(const view::MenuCall& c, const MenuRaceArt& art, std::uint32_t packet, const std::string& text, RaceDraw& out) {
  if (c.intCount < integersRead(c.ints[0])) return false;
  RaceDraw made;
  bool drawn = false;
  switch (c.ints[0]) {
    case kSprite: drawn = sprite(c, art, packet, made); break;
    case kPanel: drawn = panel(c, art, packet, made); break;
    case kLine: drawn = line(c, made); break;
    case kRing: drawn = ring(c, art, made); break;
    case kFade: drawn = fade(c, made); break;
    case kBars: drawn = bars(c, made); break;
    case kDigits: drawn = digits(c, art, packet, made); break;
    case kScroll: drawn = scroll(c, art, packet, text, made); break;
    case kBox: drawn = box(c, art, packet, made); break;
    case kOval: drawn = oval(c, made); break;
    case kScreenFill: drawn = screenFill(c, made); break;
    case kHelpArrow: drawn = helpArrow(c, made); break;
    default: break;
  }
  if (drawn) out = std::move(made);
  return drawn;
}

bool drawRaceLetter(const view::MenuSceneRequest& request, const MenuRaceArt& art, RaceDraw& out) {
  namespace word = view::race_letter_word;
  const std::uint32_t glyph = request.words[word::kGlyph], mode = request.words[word::kMode];
  const float scale = floatOf(request.words[word::kScale]);
  const std::int32_t slant = static_cast<std::int32_t>(mode & 0xFu);
  if (glyph >= art.letters.size() || (mode & 1u) != 0 || slant == 3 || !(scale > 0.0f)) return false;
  const core::Mat4 turn = core::rotationZ(floatOf(request.words[word::kTurn]));
  const float x = floatOf(request.words[word::kX]), y = floatOf(request.words[word::kY]), lift = floatOf(request.words[word::kLift]);
  const Rgba colour = plainColourOf(request.words[word::kColour]);
  constexpr float kSixteenths = 16.0f;
  RaceDraw made;
  for (const MenuLetterTriangleArt& t : art.letters[glyph].triangles) {
    Triangle2d tri;
    float* const px[3] = {&tri.x0, &tri.x1, &tri.x2};
    float* const py[3] = {&tri.y0, &tri.y1, &tri.y2};
    for (std::size_t k = 0; k < 3; ++k) {
      const std::int32_t gx = t.x[k], gy = t.y[k];
      const std::int32_t across = slant != 0 ? gx - gy / slant : gx;   // C integer division
      const core::Vec4 row{static_cast<float>(across) / kSixteenths, static_cast<float>(gy) / kSixteenths * art.letterSqueeze + lift / kSixteenths, 0.0f, 1.0f};
      const core::Vec4 turned = core::transform(turn, row);
      *px[k] = turned.x * scale + x;
      *py[k] = turned.y * scale + y;
    }
    tri.colour0 = tri.colour1 = tri.colour2 = colour;
    tri.blend = Blend2d::Alpha;
    made.triangles.push_back(tri);
  }
  made.depth = kFlatDepth;
  out = std::move(made);
  return true;
}

bool drawRaceStrip(const view::MenuSceneRequest& request, RaceDraw& out) {
  namespace word = view::race_strip_word;
  const float x0 = static_cast<float>(asInt(request.words[word::kX0])), y0 = static_cast<float>(asInt(request.words[word::kY0]));
  const float x1 = static_cast<float>(asInt(request.words[word::kX1])), y1 = static_cast<float>(asInt(request.words[word::kY1]));
  if (!(x1 > x0) || !(y1 > y0)) return false;
  Quad2d q;
  q.x = x0, q.y = y0, q.width = x1 - x0, q.height = y1 - y0;
  q.colour = plainColourOf(request.words[word::kColour]);
  q.blend = Blend2d::Alpha;
  out = RaceDraw{};
  out.quads.push_back(q);
  out.depth = 0;   // the packet writes the nearest depth; the builder lays a race frame's panel under its pieces (D1707) and sets it
  return true;
}

// K10 (docs/status/k10/retire.md): the GIF tag `0x2126C000_00008003` with registers 0x51 is a fan of three vertices (one triangle), Gouraud and alpha-blended, untextured: RGBAQ then XYZ2 per vertex, the same
// colour on all three, Z 0xFFFFFF.
bool drawRaceTriangle(const view::MenuSceneRequest& request, RaceDraw& out) {
  namespace word = view::race_triangle_word;
  const auto at = [&](std::size_t x, std::size_t y) { return std::array<float, 2>{static_cast<float>(asInt(request.words[x])), static_cast<float>(asInt(request.words[y]))}; };
  const auto a = at(word::kX0, word::kY0), b = at(word::kX1, word::kY1), c = at(word::kX2, word::kY2);
  if ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) == 0.0f) return false;
  Triangle2d t;
  t.x0 = a[0], t.y0 = a[1];
  t.x1 = b[0], t.y1 = b[1];
  t.x2 = c[0], t.y2 = c[1];
  t.colour0 = t.colour1 = t.colour2 = plainColourOf(request.words[word::kColour]);
  t.blend = Blend2d::Alpha;
  out = RaceDraw{};
  out.triangles.push_back(t);
  out.depth = kNearest;
  return true;
}

}  // namespace kamata::render::menu
