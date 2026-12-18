#pragma once
// The race the menus chose, as the host's race start (K8 H1, register row D1392's end): the Grand Prix runner's `RaceStart` result (`ui::menu::race_start::` payload: course, time of day, class, round, laps, reverse,
// car, the points byte; docs/status/k8/u1b-runner.md) becomes the words that start a race (`RaceStart`: `load::RaceSelection` for the loader and `sim::RaceConfig` for the set-up), from the table of the
// races the host starts (`race_modes`), and the player's car is the one the car select chose (D1421, paid in playtest 6): its class and variant, gearbox, emblem and the record's team paint.
//
// What the payload's words mean in the game (docs/research/k6-modes.md 2): the course is the hub's course group (`0x1DBFCF8`), the time of day the course within the group (`0x1DBFCFC`: 0 day, 1 evening, 2 night), the class
// the Grand Prix's class, the round the record's round, `reverse` 1 for class 3. A class-2 race is the oval's checkpoint race (hub +0x14).
//
// Stand-in, a register row of docs/status/k8/h1.md: the opponents are the 13 computer cars of the designed race (the game's field for the Grand Prix is 14 cars).
#include <cstdint>
#include <string>

#include "career/record.h"
#include "host/race_start.h"
#include "ui/menu/kit/ext/exe_tables.h"
#include "ui/menu/kit/ext/vs_frame_race.h"

namespace kamata::host {

// The runner's choice, words as the machine gives them.
struct MenuRaceChoice {
  std::uint32_t course = 0, timeOfDay = 0, classId = 0, round = 0, laps = 0, reverse = 0, car = 0;
  std::uint32_t number = 0;   // the team's car number (`race_start::kNumber`, the record's `team_number` as a signed word): the player's car's `PlayerMenu::number` (issue #29: dropped until then)
  std::int32_t track = 0;   // the course card's music (`race_start::kTrack`, `0x1DC0040`): the race's `trackChoice`, -1 none (playtest 3)
  std::uint32_t mode = 0;   // the runner's mode word (`race_start::kMode`, hub +0): 0 Grand Prix, 1 Duel, 2 Time Attack, 3 Free Run, 4 99 Trial, 5 Pac-Man (playtest 3: routed)
  std::uint32_t variant = 0;   // the mode half of the record's word `0x1E2D14C` (`race_start::kVariant`): the Time Attack class, which `0x27FCD8` reads to pick the record tables of a Time Attack or Free Run race (D1947 4)
};

// The car table's rows as the menus' tables keep them (`ExeTables::carRows`: a row's halfwords, the class at 4 and the variant at 5).
using MenuCarRows = ui::menu::kit::ext::exe::CarRows;

// The start words of the race `choice` names, over the record the menus hold (difficulty, team colours, the chosen car: its row of `cars`, its gearbox and emblem), routed by its mode word to the mode's race
// (`race_modes`' entry at the words the runner wrote). Fails, saying why, for a choice no race can have (a mode word no runner writes, a course group or time of day the loader does not know, a car past the table).
core::Outcome<RaceStart> raceStartOfMenus(const MenuRaceChoice& choice, const career::Record& record, const MenuCarRows& cars);

// The two-player race the VS menu chose (D2009, docs/behaviour/menus/vs_entry.md): the `RaceStart` result with the two-player mode (`race_start::kMode` = 6) carries no more than the mode; the choice itself (the rules
// of VS01 to VS03 and both players' cars, gearboxes, emblems and colours) is the VS machine's pool, which `vs::raceChoiceOf` (`0x2B1058`) turns into the hub's words and this into the host's race start, from the
// table of the races the host starts (`race_modes`: "two-players", or "two-players-cars" when the rules are the car race's, with the computer cars). `trackChoice` is the course card's music, -1 for none. Fails,
// saying why, for a choice no race can have (laps or course out of the loader's range, a car class the builder does not know).
core::Outcome<RaceStart> raceStartOfVs(const ui::menu::kit::ext::vs::RaceChoice& choice, const career::Record& record, std::int32_t trackChoice);

// One line for the log: "Grand Prix class 0 round 1, course 2 day, 3 laps, car 0".
std::string describeMenuRace(const MenuRaceChoice& choice);

}  // namespace kamata::host
