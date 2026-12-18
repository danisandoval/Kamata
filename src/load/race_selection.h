#pragma once
// The words of the game's hub that choose what a race takes from the disc (the menu, or the demo's script, writes them), in one place, and the game's
// modes as `core::RaceMode`. Every part of the loader that picks an entry takes these words.
#include <array>
#include <cstdint>

#include "assets/release.h"
#include "core/race_mode.h"
#include "core/status.h"
#include "sim/sim_data.h"

namespace kamata::load {

// A player's words of the menu (hub +0xC0, 0x70 bytes a player): the class of car and its variant, four words the car's entry copies and the choice of gearbox.
struct PlayerMenu {
  std::int32_t carClass = 0;    // +0xC0
  std::int32_t variant = 0;     // +0xC4
  std::int32_t bodyVariant = 0; // +0xD0: the entry's second word (the record's `emblem_index`: the paint's pattern)
  std::int32_t partSet = 0;     // +0xD4: the entry's third word (the record's `emblem_variant`: the wheel type, the part-set bundle `0x22C598` reads)
  std::int32_t colour = 0;       // +0xD8: the entry's fifth word (rewritten for a class from 6 up)
  std::int32_t number = 0;      // +0xDC: the entry's fourth word, for a model under 12 (the record's `team_number` for the menus' player)
  std::int32_t manual = 0;      // +0xC8: the player's choice of gearbox (the car's body keeps it)
  // +0xF0: the four colours of the player's own paint (three words each, 16 bytes apart), used when `colour` is negative (docs/formats/CAR_PAINT.md 2). They come from
  // the front end and are neither on the disc nor in the loader's images.
  std::array<std::array<std::int32_t, 3>, 4> ownColours{};
};

struct RaceSelection {
  core::RaceMode mode = core::RaceMode::GrandPrix;  // hub +0
  std::int32_t difficulty = 0;       // hub +8, the difficulty option: the Grand Prix indexes the executable's table by it, the duel and Pac-Man add it to a base, the 99 Trial takes seven groups to it
  std::int32_t classWord = 0;        // hub +0xC, the class: the Grand Prix takes seven groups to it; the two-player race and the demo ask whether it is zero; the duel starts the records at it (its opponent: sim::isBattleRoyal)
  bool reverse = false;       // hub +0x10
  std::int32_t group = 0;            // hub +0x18: the course group
  std::int32_t courseSub = 0;        // hub +0x1C: which of the group's courses (`assets::courseIndexOf`)
  std::int32_t carCount = 0;         // hub +0x34: the cars of the race
  std::int32_t playerCount = 0;      // hub +0xAC (at most the two players)
  std::int32_t computerCars = 0;     // hub +0xB0
  // The menu's own words (not the hub's: the game's save record, 0x1E2D14A and 0x1E2D14E, halfwords) that pick an entry of the rank table at 0x3054B8: the first-lap sign's rank and the finish's voice limit read
  // `table[menuClass * 4 + menuRound]` (0x214D30, 0x254870). The grand prix's class (0 to 5) and its round (0 to 3); both zero in a race the menu did not set.
  std::int32_t menuClass = 0;        // 0x1E2D14A
  std::int32_t menuRound = 0;        // 0x1E2D14E
  std::array<PlayerMenu, sim::kPlayerSpecCount> players{};
};

// The entry of the rank table the menu's words name (`validateSelection` refuses a class or round outside the table, so the result is in 0 .. assets::kRankTableEntries - 1 for a valid selection).
inline std::int32_t rankTableEntry(const RaceSelection& s) { return s.menuClass * assets::kRankTableRounds + s.menuRound; }

// Refuses a selection no race can have: a course group the disc does not have, more players than the game's two, cars that do not fit the pool or that the
// players and computer cars do not make.
core::Status validateSelection(const RaceSelection& selection);

}  // namespace kamata::load
