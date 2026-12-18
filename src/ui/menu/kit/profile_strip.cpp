// The player's profile strip `0x274588` (docs/status/k8/k3.md), drawn by the dispatcher's prelude for the words 3 and 4 (the career menus: the mode carousel, the race mode list, the Grand Prix runner): the player's
// name in 3D letters, "no.NN" beside it, three lines in the team's colours and the distance driven, right aligned. Written from what the function does; every number it shows is the career record's.
#include <cstring>

#include "ui/menu/kit/ext/draw_primitives.h"
#include "ui/menu/kit/ext/u1b_primitives.h"
#include "ui/menu/kit/menu_kit.h"
#include "ui/menu/kit/text_ref.h"

namespace kamata::ui::menu {

namespace {

// Sites (the trace's `ra`; the three team-colour fetches `0x274B08` are not logged calls).
constexpr Site kLetters = 0x274610, kNumberColour = 0x27462C, kNumberText = 0x274644, kLineA = 0x274670, kLineB = 0x27469C, kLineC = 0x2746C8, kDistanceWidth = 0x2747CC, kDistanceColour = 0x2747DC,
               kDistanceText = 0x2747F4;

// The game's numbers: the letters' cursor start (366.0, 36.0), the font and places of the texts, the lines.
constexpr float kCursorX = 366.0f, kCursorY = 36.0f;
constexpr std::uint32_t kLettersMode = 0xB300;
constexpr int kColourEntry = 0xFB;
constexpr int kNumberFont = 1, kNumberY = 0x15, kNumberBack = 0x6C;
constexpr int kDistanceFontWidth = 4, kDistanceFont = 5, kDistanceRight = 0x26C, kDistanceY = 0x36;
constexpr int kLineY[3] = {0x2A, 0x2E, 0x32};
constexpr int kLineX0[3] = {0xA4, 0x8D, 0xBE}, kLineX1[3] = {0x215, 0x201, 0x229};
// Executable texts: the number format, the distance's parts.
constexpr std::uint32_t kFormatNumber = 0x334088, kFormatMiles1 = 0x334090, kFormatMiles2 = 0x334098, kFormatMiles3 = 0x32CD50, kTextDistance = 0x32CD60, kTextMiles = 0x3340A0;

// `0x2596B8(name, 0)`: the half width of the name in the letters' own advance, negated. The loop starts at the second character and runs through the terminator, as the game's does.
float nameHalfWidth(const KitTables& tables, const std::uint8_t* name, std::size_t length, float scale) {
  float sum = 0.0f;
  if (length != 0) {
    std::size_t at = 0;
    do {
      ++at;
      const std::uint8_t c = at <= length ? name[at] : 0;
      const std::uint8_t index = static_cast<std::uint8_t>(c - 0x21);
      sum = sum + (tables.profileAdvance[index] + 90.0f) * scale * 0.0625f;
      if (c == 0) break;
    } while (true);
  }
  return -sum * 0.5f;
}

// `0x274B08(line)`: the colour of one of the three lines from the team colours. The selector byte (the emblem index) maps the line to one of the four colours of the colour slot.
std::uint32_t lineColour(const career::Record& record, int line) {
  const int emblem = record.emblem_index;
  int which = line;
  if (emblem == 1) which = line > 1 ? 1 : 0;
  else if (emblem == 0) which = line == 1 ? 1 : 0;
  const career::Rgb& rgb = record.team_colours[static_cast<std::size_t>(record.colour_slot) % record.team_colours.size()][static_cast<std::size_t>(which) % 4];
  return static_cast<std::uint32_t>(rgb.r + (rgb.b + 0x1E) * 0x10000 + (rgb.g + 0x1E) * 0x100 - 0x7fffffe2);
}

}  // namespace

float MenuKit::lettersHalfWidth(const std::uint8_t* name, std::size_t length, float scale) const { return nameHalfWidth(context_.tables, name, length, scale); }

void MenuKit::profileStrip() {
  const career::Record& record = context_.record;
  std::size_t length = 0;
  while (length < record.name_long.size() && record.name_long[length] != 0) ++length;
  const std::string_view name(reinterpret_cast<const char*>(record.name_long.data()), length);

  const float cursor = kCursorX + nameHalfWidth(context_.tables, record.name_long.data(), length, context_.tables.profileScale);
  letters3d(*this, kLetters, runtimeText(context_.frame, name), kLettersMode, cursor, kCursorY, context_.tables.profileScale);
  const std::uint32_t number = kit::ext::u1b::bufferText(context_.frame, kFormatNumber, {kit::ext::u1b::FormatArg::number(static_cast<std::uint8_t>(record.team_number))});
  text(kNumberText, kNumberFont, static_cast<int>(cursor) - kNumberBack, kNumberY, number, colour(kNumberColour, kColourEntry));
  const std::uint32_t lineSites[3] = {kLineA, kLineB, kLineC};
  for (int i = 0; i < 3; ++i) gradientLine(*this, lineSites[i], kLineX0[i], kLineY[i], kLineX1[i], kLineY[i], lineColour(record, i), 0, 0xFFFFFF);

  // The distance in miles: thousands separated by commas, then "distance " before and " miles" after.
  const int whole = static_cast<int>(record.career_distance) / 1000;   // the game's iVar1
  const int thousands = whole / 1000;                                   // iVar3
  using Arg = kit::ext::u1b::FormatArg;
  std::uint32_t amount;
  if (thousands == 0) amount = kit::ext::u1b::bufferText(context_.frame, kFormatMiles1, {Arg::number(whole)});   // [the game passes no argument here (a leftover register); the miles are assumed, seen only at 0]
  else if (whole / 1000000 == 0) amount = kit::ext::u1b::bufferText(context_.frame, kFormatMiles2, {Arg::number(thousands), Arg::number(whole % 1000)});
  else amount = kit::ext::u1b::bufferText(context_.frame, kFormatMiles3, {Arg::number(whole / 1000000), Arg::number(thousands % 1000), Arg::number(whole % 1000)});   // [third argument assumed]
  const std::uint32_t distance = joinText(context_.frame, {exeText(kTextDistance), amount, exeText(kTextMiles)});
  const int width = textWidth(kDistanceWidth, kDistanceFontWidth, distance);
  text(kDistanceText, kDistanceFont, kDistanceRight - width, kDistanceY, distance, colour(kDistanceColour, kColourEntry));
}

}  // namespace kamata::ui::menu
