#pragma once
// The player's races with what the run does at two moments of each race's load (the memory audit of 2026-12-10): the game's race loader `0x217678` loads a race over the menus' data, so what the menus hold
// for their 3D scenes goes at the first tick of a race's wait, as the race in place already does (`PlayerStage::poll`, P6; change A); and a race draws none of the screens' pictures, so those go when the race
// begins (change C). Everything else is the wrapped races'.
#include <functional>
#include <string>

#include "core/status.h"
#include "host/player_races.h"

namespace kamata::host {

struct RaceLoadMoments {
  // Runs on the drawing thread at the first `poll` after each `load` or `reload` (once a wait). Its failure can only be the device's (a wait for the GPU that finds it lost): `finish` returns it, marked as the
  // wait's ("the race's wait: ..."), after the load's own failure; the device's loss ends the run either way.
  std::function<core::Status()> waitBegins;
  // Runs on the drawing thread when `finish` has put the loaded race in place (not after a failed load). It may throw rhi::Error for a device failure, as the swap in `finish` may.
  std::function<void()> raceBegins;
};

class RaceLoadHooks final : public PlayerRaces {
 public:
  RaceLoadHooks(PlayerRaces& races, RaceLoadMoments moments);

  RaceStage& stage() override { return races_.stage(); }
  void ended(flow::ScreenExit exit) override { races_.ended(exit); }
  void usePadSetups(const core::LivePadSetups& setups) override { races_.usePadSetups(setups); }
  void useSoundSteps(const core::LiveSoundSteps& steps) override { races_.useSoundSteps(steps); }
  void useTeamName(const std::string& name) override { races_.useTeamName(name); }
  void load(const RaceStart& start) override;
  core::Status reload() override;
  bool poll() override;
  core::Status finish() override;

 private:
  PlayerRaces& races_;
  RaceLoadMoments moments_;
  bool waitBegun_ = true;   // true: no wait whose first tick is still to come
  std::string failure_;     // what `waitBegins` returned, until `finish`
};

}  // namespace kamata::host
