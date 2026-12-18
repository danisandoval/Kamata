#pragma once
// The player's races one after the other (race-flow-host.md 3; register D1045): the stage owns the race in place (`RaceStage`: its session, frame builder, sound, recording and rumble) and loads the next on another thread through
// `RaceSwap` (as `DemoStage` does for the demos). The menus' race choice and the pause menu's retire begin a load (`load`, `reload`); the "Now Loading" wait polls it and `finish` swaps it in. The race prepared at the start is in place
// first, and a choice equal to it (the default race) needs no load while it has not run. Restart is always a fresh load of the same start words: never a reset in place, so its replay equals a fresh run's. Every race's sound
// writes to the ring the run owns (`AudioRing`, null: none), and each race that ran is recorded when it ends (`ended`): `f.krpl`, `f.2.krpl`... and `last_race.krpl` (`race_recordings.h`; what was written is `report()`, the
// stage prints nothing). A fresh race whose HUD pictures differ (another course's map, another car's kind: the Grand Prix's next round) has them swapped in with its scene by the GPU side (`SceneGpu::commit`;
// until playtest 2 A, 2026-11-21, such a race was refused and the run ended).
//
// **One race scene on the GPU at a time** (docs/status/k8/memory.md P6; the game's race loader `0x217678` overwrites the race before it): at the wait's first tick (`poll`), when a load was started, the race in
// place's scene is retired from the GPU before the new one is staged (the wait draws no 3D, and nothing draws the race in place again: it is replaced at `finish`, or, when the load failed, left for the
// menus or the title, which do not draw it, and never kept in place for a later choice).
#include <array>
#include <cassert>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "core/clock.h"
#include "core/status.h"
#include "host/apply_settings.h"
#include "host/audio_ring.h"
#include "host/music_word.h"
#include "host/options.h"
#include "host/player_races.h"
#include "host/race_recordings.h"
#include "host/race_swap.h"
#include "host/rumble.h"
#include "host/scene_gpu.h"

namespace kamata::host {

class PlayerStage final : public PlayerRaces {
 public:
  // `first` is the race in place (made over a prepared race, no tick run), or null: no race until the first wait's `finish` (the window's flow, docs/status/k8/memory.md P2: the game loads no race before its
  // menus choose one; `stage` must not be asked for before). `rumble` is the controller's motors (null: none) and `ring` the run's sound ring (null: no device); both outlive the stage, as do `gpu` and `clock`.
  // `options` and `disc` are what each load is made with; `vibration` says whether a race's pad setup has the vibration on. `music` is the game's music word (music_word.h), one for the whole run, made at the composition root
  // and shared with the pause: `load` puts the loaded race's track in it, `reload` starts the race over from it; the race in place's track is put in it here.
  PlayerStage(std::unique_ptr<RaceStage> first, MusicWord& music, const RaceOptions& options, std::string disc, Vibration vibration, RumbleSink* rumble, AudioRing* ring, RaceRecordings recordings, const core::Clock& clock,
              SceneGpu& gpu, bool holdLateLoad);

  RaceStage& stage() override {
    assert(current_ != nullptr && "no race in place yet: the first wait's finish puts one");
    return *current_;
  }
  bool hasRace() const { return current_ != nullptr; }
  void usePadSetups(const core::LivePadSetups& setups) override { pads_ = setups; }
  void useSoundSteps(const core::LiveSoundSteps& steps) override { sounds_ = steps; }
  void useTeamName(const std::string& name) override { teamName_ = name; }
  // The settings menu's extra chase camera (ours): the races loaded from now on start with it (a restart is a load too); the race in place keeps its start's.
  void useExtraChaseCamera(bool on) { options_.extraChaseCamera = on; }
  // The settings menu's graphics choices (texture filtering, ray tracing, lighting): the races loaded from now on are prepared with them (`carryGraphicsChoices` reads `options_` at each load).
  void useGraphicsChoice(GraphicsChoice which, bool on) { kamata::host::useGraphicsChoice(options_, which, on); }
  void load(const RaceStart& start) override;
  core::Status reload() override;
  bool poll() override;
  core::Status finish() override;
  void ended(flow::ScreenExit exit) override;

  // The end of the run (the window closed, or the run's last tick): the race in place is closed (the controller stops vibrating) and, if it ran and has not been written, recorded.
  void close();

  // What the recordings did so far: the files written, the explicit file's error, the last-race file's warnings. The caller reports it.
  const RecordingReport& report() const { return report_; }
  unsigned recordedRaces() const { return recorded_; }

 private:
  void launch(const RaceStart& start);
  RaceStart withSounds(RaceStart start) const {   // the race starts with the volumes the menus left, as it plays with their pads
    start.soundSteps = sounds_;
    return start;
  }
  std::unique_ptr<RaceStage> makeStage(PreparedRace race) const;
  void write();   // the race in place's recording, once

  std::unique_ptr<RaceStage> current_;
  SceneGpu& gpu_;
  MusicWord& music_;
  bool launched_ = false;          // a load was started for the wait in progress
  bool inPlaceRetired_ = false;    // the race in place's scene is off the GPU (P6): it is never kept in place again, only replaced
  RaceOptions options_;
  std::string disc_;
  Vibration vibration_;
  std::optional<core::LivePadSetups> pads_;   // the pads' set-up the menus left (`usePadSetups`); none: the designed one
  core::LiveSoundSteps sounds_ = core::kDefaultSoundSteps;   // the options' volume settings the menus left (`useSoundSteps`): the races loaded from now on start with them (`RaceStart::soundSteps`)
  std::string teamName_;   // the career's team name the menus left (`useTeamName`): the races loaded from now on show it on their lap and gain signs; empty: the executable's
  std::string launchedTeamName_;   // the name the load in flight was prepared with
  std::string inPlaceTeamName_;    // the name the race in place was prepared with (the first race of a run: none); a load keeps the race in place only for the same name
  RumbleSink* rumble_;
  AudioRing* ring_;
  RaceRecordings recordings_;
  const core::Clock& clock_;
  RaceSwap swap_;
  std::uint32_t raceNumber_ = 1;   // the number of the race in place, counting from 1 (`recordingPathOf`)
  bool written_ = false;           // the race in place's recording has been written
  unsigned recorded_ = 0;
  RecordingReport report_;
};

}  // namespace kamata::host
