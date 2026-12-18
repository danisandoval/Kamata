#include "ui/menu/kit/ext/vs_profile.h"

#include "ui/menu/kit/ext/vs_names.h"

namespace kamata::ui::menu::kit::ext::vs {

namespace {

constexpr std::uint32_t kProfileTable = 0x3055F8;   // the executable's preset colours: three groups of four lines of three bytes
constexpr std::uint32_t kGroups = 3, kLines = 4;
constexpr std::uint8_t kPresetNumber = 99;

// The colour groups' source in the executable's table: the groups 0 and 1 at 12 bytes a group, the third at 36.
std::uint32_t presetGroupAt(std::uint32_t group) { return kProfileTable + (group != 2 ? 12 * group : 0x24); }

}  // namespace

void defaultProfile(MenuKit& kit, Pool& pool, int player) {
  const std::uint32_t base = kPlayerStride * static_cast<std::uint32_t>(player);
  // The preset's name, as the game's immediates store it (two 8-byte stores and a terminator).
  constexpr char kPresetName[] = "RIDGECITY PRESET";
  for (std::uint32_t i = 0; i < sizeof kPresetName; ++i) setByte(pool, kProfileName + base + i, static_cast<std::uint8_t>(kPresetName[i]));
  for (std::uint32_t at = kProfileBodyStart; at < kProfileBodyStart + area::kCarBytes; ++at) setByte(pool, at + base, 0);   // the 27 car bytes after the name, 0x1E49934 to 0x1E4994E
  setByte(pool, kPlayerBytes + player_byte::kNumber + base, kPresetNumber);
  for (const std::uint32_t at : kProfileTwos) setByte(pool, at + base, 2);
  for (const std::uint32_t at : {kPlayerBytes + player_byte::kPlayerFlag1, kPlayerBytes + player_byte::kPaint, kPlayerBytes + player_byte::kEmblem, kProfileColourSlot}) setByte(pool, at + base, 0);
  for (std::uint32_t group = 0; group < kGroups; ++group)
    for (std::uint32_t line = 0; line < kLines; ++line)
      for (std::uint32_t k = 0; k < 3; ++k) setWord(pool, playerColourAt(static_cast<std::uint32_t>(player), group, line, k), kit.exeByte(presetGroupAt(group) + 3 * line + k));
  setByte(pool, kPlayerBytes + player_byte::kCar + base, 0);
  setByte(pool, kProfileFlag + base, 1);
  setByte(pool, kPlayerBytes + player_byte::kColourGroup + base, 0);
}

// `0x2B0F38`. The record's bytes the game copies are the career fields at those offsets (`team_number` at 0x83 is the number, `car_select_choice` at 0x85 the first flag, `emblem_variant` at 0x88 the paint,
// `emblem_index` at 0x87 the emblem, `colour_slot` at 0x89 the profile's colour slot), whatever the career calls them.
void copyProfile(Pool& pool, int player, const career::Record& record) {
  const std::uint32_t base = kPlayerStride * static_cast<std::uint32_t>(player);
  std::uint32_t i = 0;
  do setByte(pool, kProfileName + base + i, record.name_long[i]);   // `0x2D6730`: a string copy, up to and with its terminator
  while (record.name_long[i++] != 0 && i < record.name_long.size());
  for (std::uint32_t k = 0; k < area::kCarBytes; ++k) setByte(pool, kProfileBodyStart + base + k, static_cast<std::uint8_t>(record.car_state[k]));
  setByte(pool, kPlayerBytes + player_byte::kPlayerFlag1 + base, static_cast<std::uint8_t>(record.car_select_choice));
  setByte(pool, kPlayerBytes + player_byte::kNumber + base, static_cast<std::uint8_t>(record.team_number));
  setByte(pool, kPlayerBytes + player_byte::kPaint + base, static_cast<std::uint8_t>(record.emblem_variant));
  setByte(pool, kPlayerBytes + player_byte::kEmblem + base, static_cast<std::uint8_t>(record.emblem_index));
  setByte(pool, kProfileColourSlot + base, static_cast<std::uint8_t>(record.colour_slot));
  for (std::uint32_t group = 0; group < kGroups; ++group)
    for (std::uint32_t line = 0; line < kLines; ++line) {
      const career::Rgb& rgb = record.team_colours[group][line];
      setWord(pool, playerColourAt(static_cast<std::uint32_t>(player), group, line, 0), rgb.r);
      setWord(pool, playerColourAt(static_cast<std::uint32_t>(player), group, line, 1), rgb.g);
      setWord(pool, playerColourAt(static_cast<std::uint32_t>(player), group, line, 2), rgb.b);
    }
  setByte(pool, kProfileFlag + base, 0);
  setByte(pool, kPlayerBytes + player_byte::kCar + base, 0);
  setByte(pool, kPlayerBytes + player_byte::kColourGroup + base, byteAt(pool, kProfileColourSlot + base));
}

}  // namespace kamata::ui::menu::kit::ext::vs
