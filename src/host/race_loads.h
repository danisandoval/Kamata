#pragma once
// The load of the player's next race, as the menus' race choice, the pause's retire and the "Now Loading" wait see it (race-flow-host.md 3; register D1045): begun by the menus' choice or the retire, polled and finished by the wait. An
// interface of its own so that the screens that begin or wait for a load know nothing of the race that is loaded. The implementation is `host::PlayerStage`.
#include <string>

#include "core/live_pad_setups.h"
#include "core/live_sound_steps.h"
#include "core/status.h"

namespace kamata::host {

struct RaceStart;

class RaceLoads {
 public:
  virtual ~RaceLoads() = default;
  // K8 U4d: the two pads' live set-up (the 0xB8 bytes of `0x1DBFAF0`) as the menus' controller pages left it, told before the menus' choice begins its load: the races loaded from now on (a retire's too) play with it. A
  // load that ignores it (the tools' single race) leaves the races on the designed set-up.
  virtual void usePadSetups(const core::LivePadSetups& setups) { (void)setups; }
  // The options' volume settings (the bytes at 0x334380: the menus' sound page and the pause's write them, the race's sound reads them in place), told before a load begins, the menus' choice or a retire: the races loaded from now
  // on play with them. A load that ignores them plays the executable's own (13).
  virtual void useSoundSteps(const core::LiveSoundSteps& steps) { (void)steps; }
  // The career's team name (the record's `name_long`, the buffer 0x1E2D160 the lap and gain signs draw: issue #29), told before a load begins: the races loaded from now on show it. A load that ignores it, or an
  // empty name, shows the executable's default (0x32E6F8).
  virtual void useTeamName(const std::string& name) { (void)name; }
  // Starts loading the race `start` names, to be swapped in by `finish`. Nothing to load when the race in place is that one and has not run (the first race of a run, which was prepared at the start).
  virtual void load(const RaceStart& start) = 0;
  // Starts loading a fresh race of the same start as the one in place, with the game's music word as its track (music_word.h; the pause menu's retire: never a reset in place). Fails, saying why, when this run cannot load another race (the one race of a tool or a test).
  virtual core::Status reload() = 0;
  // Called on every tick of the wait, on the thread that draws: moves the load on and says whether it is loaded far enough for `finish` (the CPU side: the simulation never waits on the GPU).
  virtual bool poll() = 0;
  // The wait ends: the loaded race is in place (waits for its load if it is not done). Fails, saying why, when the load or its scene failed: the race before it is then still in place.
  virtual core::Status finish() = 0;
};

}  // namespace kamata::host
