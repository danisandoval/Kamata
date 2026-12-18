// The game's menus in the host (K8 H0): the wiring, not the screens.
//
// 1. The menus' pad mapping and driver, no disc: the keys are the pad's Start, Cross (the decision), Triangle (the cancel) and the directions, the race's pedals are not buttons, the words are the driver's, an absent
//    second port is cleared, a held button repeats after 46 updates.
// 2. A `--menus` run over the pad words of the walk W1's main menu span (the oracle's trace the walk file W1.txt names, k8-w1-v6: ticks 1014 to 1112): `MenuRun` (the pad driver over the controls the trace's held words say, the flow screen, the host's
//    services and tables) makes, at every tick, the frame the menu module makes by itself (`stepMenu` over the trace's own recorded pad words, the same tables and a fake of the services). Their hashes must be equal at every
//    tick, and the host's pad words must equal the trace's. The main menu draws about 1,200 calls a tick, so equal hashes prove the pads, the context, the tables and the services are wired as the module expects; they do
//    not prove a screen (the walk rows do). Skipped (77) without KAMATA_MENU_TRACES (folder with k8-w1-v3/menu.kmtr) or KAMATA_DISC_FOLDER (the executable and the archive).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "assets/game_files.h"
#include "career/codec.h"
#include "career/new_record.h"
#include "host/menu_record_defaults.h"
#include "assets/menu/menu_colours.h"
#include "core/library_random.h"
#include "host/menu_browser.h"
#include "host/menu_flow_screen.h"
#include "host/default_race.h"
#include "host/menu_race_start.h"
#include "host/prepared_race.h"
#include "host/record_team_name.h"
#include "host/menu_mode_band.h"
#include "host/menu_text_bank.h"
#include "host/menu_pad_driver.h"
#include "host/race_controls.h"
#include "host/menu_run.h"
#include "host/menu_tables.h"
#include "menu/trace_reader.h"
#include "render/menu/menu_text.h"
#include "ui/menu/kit/ext/u1b_primitives.h"
#include "ui/menu/kit/ext/vs_names.h"
#include "ui/menu/screens/vs_entry/vs_pool.h"
#include "ui/menu/kit/ext/vs_frame_race.h"
#include "ui/menu/kit/text_ref.h"
#include "ui/menu/machine/menu_machine.h"
#include "view/menu_calls.h"
#include "view/menu_scene_kinds.h"

namespace {

// A car table whose every row is class 0 variant 0 (the race the tests stored their figures with).
const kamata::host::MenuCarRows kNoCars{};

using namespace kamata;
int g_failures = 0;

#define CHECK(cond)                                                                    \
  do {                                                                                 \
    if (!(cond)) {                                                                     \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                      \
      ++g_failures;                                                                    \
    }                                                                                  \
  } while (0)

void padUnit() {
  host::MenuPadDriver pads;
  host::ControlState c;
  c.confirm = true;
  flow::PadWordsPair w = pads.step(c);
  CHECK(w[0].held == host::kMenuCross && w[0].pressed == host::kMenuCross && w[0].decision == 0x40);
  CHECK(w[1].held == 0 && w[1].pressed == 0);   // nobody at the second port
  w = pads.step(c);
  CHECK(w[0].pressed == 0 && w[0].previous == host::kMenuCross);
  c = {};
  c.back = true;
  w = pads.step(c);
  CHECK(w[0].cancel == host::kMenuTriangle && w[0].decision == 0);
  c = {};
  c.up = true;
  c.throttle = 255;   // the keyboard's accelerator is the up key: not a button here, or every arrow would also decide
  w = pads.step(c);
  CHECK(w[0].held == host::kMenuUp && w[0].decision == 0);
  c = {};
  c.start = true;
  w = pads.step(c);
  CHECK(w[0].decision == 0x800 && w[0].held == host::kMenuStart);
  c = {};
  c.left = true;
  c.second.right = true;
  w = pads.step(c);
  CHECK(w[1].held == host::kMenuRight);   // a second pad is plugged in when someone presses it
  c = {};
  w = pads.step(c);
  CHECK(pads.pads()[1].scheme == 0xFFFFFFFFu);   // no second gamepad and nobody pressing: port 1 is empty
  c.second.connected = true;
  w = pads.step(c);
  CHECK(pads.pads()[1].connection == sim::kPresentedMode && w[1].held == 0);   // a second gamepad is plugged in: port 1 holds a connected pad with nothing pressed (the VS menu's second player)
  c.second.confirm = true;
  w = pads.step(c);
  CHECK(w[1].pressed == host::kMenuCross);
  host::MenuPadDriver held;
  host::ControlState down;
  down.down = true;
  std::uint16_t repeats = 0;
  for (int tick = 0; tick < 60; ++tick) {
    const flow::PadWordsPair r = held.step(down);
    if (tick > 0 && r[0].repeat != 0) ++repeats;
  }
  CHECK(repeats == 3);   // after 46 unchanged updates, then every 6: ticks 46, 52 and 58 of 60
}

// The screen browser's keys (F1 to F5) over fake controls: no window, no device. The list, the choice by name, next and previous (wrapping), hold, one tick for each press while held, enter again.
class FakeControls final : public host::RaceControls {
 public:
  const std::optional<host::ControlState>& controls() const override { return state_; }
  void set(const host::BrowserKeys& keys) {
    host::ControlState c;
    c.browser = keys;
    state_ = c;
  }

 private:
  std::optional<host::ControlState> state_;
};

void browserUnit() {
  host::MenuBrowser browser;
  CHECK(browser.count() > 10);
  CHECK(browser.choose("status_report") && browser.chosenAny());
  const std::size_t at = browser.position();
  host::BrowserKeys keys;
  keys.next = true;
  host::MenuBrowser::Decision d = browser.update(keys);   // F2: the screen after, entered
  CHECK(d.enter && d.run && browser.position() == (at + 1) % browser.count());
  d = browser.update(keys);   // held: no second edge
  CHECK(!d.enter);
  keys = {};
  browser.update(keys);
  keys.previous = true;
  d = browser.update(keys);   // F1: back to the first
  CHECK(d.enter && browser.position() == at);
  keys = {};
  browser.update(keys);
  keys.pause = true;
  d = browser.update(keys);   // F3: hold
  CHECK(browser.paused() && !d.run);
  keys = {};
  CHECK(!browser.update(keys).run);   // held: no tick
  keys.step = true;
  CHECK(browser.update(keys).run);    // F4: one tick for a press
  CHECK(!browser.update(keys).run);   // the key held down makes no more
  keys = {};
  browser.update(keys);
  keys.restart = true;
  d = browser.update(keys);   // F5: the same screen again, and the tick runs
  CHECK(d.enter && d.run && browser.position() == at);
  host::MenuBrowser wrap;
  keys = {};
  keys.previous = true;
  wrap.update(keys);   // nothing chosen: F1 goes to the last
  CHECK(wrap.position() == wrap.count() - 1);
  CHECK(!wrap.choose("no_such_screen"));
}

// `0x2B1058` on a filled pool (no disc): the rules' bytes of either rule set, the course split by 7, the variant byte 2 reading the next row, the colour group of a car below 0x12, a car past the table.
void vsChoiceUnit() {
  namespace vs = ui::menu::kit::ext::vs;
  namespace exe = ui::menu::kit::ext::exe;
  exe::CarRows cars{};
  cars[3][exe::kCarRowClass] = 1;  cars[3][exe::kCarRowVariant] = 10;
  cars[4][exe::kCarRowClass] = 2;  cars[4][exe::kCarRowVariant] = 11;
  cars[0x14][exe::kCarRowClass] = 7;  cars[0x14][exe::kCarRowVariant] = 20;
  vs::Pool pool{};
  vs::setByte(pool, vs::kRules, 0);
  vs::setByte(pool, vs::kPlainCourse, 9);   // course 2 of the second seven: reversed
  vs::setByte(pool, vs::kPlainTime, 1);
  vs::setByte(pool, vs::kPlainLaps, 6);
  vs::setByte(pool, vs::kPlainChoice, 1);
  const std::uint32_t one = vs::kPlayerBytes, two = vs::kPlayerBytes + vs::kPlayerStride;
  vs::setByte(pool, one + vs::player_byte::kCar, 3);
  vs::setByte(pool, one + vs::player_byte::kVariant, 2);   // the next row's variant
  vs::setByte(pool, one + vs::player_byte::kColourGroup, 1);
  vs::setByte(pool, one + vs::player_byte::kGearbox, 1);
  vs::setByte(pool, one + vs::player_byte::kNumber, 7);
  vs::setWord(pool, vs::playerColourAt(0, 1, 2, 1), 77);
  vs::setByte(pool, two + vs::player_byte::kCar, 0x14);
  auto chosen = vs::raceChoiceOf(pool, cars);
  CHECK(chosen.ok());
  if (chosen.ok()) {
    const vs::RaceChoice& c = chosen.value;
    CHECK(!c.carRace && c.opponents == 0 && c.reverse == 1 && c.course == 2 && c.timeOfDay == 1 && c.laps == 6 && c.rubberBand == 1);
    CHECK(c.players[0].carClass == 1 && c.players[0].carVariant == 11 && c.players[0].gearbox == 1 && c.players[0].number == 7 && c.players[0].ownColours == -1 && c.players[0].colours[2][1] == 77);
    CHECK(c.players[1].carClass == 7 && c.players[1].carVariant == 20 && c.players[1].ownColours == 0 && c.players[1].colours[2][1] == 0);
  }
  vs::setByte(pool, vs::kRules, 1);   // the car race: its own bytes, three laps, ten on the last course of the class
  vs::setByte(pool, vs::kClassCourse, 6);
  vs::setByte(pool, vs::kClassTime, 2);
  vs::setByte(pool, vs::kClassOpponent, 1);
  vs::setByte(pool, vs::kClassChoice, 0);
  chosen = vs::raceChoiceOf(pool, cars);
  CHECK(chosen.ok() && chosen.value.carRace && chosen.value.opponents == 2 && chosen.value.course == 6 && chosen.value.laps == 10 && chosen.value.timeOfDay == 2 && chosen.value.rubberBand == 0);
  vs::setByte(pool, vs::kClassCourse, 5);
  chosen = vs::raceChoiceOf(pool, cars);
  CHECK(chosen.ok() && chosen.value.laps == 3);
  vs::setByte(pool, one + vs::player_byte::kCar, 0x1F);   // the next row (0x20) is past the table
  CHECK(!vs::raceChoiceOf(pool, cars).ok());
}

// The menus' race choice becomes the race's start words (no disc).
void raceUnit() {
  career::Record record;
  record.difficulty = 1;
  host::MenuRaceChoice choice{2, 0, 0, 0, 3, 0, 0, 7};   // the owner's path: course group 2, day, class 0 round 0, 3 laps, team number 7 (the designed race's)
  auto start = host::raceStartOfMenus(choice, record, kNoCars);
  CHECK(start.ok());
  if (start.ok()) {
    host::RaceStart designed = host::defaultRaceStart();
    designed.selection.players[0].ownColours = {};   // a fresh record's team colours are black, and the car takes them as the game's (playtest 7; the designed race keeps its red)
    CHECK(start.value.selection.group == 2 && start.value.selection.courseSub == 0 && start.value.config.lapThreshold == 3 && !start.value.selection.reverse);
    CHECK(start.value.selection.difficulty == 1 && start.value.selection.classWord == 0);
    CHECK(host::encodeRaceStart(start.value) == host::encodeRaceStart(designed));   // the path's race is the designed default race, word for word
  }
  choice = {4, 2, 3, 2, 3, 1, 5, 0};   // class 3 (the reversed one), night, another group
  start = host::raceStartOfMenus(choice, record, kNoCars);
  CHECK(start.ok() && start.value.selection.reverse && start.value.config.reverse == 1 && start.value.selection.courseSub == 2 && start.value.selection.menuClass == 3 && start.value.selection.menuRound == 2);
  choice = {2, 0, 2, 0, 10, 0, 0, 0};
  start = host::raceStartOfMenus(choice, record, kNoCars);
  CHECK(start.ok() && start.value.config.checkpointRace == 1 && start.value.config.lapThreshold == 10);   // class 2 is the oval's checkpoint race
  CHECK(start.ok() && start.value.config.rampWord == 0);   // round 0 of class 2: not the final
  // The final-round word (the runner's state 6): round 3 of any class, and class 4's only round (public issue 2: the won final's replay plays the win's theme)
  for (std::uint32_t cls = 0; cls <= 5; ++cls) {
    for (std::uint32_t round = 0; round <= 3; ++round) {
      start = host::raceStartOfMenus({2, 0, cls, round, 3, 0, 0, 0}, record, kNoCars);
      const std::uint32_t want = round == 3 || (cls == 4 && round == 0) ? 1u : 0u;
      CHECK(start.ok() && start.value.config.rampWord == want);
    }
  }
  start = host::raceStartOfMenus({.course = 2, .classId = 4, .laps = 3, .mode = 2}, record, kNoCars);
  CHECK(start.ok() && start.value.config.rampWord == 0);   // other modes: 0 (0x213C18)
  start = host::raceStartOfMenus({2, 0, 0, 0, 3, 0, 0, 0, 7}, record, kNoCars);
  CHECK(start.ok() && start.value.config.trackChoice == 7);   // the course card's music is the race's track (playtest 3)
  start = host::raceStartOfMenus({2, 0, 0, 0, 3, 0, 0, 0, -1}, record, kNoCars);
  CHECK(start.ok() && start.value.config.trackChoice == -1);   // none
  // The team's number is the player's car's (issue #29: every runner copies the record's byte 0x83 to the hub's +0xDC; the car was number 7, the designed race's, whatever the factory set), in every mode.
  for (const std::uint32_t mode : {0u, 2u, 3u}) {
    start = host::raceStartOfMenus({.course = 2, .laps = 3, .number = 42, .mode = mode}, record, kNoCars);
    CHECK(start.ok() && start.value.selection.players[0].number == 42);
  }
  // Issue #29: the career's team name (the record's `name_long` up to its terminator) is the lap and gain signs' name; an unnamed slot shows the executable's default.
  {
    career::Record named;
    CHECK(host::teamNameOf(named).empty());
    const char kName[] = "KAMATA RT";
    std::copy(kName, kName + sizeof kName - 1, named.name_long.begin());
    CHECK(host::teamNameOf(named) == "KAMATA RT");
    named.name_long.fill('W');   // a full name: the terminator is the array's last byte, which this record lacks
    CHECK(host::teamNameOf(named).size() == named.name_long.size());
    assets::HudArt art;
    art.signTexts.rival = "R.T.SOLVALOU";
    CHECK(host::hudTeamName(art, "KAMATA RT") == "KAMATA RT" && host::hudTeamName(art, "") == "R.T.SOLVALOU");
  }
  start = host::raceStartOfMenus({.course = 2, .laps = 3, .number = 0xFFFFFFFFu}, record, kNoCars);
  CHECK(start.ok() && start.value.selection.players[0].number == -1);   // the payload's word is the record's byte sign-extended, as the game's `lb`
  // The other runners' choices are routed by their mode word (playtest 3): the course list's words for the Time Attack and the Free Run (no laps word: the recording's 3), the opponent for the Duel (4 is Battle
  // Royal's five cars), the fixed words of the 99 Trial and Pac-Man; a mode word no runner writes is refused.
  start = host::raceStartOfMenus({.course = 4, .timeOfDay = 2, .laps = 3, .reverse = 1, .mode = 2}, record, kNoCars);
  CHECK(start.ok() && start.value.selection.mode == core::RaceMode::TimeAttack && start.value.selection.group == 4 && start.value.selection.courseSub == 2 && start.value.selection.reverse &&
        start.value.selection.carCount == 1 && start.value.selection.computerCars == 0 && start.value.config.lapThreshold == 3 && start.value.selection.difficulty == 1);
  start = host::raceStartOfMenus({.course = 1, .timeOfDay = 1, .laps = 0, .mode = 3}, record, kNoCars);
  CHECK(start.ok() && start.value.config.mode == core::RaceMode::FreeRun && start.value.config.surfaceWord == 1 && start.value.config.courseSub == 1 && start.value.config.lapThreshold == 3);
  start = host::raceStartOfMenus({.course = 3, .timeOfDay = 1, .classId = 4, .laps = 3, .mode = 1}, record, kNoCars);
  CHECK(start.ok() && start.value.selection.mode == core::RaceMode::Duel && start.value.selection.classWord == 4 && start.value.selection.carCount == 5 && start.value.selection.computerCars == 4);
  start = host::raceStartOfMenus({.course = 4, .classId = 0, .laps = 3, .mode = 1}, record, kNoCars);
  CHECK(start.ok() && start.value.selection.classWord == 0 && start.value.selection.carCount == 2 && start.value.selection.group == 4);
  start = host::raceStartOfMenus({.classId = 4, .laps = 99, .mode = 4}, record, kNoCars);
  CHECK(start.ok() && start.value.config.mode == core::RaceMode::NinetyNineTrial && start.value.config.lapThreshold == 99 && start.value.config.checkpointRace == 1 && start.value.selection.carCount == 14);
  start = host::raceStartOfMenus({.course = 2, .classId = 4, .laps = 3, .mode = 5}, record, kNoCars);
  CHECK(start.ok() && start.value.config.mode == core::RaceMode::PacMan && start.value.selection.group == 2 && start.value.selection.carCount == 5);
  // The VS menu's race (mode 6, D2009): both players' blocks word for word, the rules from the hub's words, the car race's computer cars when the opponents word is set.
  {
    ui::menu::kit::ext::vs::RaceChoice vs;
    vs.course = 3; vs.timeOfDay = 1; vs.reverse = 1; vs.laps = 5;
    vs.players[0].carClass = 2; vs.players[0].carVariant = 1; vs.players[0].gearbox = 1; vs.players[0].number = 7; vs.players[0].ownColours = -1;
    vs.players[0].colours[1] = {10, 20, 30};
    vs.players[1].carClass = 4; vs.players[1].number = 9;
    auto two = host::raceStartOfVs(vs, record, 6);
    CHECK(two.ok() && two.value.selection.mode == core::RaceMode::TwoPlayers && two.value.selection.playerCount == 2 && two.value.selection.computerCars == 0 && two.value.selection.carCount == 2);
    vs.rubberBand = 1;
    two = host::raceStartOfVs(vs, record, 6);
    CHECK(two.ok() && two.value.config.rubberBandSwitch == 1);
    CHECK(two.ok() && two.value.selection.group == 3 && two.value.selection.courseSub == 1 && two.value.selection.reverse && two.value.config.lapThreshold == 5 && two.value.config.trackChoice == 6);
    CHECK(two.ok() && two.value.selection.players[0].carClass == 2 && two.value.selection.players[0].variant == 1 && two.value.selection.players[0].manual == 1 && two.value.selection.players[0].number == 7 &&
          two.value.selection.players[0].colour == -1 && two.value.selection.players[0].ownColours[1][2] == 30 && two.value.selection.players[1].carClass == 4 && two.value.selection.players[1].number == 9);
    vs.carRace = true; vs.opponents = 2;
    two = host::raceStartOfVs(vs, record, -1);
    CHECK(two.ok() && two.value.selection.classWord == 2 && two.value.selection.computerCars == 4 && two.value.selection.carCount == 6);
    vs.laps = 0;
    CHECK(!host::raceStartOfVs(vs, record, -1).ok());
  }
  // The records the race starts from are the career's tables (`0x27FCD8`): a Time Attack's by the class the runner's variant names and the course kind (its sections too), a Free Run's by class and group, the
  // Grand Prix's by round (class 0) or course kind, the Duel's by opponent; a table at 0 keeps the recordings' defaults.
  {
    career::Record held = record;
    held.time_attack[1].best_lap[2 + 7][0].value = 61234;
    held.time_attack[1].lap_sectors[2 + 7] = {1, 2, 3};
    held.time_attack[1].best_lap[2][0].value = 70000;
    held.gp_round_best[1].best_lap = 80000;
    held.gp_course_best[5].best_lap = 90000;
    held.mode1_best[3].best_lap = 95000;
    held.mode5_best_lap = 99000;
    start = host::raceStartOfMenus({.course = 2, .laps = 3, .reverse = 1, .mode = 2, .variant = 1}, held, kNoCars);
    CHECK(start.ok() && start.value.config.bestLap == 61234 && start.value.config.bestSections[0] == 1 && start.value.config.bestSections[2] == 3);
    start = host::raceStartOfMenus({.course = 2, .laps = 3, .mode = 3, .variant = 1}, held, kNoCars);
    CHECK(start.ok() && start.value.config.bestLap == 70000);
    start = host::raceStartOfMenus({.course = 2, .classId = 0, .round = 1, .laps = 3, .mode = 0}, held, kNoCars);
    CHECK(start.ok() && start.value.config.bestLap == 80000);
    start = host::raceStartOfMenus({.course = 5, .classId = 1, .laps = 3, .mode = 0}, held, kNoCars);
    CHECK(start.ok() && start.value.config.bestLap == 90000);
    start = host::raceStartOfMenus({.course = 3, .classId = 3, .laps = 3, .mode = 1}, held, kNoCars);
    CHECK(start.ok() && start.value.config.bestLap == 95000);
    start = host::raceStartOfMenus({.course = 2, .classId = 4, .laps = 3, .mode = 5}, held, kNoCars);
    CHECK(start.ok() && start.value.config.bestLap == 99000);
    start = host::raceStartOfMenus({.course = 2, .laps = 3, .mode = 2, .variant = 2}, held, kNoCars);   // class 2's table is empty: the recording's default stays
    CHECK(start.ok() && start.value.config.bestLap == 54765);
  }
  CHECK(!host::raceStartOfMenus({.course = 2, .laps = 0, .mode = 2}, record, kNoCars).ok());   // a Time Attack of no laps: the runner's laps are checked as the Grand Prix's
  CHECK(!host::raceStartOfMenus({.course = 2, .laps = 3, .mode = 6}, record, kNoCars).ok());   // 1P vs 2P is not a runner's race start
  CHECK(!host::raceStartOfMenus({.course = 2, .laps = 3, .mode = 7}, record, kNoCars).ok());   // no mode
  CHECK(!host::raceStartOfMenus({9, 0, 0, 0, 3, 0, 0, 0}, record, kNoCars).ok());    // a group the loader does not have
  CHECK(!host::raceStartOfMenus({2, 0, 7, 0, 3, 0, 0, 0}, record, kNoCars).ok());    // a class the game does not have
  CHECK(!host::raceStartOfMenus({2, 0, 0, 0, 0, 0, 0, 0}, record, kNoCars).ok());    // no laps
  record.team_colours[0][0] = {10, 20, 30};
  start = host::raceStartOfMenus({2, 0, 0, 0, 3, 0, 0, 0}, record, kNoCars);
  CHECK(start.ok() && start.value.selection.players[0].ownColours[0][0] == 10);   // the record's team paint
  // The chosen car (D1421, playtest 6): the record's car row's class and variant (halfwords 4 and 5), its gearbox choice and emblem; a special car (class 6 up) takes its entry's paint; a row past the table is refused.
  host::MenuCarRows cars{};
  cars[4] = {9, 9, 9, 0, 3, 1};
  cars[20] = {9, 9, 9, 0, 7, 0};
  record.selected_car = 4;
  record.car_select_choice = 1;
  record.emblem_index = 5;
  record.emblem_variant = -2;
  start = host::raceStartOfMenus({2, 0, 4, 0, 3, 0, 0, 0}, record, cars);
  const load::PlayerMenu& chosen = start.value.selection.players[0];
  CHECK(start.ok() && chosen.carClass == 3 && chosen.variant == 1 && chosen.manual == 1 && chosen.bodyVariant == 5 && chosen.partSet == -2 && chosen.colour == -1);
  record.selected_car = 20;
  start = host::raceStartOfMenus({2, 0, 4, 0, 3, 0, 0, 0}, record, cars);
  CHECK(start.ok() && start.value.selection.players[0].carClass == 7 && start.value.selection.players[0].colour == 0);
  record.selected_car = 4;
  record.colour_slot = 4;   // the game's slot is uint8(slot) % 3: 1 here, whose lines are black: black paint, as the game's
  start = host::raceStartOfMenus({2, 0, 4, 0, 3, 0, 0, 0}, record, cars);
  CHECK(start.ok() && start.value.selection.players[0].ownColours[0][0] == 0 && start.value.selection.players[0].ownColours[0][1] == 0);
  record.colour_slot = 0;
  record.selected_car = 32;
  CHECK(!host::raceStartOfMenus({2, 0, 4, 0, 3, 0, 0, 0}, record, cars).ok());
  record.selected_car = 0;
  // The layout handles map to sections, and a word that is no handle is no bank.
  host::MenuTextBank bank({{2, 0, 2, 0, 8, 0, 0, 0, 0x41, 0}, {}});
  std::uint32_t installed = 0;
  bank.follow(&installed);
  CHECK(bank.count() == 2 && bank.half(0, 0) == 0x41);   // 0: section 0
  installed = host::layoutHandle(1);
  CHECK(bank.count() == 0);
  installed = 5;
  CHECK(bank.count() == 0 && bank.half(0, 0) == 0);
  // K8 R7: on a race-side page the race's text file of the mode is the block, whatever the machine installed; then the menus' again.
  bank.addRaceFile({1, 0, 1, 0, 8, 0, 0, 0, 0x42, 0});
  installed = 0;
  bank.useRace(0);
  CHECK(bank.count() == 1 && bank.half(0, 0) == 0x42);
  bank.useRace(3);   // a mode with no file: no text
  CHECK(bank.count() == 0);
  bank.useMenus();
  CHECK(bank.count() == 2 && bank.half(0, 0) == 0x41);
}

constexpr std::uint32_t kPadBlock = 0x368380;

std::uint16_t le16(const std::vector<std::uint8_t>& b, std::size_t at) { return static_cast<std::uint16_t>(b[at] | (b[at + 1] << 8)); }

// What the module's own run is given: no sound played, music query "none".
class ReferenceServices final : public ui::menu::MenuServices {
 public:
  std::int32_t sound(ui::menu::Site, ui::menu::SoundFn fn, std::span<const std::int32_t>) override { return fn == ui::menu::SoundFn::MusicQuery ? -1 : (fn == ui::menu::SoundFn::MusicReady ? 1 : 0); }
  std::uint32_t random(ui::menu::Site) override { return 0; }
};

// The trace the walk W1 is checked against: the `trace` line of tests/menu/walks/W1.txt, so that the host test follows the kit lane's newest trace.
std::string traceOfWalk() {
  std::ifstream walk(std::string(KAMATA_MENU_WALKS_DIR) + "/W1.txt");
  std::string line;
  while (std::getline(walk, line)) {
    if (line.rfind("trace ", 0) == 0) return line.substr(6);
  }
  return "k8-w1-v6/menu.kmtr";
}

int traceRun() {
  const char* traces = std::getenv("KAMATA_MENU_TRACES");
  const char* discFolder = std::getenv("KAMATA_DISC_FOLDER");
  if (traces == nullptr || discFolder == nullptr) {
    std::printf("host_menus_run: SKIPPED, KAMATA_MENU_TRACES or KAMATA_DISC_FOLDER is not set\n");
    return 77;
  }
  const std::string path = std::string(traces) + "/" + traceOfWalk();
  if (!std::ifstream(path).good()) {
    std::printf("host_menus_run: SKIPPED, no trace %s\n", path.c_str());
    return 77;
  }
  auto game = assets::GameFiles::open(std::filesystem::path(discFolder));
  if (!game.ok()) {
    std::printf("host_menus_run: SKIPPED, %s\n", game.error.c_str());
    return 77;
  }
  auto bytes = assets::readWholeFile(game.value->files(), game.value->release().bootExecutable);
  auto image = assets::ExecutableImage::parse(std::move(bytes.value));
  auto colours = assets::readMenuColours(game.value->archive(), game.value->release().menu);
  auto tables = host::MenuTables::make(image.value, game.value->release());
  if (!bytes.ok() || !image.ok() || !colours.ok() || !tables.ok()) {
    std::printf("FAIL: the menus' data: %s %s %s %s\n", bytes.error.c_str(), image.error.c_str(), colours.error.c_str(), tables.error.c_str());
    return 1;
  }
  {   // K8 R7 (D1551): a stack-slot word reads the executable's text it copies; a float argument prints with the format's precision
    constexpr std::uint32_t kRetry = 0x333F60, kTotal = 0x32C7F8;
    const std::string retry = tables.value->lookup()(kRetry);
    CHECK(!retry.empty() && tables.value->lookup()(ui::menu::stackSlotText(kRetry, 10)) == retry && tables.value->lookup()(ui::menu::stackSlotText(kRetry, 0)) == retry);
    view::MenuCallFrame frame;
    const std::uint32_t total = ui::menu::kit::ext::u1b::bufferText(frame, kTotal, {ui::menu::kit::ext::u1b::FormatArg::number(1), ui::menu::kit::ext::u1b::FormatArg::number(2), ui::menu::kit::ext::u1b::FormatArg::number(3),
                                                                                    ui::menu::kit::ext::u1b::FormatArg::real(2.5f)});
    view::MenuCall text;
    text.primitive = view::MenuPrimitive::Text;
    text.intCount = 5;
    text.ints[3] = total;
    frame.calls.push_back(text);
    const view::MenuCallFrame plain = tables.value->resolved(frame);
    const std::string shown = render::menu::resolveMenuText(plain.calls[0].ints[3], plain.textPool, tables.value->lookup());
    CHECK(shown.find("2.500") != std::string::npos && shown.find("unevaluable") == std::string::npos);
  }

  menutest::MenuTrace trace;
  std::string error;
  if (!trace.open(path, error)) {
    std::printf("FAIL: %s\n", error.c_str());
    return 1;
  }
  const int block = trace.blockIndex(kPadBlock);
  std::vector<menutest::TraceTick> ticks;
  menutest::MenuTrace::Before before;
  if (block < 0 || !trace.readSpan(1014, 1112, ticks, before, error) || ticks.size() != 99) {
    std::printf("FAIL: the trace's span 1014 to 1112: %s\n", error.c_str());
    return 1;
  }

  host::MenuRun run({.tables = *tables.value, .colours = colours.value.words, .quiet = true});
  // The module by itself: the same state, tables and record, the pad words as the trace recorded them.
  ui::menu::MenuState state = ui::menu::makeMenuStart();
  for (std::size_t i = 0; i < colours.value.words.size() && i < state.kit.colours.size(); ++i) state.kit.colours[i] = colours.value.words[i];
  ReferenceServices services;
  ui::menu::CallRecorder calls;
  kamata::career::Record record{};
  view::MenuCallFrame frame;

  std::size_t equalFrames = 0, padMismatches = 0, presses = 0;
  std::uint64_t calls_total = 0;
  for (std::size_t t = 0; t < ticks.size(); ++t) {
    const std::vector<std::uint8_t>& b = ticks[t].blocks[static_cast<std::size_t>(block)];
    host::ControlState controls;   // the controls that make the trace's held word
    const std::uint16_t held = le16(b, 0x1C);
    controls.up = (held & host::kMenuUp) != 0;
    controls.down = (held & host::kMenuDown) != 0;
    controls.left = (held & host::kMenuLeft) != 0;
    controls.right = (held & host::kMenuRight) != 0;
    controls.start = (held & host::kMenuStart) != 0;
    controls.confirm = (held & host::kMenuCross) != 0;
    controls.back = (held & host::kMenuTriangle) != 0;
    run.step(controls);
    const flow::PadWords& host = [&]() -> const flow::PadWords& {
      static flow::PadWords copy;
      const sim::Pad& pad = run.pads().pads()[0];
      const sim::PadMenuWords& w = run.pads().words()[0];
      copy = {pad.buttons, pad.lastButtons, w.pressed, w.released, w.repeat, w.counter, w.decision, w.cancel, w.decisionB, w.cancelB};
      return copy;
    }();
    // The pad words against the trace's (the counter and the repeat start from the driver's own count, not the game's at tick 1014: the walk holds no repeat).
    const bool same = host.held == held && host.pressed == le16(b, 0x20) && host.released == le16(b, 0x22) && host.decision == le16(b, 0x44) && host.cancel == le16(b, 0x46) && host.decisionB == le16(b, 0x48) &&
                      host.cancelB == le16(b, 0x4A) && (t == 0 || host.previous == le16(b, 0x1E));
    if (!same) ++padMismatches;
    if (host.pressed != 0) ++presses;

    // The module's own tick over the trace's record.
    ui::menu::MenuPads pads;
    pads.pad[0] = {le16(b, 0x1C), le16(b, 0x1E), le16(b, 0x20), le16(b, 0x22), le16(b, 0x24), le16(b, 0x26), le16(b, 0x44), le16(b, 0x46), le16(b, 0x48), le16(b, 0x4A), 0};
    state.outside[ui::menu::outside_word::kFlowHandler] = 0x50001;
    tables.value->bindPool(&frame.textPool);
    ui::menu::MenuContext context{frame, services, tables.value->kit(), calls, record};
    ui::menu::stepMenu(state, pads, context);
    tables.value->bindPool(nullptr);
    calls_total += frame.calls.size();
    if (view::hashMenuCallFrame(run.screen().frame()) == view::hashMenuCallFrame(frame)) ++equalFrames;
  }
  std::printf("host_menus_run: %zu ticks, %zu frames equal the menu module's (%llu calls), %zu pad-word mismatches, %zu pressed ticks, %llu sounds counted, %llu unported\n", ticks.size(), equalFrames,
              static_cast<unsigned long long>(calls_total), padMismatches, presses, static_cast<unsigned long long>(run.screen().services().sounds()), static_cast<unsigned long long>(run.screen().unported()));
  CHECK(equalFrames == ticks.size());
  CHECK(padMismatches == 0);
  CHECK(calls_total > 50000);   // a run that drew nothing proves nothing
  CHECK(presses >= 1);
  CHECK(run.screen().unported() == 0);

  // The text bank read from the archive against the bank the oracle held in RAM at the runner's first tick (W1 tick 1651: the pointer word `*0x335014` and the bytes behind it): the runner's layout section.
  auto bank = host::MenuTextBank::read(*game.value);
  CHECK(bank.ok());
  if (bank.ok()) {
    std::printf("host_menus_run: layout sections' text counts:");
    for (std::uint32_t k = 0; k < bank.value.sections(); ++k) std::printf(" %u:%u", k, static_cast<unsigned>(bank.value.section(k).size() >= 2 ? le16(bank.value.section(k), 0) : 0));
    std::printf("\n");
    const int pointerBlock = trace.blockIndex(0x335014), bankBlock = trace.indirectBlockIndex(0x335014);
    std::vector<menutest::TraceTick> later;
    menutest::MenuTrace::Before ignore;
    if (pointerBlock >= 0 && bankBlock >= 0 && trace.readSpan(1651, 1651, later, ignore, error) && later.size() == 1) {
      const std::vector<std::uint8_t>& ram = later[0].blocks[static_cast<std::size_t>(bankBlock)];
      const auto le32 = [](const std::vector<std::uint8_t>& b, std::size_t at) { return static_cast<std::uint32_t>(b[at] | (b[at + 1] << 8) | (b[at + 2] << 16) | (static_cast<std::uint32_t>(b[at + 3]) << 24)); };
      const std::uint32_t base = le32(later[0].blocks[static_cast<std::size_t>(pointerBlock)], 0);
      std::uint32_t installed = host::layoutHandle(host::kSectionRunner);
      bank.value.follow(&installed);
      const std::uint32_t texts = le16(ram, 2);
      CHECK(bank.value.count() == texts && texts > 10);
      std::size_t compared = 0, differing = 0;
      for (std::uint32_t id = 0; id < texts; ++id) {
        const std::uint32_t pointer = le32(ram, id * 4 + 4);
        for (std::uint32_t i = 0; i < 40; ++i) {
          const std::size_t at = pointer - base + i * 2;
          if (at + 2 > ram.size()) break;
          const std::uint16_t want = le16(ram, at);
          ++compared;
          if (bank.value.half(id, i) != want) ++differing;
          if (want == 0) break;
        }
      }
      std::printf("host_menus_run: the runner's text bank: %u texts, %zu halfwords compared, %zu differ\n", texts, compared, differing);
      CHECK(differing == 0 && compared > 100);
    } else {
      std::printf("host_menus_run: the trace holds no text bank at tick 1651 (%s): that check is skipped\n", error.c_str());
    }
  }
  return g_failures == 0 ? 0 : 1;
}

}  // namespace

// The browser inside the flow screen, over the disc's tables: `--screen status_report` starts there, F2 enters the next, F3 holds (no machine tick), F4 makes one, and an entry shows the screen's group and screen words.
int browserRun() {
  const char* discFolder = std::getenv("KAMATA_DISC_FOLDER");
  if (discFolder == nullptr) {
    std::printf("host_menus_browser: SKIPPED, KAMATA_DISC_FOLDER is not set\n");
    return 77;
  }
  auto game = assets::GameFiles::open(std::filesystem::path(discFolder));
  if (!game.ok()) {
    std::printf("host_menus_browser: SKIPPED, %s\n", game.error.c_str());
    return 77;
  }
  auto bytes = assets::readWholeFile(game.value->files(), game.value->release().bootExecutable);
  auto image = assets::ExecutableImage::parse(std::move(bytes.value));
  auto colours = assets::readMenuColours(game.value->archive(), game.value->release().menu);
  auto tables = host::MenuTables::make(image.value, game.value->release());
  if (!bytes.ok() || !image.ok() || !colours.ok() || !tables.ok()) {
    std::printf("FAIL: the menus' data\n");
    return 1;
  }
  FakeControls controls;
  host::MenuFlowScreen screen({.tables = *tables.value, .colours = colours.value.words, .controls = &controls, .browse = true, .screen = "mode_carousel", .quiet = true});
  core::LibraryRandomStream random{0};
  flow::ScreenInput input;
  const auto tick = [&](std::uint64_t t) {
    flow::ScreenContext context{random, t == 0 ? flow::ScreenExit::Menus : flow::ScreenExit::Next, t};
    screen.step(input, context);
  };
  std::uint64_t t = 0;
  tick(t++);
  const auto group = [&] { return screen.state().block[ui::menu::word::kGroup]; };
  const auto name = [&] { return ui::menu::findScreen(group(), screen.state().block[ui::menu::word::kScreen]); };
  const int first = name();
  CHECK(first == ui::menu::findScreenByName("mode_carousel"));
  // K8 U5: a start in one of the carousel's screens runs under the prelude the game's way in leaves (4: the profile strip and the information line), as the oracle's W5e frames show over the factory; a start
  // in the factory, run to its main page and into the number editor (Down, Down, Cross), draws the information line (`0x250F28` from its prelude site `0x24EFE4`) in every frame, and before the editor's own calls.
  CHECK(screen.state().block[ui::menu::word::kPrelude] == 4);
  {
    FakeControls factoryControls;
    career::Record carNumber = career::Record{};
    carNumber.points_unlock_done = 1;   // the main page offers CAR NUMBER (the card of W5e: file byte 0x94)
    host::MenuFlowScreen factory({.tables = *tables.value, .colours = colours.value.words, .record = carNumber, .recordLoaded = true, .controls = &factoryControls, .screen = "factory", .quiet = true});
    constexpr ui::menu::Site kInfoLineFromPrelude = 0x24EFE4;
    host::MenuPadDriver driver;
    bool everyFrame = true, sawEditor = false;
    for (std::uint64_t ft = 0; ft < 700; ++ft) {
      host::ControlState press;
      press.down = ft == 400 || ft == 420;
      press.confirm = ft == 450;
      flow::ScreenInput padInput;
      padInput.pads = driver.step(press);
      flow::ScreenContext context{random, ft == 0 ? flow::ScreenExit::Menus : flow::ScreenExit::Next, ft};
      factory.step(padInput, context);
      if (ft < 2) continue;
      const auto& calls = factory.frame().calls;
      const auto info = std::find_if(calls.begin(), calls.end(), [](const view::MenuCall& c) { return c.site == kInfoLineFromPrelude; });
      if (info == calls.end()) everyFrame = false;
      if (factory.state().block[ui::menu::word::kState] == 4) sawEditor = true;   // the number editor
    }
    CHECK(factory.state().block[ui::menu::word::kPrelude] == 4);
    CHECK(everyFrame);
    CHECK(sawEditor);
  }
  tick(t++);
  const std::uint64_t ticks = screen.ticks();
  host::BrowserKeys keys;
  keys.pause = true;
  controls.set(keys);
  tick(t++);   // F3
  controls.set({});
  tick(t++);
  tick(t++);
  CHECK(screen.ticks() == ticks);   // held: the machine did not tick
  keys = {};
  keys.step = true;
  controls.set(keys);
  tick(t++);   // F4
  CHECK(screen.ticks() == ticks + 1);
  controls.set({});
  tick(t++);
  CHECK(screen.ticks() == ticks + 1);
  keys = {};
  keys.next = true;
  controls.set(keys);
  tick(t++);   // F2: the next screen, entered at its state 0
  CHECK(name() >= 0 && name() != first && screen.state().block[ui::menu::word::kState] <= 1);
  controls.set({});
  tick(t++);
  keys = {};
  keys.previous = true;
  controls.set(keys);
  tick(t++);   // F1: back
  CHECK(name() == first);
  CHECK(!screen.overlay().empty());   // the overlay line says where we are
  std::printf("host_menus_browser: mode_carousel, F2, F1, F3, F4 and the overlay (%s)\n", screen.overlay().c_str());

  // K8 F1 (D1758, D1880): a loaded career (`--save`) is the record the menus hold after their first tick, byte for byte, with `--save`'s defaults as `menu_setup` installs them. Without `recordLoaded` (the
  // control) the first tick's rebuild shows: difficulty 0 (EASY), the default volumes, no awards.
  career::Record saved;
  saved.name_long[0] = 'F';
  saved.difficulty = 1;
  saved.volume_0 = 3;
  saved.sound_output_mode = 1;
  saved.event_log_count = 1;
  saved.event_log[0].type = 1;
  tables.value->useRecordDefaults(host::menuRecordDefaults(career::RecordDefaults{}, &saved));
  const auto afterFirstTicks = [&](bool loaded) {
    host::MenuRun run({.tables = *tables.value, .colours = colours.value.words, .record = saved, .recordLoaded = loaded, .quiet = true});
    for (int i = 0; i < 3; ++i) run.step(std::nullopt);
    return run.screen().record();
  };
  CHECK(career::encode_record(afterFirstTicks(true)) == career::encode_record(saved));
  const career::Record rebuilt = afterFirstTicks(false);
  CHECK(rebuilt.difficulty == 0 && rebuilt.volume_0 == 0xC && rebuilt.sound_output_mode == 0 && rebuilt.event_log_count == 0);
  std::printf("host_menus_browser: a loaded career survives the menus' first tick\n");
  return g_failures == 0 ? 0 : 1;
}

// K8 H2, no disc: the mode band's request is read from a frame by the builder's rule (the first kind 0x20; any 0x21 sets `swapped`), and the band's art holds the one sheet for every item and frame.
void modeBandUnit() {
  view::MenuCallFrame frame;
  CHECK(!host::MenuModeBand::requestOf(frame).has_value());
  view::MenuSceneRequest swizzle;
  swizzle.kind = static_cast<std::uint16_t>(view::MenuSceneKind::PictureSwizzle);
  frame.scenes.push_back(swizzle);   // a swizzle with no picture request is no request
  CHECK(!host::MenuModeBand::requestOf(frame).has_value());
  view::MenuSceneRequest first, second;
  first.kind = static_cast<std::uint16_t>(view::MenuSceneKind::Picture);
  first.words[0] = 7;
  first.words[1] = 22;
  second.kind = static_cast<std::uint16_t>(view::MenuSceneKind::Picture);
  second.words[0] = 3;
  second.words[1] = 4;
  frame.scenes = {first, second};
  const auto plain = host::MenuModeBand::requestOf(frame);
  CHECK(plain.has_value() && plain->item == 7 && plain->frame == 22 && !plain->swapped);
  frame.scenes = {first, swizzle, second};
  const auto swapped = host::MenuModeBand::requestOf(frame);
  CHECK(swapped.has_value() && swapped->item == 7 && swapped->frame == 22 && swapped->swapped);
  const assets::RgbaSheet blank = host::MenuModeBand::blank();
  CHECK(blank.width == 640 && blank.height == 160 && blank.rgba.size() == 640u * 160u * 4u);
  const host::MenuModeBand empty;   // an empty pack decodes nothing
  CHECK(!empty.picture({0, 0, false}).ok());
}

// D2009 item 4 (K8_PLAN 3.4): the hub the host writes for the VS menu's two-player race equals the oracle's block `1DBFCE0:C0` at the race's first tick. The VS choice is rebuilt from the trace's own VS words (the tick
// before the hand-off), `raceStartOfVs` makes the race from it, and the hub words that race stands for are compared with the trace's. Which words a `RaceSelection` stands for is `v1::selectionOf` (tests/v1/disc_race_data.h).
// Words the selection does not hold are named, not skipped: +0x04, +0x14 (the loader's own), +0x20 to +0x30 (the course's installers write them at the loader, not the menus), +0x38 to +0xA8 (the race's set-up and the
// hub's tables, from the sim's own state), +0xB4 to +0xBC. +0x368 (the rubber band, 0x1DC0048) is recorded and compared. The players' blocks (+0xC0 on) are outside the trace's blocks, so this check does not cover them: the unit check above (`raceChoiceOf` on a filled pool) covers the choice.
struct VsHubRun {
  const char* trace;
  std::uint32_t handoffFrom, handoffTo;   // the hand-off's first tick (the machine word 2) and the first race tick (the handler word 0x20000)
};

int hubCheck(const VsHubRun& run, const std::filesystem::path& discFolder, const std::string& tracesFolder) {
  const std::string path = tracesFolder + "/" + run.trace;
  if (!std::ifstream(path).good()) {
    std::printf("host_menus_run: SKIPPED, no trace %s\n", path.c_str());
    return 77;
  }
  auto game = assets::GameFiles::open(discFolder);
  if (!game.ok()) {
    std::printf("host_menus_run: SKIPPED, %s\n", game.error.c_str());
    return 77;
  }
  auto bytes = assets::readWholeFile(game.value->files(), game.value->release().bootExecutable);
  if (!bytes.ok()) {
    std::printf("FAIL: the menus' data: %s\n", bytes.error.c_str());
    return 1;
  }
  auto image = assets::ExecutableImage::parse(std::move(bytes.value));
  if (!image.ok()) {
    std::printf("FAIL: the menus' data: %s\n", image.error.c_str());
    return 1;
  }
  auto tables = host::MenuTables::make(image.value, game.value->release());
  if (!tables.ok()) {
    std::printf("FAIL: the menus' data: %s\n", tables.error.c_str());
    return 1;
  }
  menutest::MenuTrace trace;
  std::string error;
  if (!trace.open(path, error)) {
    std::printf("FAIL: %s\n", error.c_str());
    return 1;
  }
  std::vector<menutest::TraceTick> ticks;
  menutest::MenuTrace::Before before;
  if (!trace.readSpan(run.handoffFrom - 1, run.handoffTo, ticks, before, error) || ticks.size() != run.handoffTo - run.handoffFrom + 2) {
    std::printf("FAIL: the trace's span %u to %u: %s\n", run.handoffFrom - 1, run.handoffTo, error.c_str());
    return 1;
  }
  const auto wordAt = [&](const menutest::TraceTick& at, std::uint32_t address, std::uint32_t& value) {
    const auto& infos = trace.blockInfo();
    for (std::size_t b = 0; b < infos.size(); ++b)
      if (!infos[b].indirect && address >= infos[b].address && address + 4 <= infos[b].address + infos[b].length && at.blocks[b].size() >= address - infos[b].address + 4) {
        const std::uint8_t* p = at.blocks[b].data() + (address - infos[b].address);
        value = std::uint32_t{p[0]} | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24;
        return true;
      }
    return false;
  };
  // The VS pool at the end of the tick before the hand-off (the machine word is 2 there): every word the trace holds.
  namespace vs = ui::menu::kit::ext::vs;
  vs::Pool pool{};
  const menutest::TraceTick& machineEnd = ticks.front();
  for (std::size_t i = 0; i < vs::kPoolAddresses.size(); ++i) wordAt(machineEnd, vs::kPoolAddresses[i], pool[i]);
  const auto chosen = vs::raceChoiceOf(pool, tables.value->exe().carRows);
  CHECK(chosen.ok());
  if (!chosen.ok()) {
    std::printf("FAIL: the VS choice: %s\n", chosen.error.c_str());
    return 1;
  }
  const vs::RaceChoice& choice = chosen.value;
  // The difficulty is the menus' option (the record's), which the VS block does not hold: it is read from the hub at the end of the machine's tick, before the hand-off writes anything, and the race's tick must
  // still hold the same value once `raceStartOfVs` has clamped it.
  career::Record record;
  std::uint32_t difficulty = 0;
  CHECK(wordAt(machineEnd, 0x1DBFCE8, difficulty));
  record.difficulty = static_cast<std::int32_t>(difficulty);
  const menutest::TraceTick& race = ticks.back();
  auto start = host::raceStartOfVs(choice, record, -1);
  CHECK(start.ok());
  if (!start.ok()) {
    std::printf("FAIL: %s\n", start.error.c_str());
    return 1;
  }
  const load::RaceSelection& s = start.value.selection;
  struct Word { std::uint32_t offset; std::int32_t ours; const char* what; };
  const Word words[] = {{0x00, static_cast<std::int32_t>(core::word(s.mode)), "mode"}, {0x08, s.difficulty, "difficulty"}, {0x0C, s.classWord, "class (the opponents' choice)"},
                        {0x10, s.reverse ? 1 : 0, "direction"}, {0x18, s.group, "course group"}, {0x1C, s.courseSub, "time of day"}, {0x2C, start.value.config.lapThreshold, "laps"},
                        {0x34, s.carCount, "cars"}, {0xAC, s.playerCount, "players"}, {0xB0, s.computerCars, "computer cars"},
                        {0x368, static_cast<std::int32_t>(start.value.config.rubberBandSwitch), "rubber band (0x1DC0048)"}};
  for (const Word& w : words) {
    std::uint32_t theirs = 0;
    CHECK(wordAt(race, 0x1DBFCE0 + w.offset, theirs));
    if (static_cast<std::int32_t>(theirs) != w.ours) std::printf("FAIL: %s: hub +0x%X ours %d, oracle %d\n", w.what, w.offset, w.ours, static_cast<std::int32_t>(theirs));
    CHECK(static_cast<std::int32_t>(theirs) == w.ours);
  }
  std::printf("host_menus_run: %s hub words at the first race tick (%u) equal the oracle's\n", run.trace, run.handoffTo);
  return g_failures != 0 ? 1 : 0;
}

int vsHubRun() {
  const char* traces = std::getenv("KAMATA_MENU_TRACES");
  const char* discFolder = std::getenv("KAMATA_DISC_FOLDER");
  if (traces == nullptr || discFolder == nullptr) {
    std::printf("host_menus_run: SKIPPED, KAMATA_MENU_TRACES or KAMATA_DISC_FOLDER is not set\n");
    return 77;
  }
  const VsHubRun runs[] = {{"vs/d1a/menu.kmtr", 1692, 1952}, {"vs/vp1a/menu.kmtr", 1852, 2112}};
  int worst = 0;
  for (const VsHubRun& run : runs) {
    const int code = hubCheck(run, std::filesystem::path(discFolder), traces);
    if (code == 1) return 1;
    if (code != 0) worst = code;
  }
  return worst;
}

int main(int argc, char** argv) {
  if (argc > 1 && std::string(argv[1]) == "--trace") return traceRun();
  if (argc > 1 && std::string(argv[1]) == "--browser") return browserRun();
  if (argc > 1 && std::string(argv[1]) == "--vs-hub") return vsHubRun();
  modeBandUnit();
  browserUnit();
  raceUnit();
  vsChoiceUnit();
  padUnit();
  if (g_failures != 0) return 1;
  std::printf("host_menus_run: the pad mapping and driver pass\n");
  return 0;
}
