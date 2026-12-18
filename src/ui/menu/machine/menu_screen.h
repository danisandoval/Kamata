#pragma once
// Contract K4 of K8 (docs/K8_PLAN.md 3.2): what a screen is, what a tick of it returns and how screens are listed. A screen is a function of one tick: it reads and writes the machine's state through the kit (which
// holds the pads and the context) and returns what leaves the machine. A screen changes screen by writing the block through `MenuKit::enterScreen`, as the game does. Only added to after this piece.
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "ui/menu/kit/menu_kit.h"

namespace kamata::ui::menu {

enum class MenuResultKind : std::uint8_t {
  Stay,         // the machine goes on
  RaceStart,    // a typed race choice: the fields are filled when the race choice is built (placeholder)
  Exit,         // an edge out of the menus to the flow; `code` says which (the ending's, ...)
  Unported,     // a screen or a prelude that no one has ported yet was reached; nothing was drawn. `code` is the group, `payload[0]` the screen, `payload[1]` the prelude word, `payload[2]` the sub (a VS state's index)
};

// The `code` of an `Exit` that leaves the menus for the flow (the dispatcher's screens; the race-side screens' codes are their own, `pause_game::kResume` and the results' answers): the one list the host and the screens share.
enum MenuExit : std::uint32_t {
  kMenuExitBack = 0,         // the title
  kMenuExitEnding = 1,       // the ending (the handler word 0x60003)
  kMenuExitMusicPlayer = 2,  // the options' music player (the handler word 0x20000, the demo handler's preview mode): `payload[0]` is the time of day (0 to 2)
};

// The words of `MenuResult::payload` of the `RaceStart` result a mode runner returns on the tick its state word reaches the game's Now Loading (and on every later tick it is asked to step, which the flow does not do).
// `code` is 5 (the runners' group).
namespace race_start {
inline constexpr std::size_t kCourse = 0;       // 0x1DBFCF8: the course's index (the course letter is 'A' + it)
inline constexpr std::size_t kTimeOfDay = 1;    // 0x1DBFCFC: 0 day, 1 evening, 2 night
inline constexpr std::size_t kClass = 2;        // 0x1DBFCEC = the record's class `0x1E2D14A` (the game's "GP level")
inline constexpr std::size_t kRound = 3;        // the record's round `0x1E2D14E` (the game's "gp_no" is set by the loader from it)
inline constexpr std::size_t kLaps = 4;         // 0x1DBFD0C: the class's lap count, from the table at 0x305518
inline constexpr std::size_t kReverse = 5;      // 0x1DBFCF0: 1 when the class is 3 (the course is run backwards)
inline constexpr std::size_t kCar = 6;          // the record's selected car (`selected_car`), chosen by the car select
inline constexpr std::size_t kNumber = 7;       // 0x1E2D1E3, the record's `team_number` (slot offset 0x83), which state 6 copies into 0x1DBFDBC (the hub's +0xDC) for the race's set-up: the player's car number
// K8 U6 (additive): what the other runners add. The Grand Prix leaves both at 0.
inline constexpr std::size_t kMode = 8;      // 0x1DBFCE0: the mode (0 Grand Prix, 1 Duel, 2 Time Attack ... the runner's row)
inline constexpr std::size_t kVariant = 9;   // the mode's variant: the record's mode half `0x1E2D14C` (Duel: 2 is the royal; Time Attack: the class)
// Playtest 3 (docs/status/k8/playtest-3-loading.md): the course card's music choice, `0x1DC0040` (the track's index, a signed word: -1 none), which the race's set-up `0x213D58` copies to `0x1DC0B74` (the
// race's `trackChoice`: stream id 6 + it). The Grand Prix's card writes it; a runner without the card leaves 0.
inline constexpr std::size_t kTrack = 10;
}  // namespace race_start

struct MenuResult {
  MenuResultKind kind = MenuResultKind::Stay;
  std::uint32_t code = 0;
  std::array<std::uint32_t, 11> payload{};   // 11 words: a race start's are `race_start::`: the Grand Prix's eight, the mode and its variant (K8 U6), the course card's music (playtest 3)
};

// One tick of one screen. `row` is the screen's registry row, which names its private pool in `MenuState::screen`.
using ScreenStep = MenuResult (*)(MenuKit& kit, std::size_t row);

// How the game reaches a screen (docs/status/k8/u0d.md): the registry lists every kind, and each kind is found its own way.
enum class ScreenKind : std::uint8_t {
  Dispatcher,   // by the dispatcher's group and screen words: `findScreen`
  VsState,      // a state of the VS menu behind screen 0x0D: `sub` is the state's index in the table `0x32FE28`; the VS entry's step runs it
  SubScreen,    // a page inside a mode runner or a screen: found by name, run by the screen that owns it
  RaceSide,     // the pause menu and the results: stepped by the race's screen in the host, outside the dispatcher
  Ending,       // a handler of the attract list (the ending and the credits): stepped by the flow's edge
};

struct ScreenEntry {
  std::uint8_t group;    // the dispatcher's group word that reaches the screen (255: none)
  std::uint8_t screen;   // the screen word (255: none; 0x0D for a VS state)
  ScreenStep step;
  ScreenKind kind = ScreenKind::Dispatcher;
  const char* name = "";     // Kamata's name for the screen: the folder in `screens/`, the page in `docs/behaviour/menus/`
  std::uint16_t sub = 0;     // a VS state's index
  // The prelude word (`0x1E3080C`, `kit/ext/prelude.h`) the game's own way into the screen leaves it under, for a start in it with no way before it (`--screen`, the browser): `MenuKit::enterScreen` never
  // touches the word, so a screen runs under the one the screen before it set unless it sets its own. 0 for a screen that sets its own or runs with none.
  std::uint8_t entryPrelude = 0;
};

// What a step of a screen that is not ported returns: the machine, the browser and the tests then say so instead of drawing nothing in silence.
inline MenuResult unportedScreen(std::uint32_t group, std::uint32_t screen, std::uint32_t sub, std::uint32_t prelude = 0) {
  MenuResult result;
  result.kind = MenuResultKind::Unported;
  result.code = group;
  result.payload[0] = screen;
  result.payload[1] = prelude;
  result.payload[2] = sub;
  return result;
}

// The registry: one row per screen of the ledger, in a fixed order (the row is the pool's index). Defined in `machine/registry.cpp`.
std::span<const ScreenEntry> screenRegistry();

// The row of a dispatcher screen by (group, screen), or -1.
int findScreen(std::uint32_t group, std::uint32_t screen);

// The row by name, or -1: for the screens that are not reached by the dispatcher.
int findScreenByName(std::string_view name);

// Whether `name` is a handler of the attract list (a `ScreenKind::Ending` row: the ending's set-up and staff roll), not a screen of the dispatcher.
bool isEndingScreen(std::string_view name);

}  // namespace kamata::ui::menu
