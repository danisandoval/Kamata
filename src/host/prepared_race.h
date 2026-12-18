#pragma once
// A race made ready to run, the same for the headless run and the windowed one (K3 plan 3.9): the source of its inputs, the load from the disc, the scene and the frame builder
// over it, and the session set up from the data. Reads the replay file and the disc, so the failures a user meets before any tick (no disc, no replay, a replay that does not
// read, a load that fails) come from here, each naming its cause.
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "core/clock.h"
#include "core/live_pad_setups.h"
#include "core/live_sound_steps.h"
#include "core/outcome.h"
#include "host/cinematic_music.h"
#include "host/demo_plan.h"
#include "host/flow_music.h"
#include "host/frame_builder.h"
#include "host/options.h"
#include "host/race_load.h"
#include "host/race_session.h"
#include "host/race_sound.h"
#include "host/race_source.h"
#include "render/frontend/material_table.h"

namespace kamata::host {

struct PreparedRace {
  RaceSource source;
  LoadTimes load;
  core::Nanoseconds sceneTime = 0;   // `render::prepareScene`, after the load
  std::unique_ptr<FrameBuilder> frames;
  std::unique_ptr<RaceSession> session;
  std::optional<render::MaterialTable> materials;   // `--rt-debug materials` only (RT M4): the runtime material table of the scene, made while the assets are still in hand
  std::unique_ptr<RaceSound> sound;   // the race's sound (made and hashed whether or not a device plays it), the demo's too (K8 A2)
};

// What the flow's run holds: the data of the screens before the race and the demo selector's first plan. **No player's race and no demo race** (docs/status/k8/memory.md P2, P3): the game loads neither at boot
// (flow.md 2.4): its menus' choice loads a race behind the wait (`PlayerStage`), the default race too, and the title before the demo's turn loads the demo (`DemoStage`, `AttractScenes`); the flow takes from the
// default race only its start word of the C library's state and its HUD art.
struct FlowRun {
  std::uint32_t libraryRandom = 0;      // the C library's state at the default race's start: the flow's first screens go on from it
  assets::HudArt hudArt;                // the default race's HUD art: the player's recorder's first sheets
  core::Nanoseconds screensTime = 0;    // the load of the screens' data and that art
  DemoPlan firstPlan;                   // the first demo's plan: the first of `planner`
  std::optional<DemoPlanner> planner;   // the selector's, one pick on
  FlowData screens;
  std::unique_ptr<FlowMusic> music;                // the screens' music (the cinematic's stream), made when the load had the sound assets; null otherwise
  std::unique_ptr<CinematicMusic> cinematicMusic;   // the cinematic's stream events as cues of `music`
};

// The disc the options name, else the environment's (KAMATA_DISC_FOLDER, then KAMATA_DISC_CHD: the extracted folder holds the same bytes and is read without decompressing, D1952); empty when there is none.
std::string discPath(const RaceOptions& options);

// The environment's variables of the options, read once, where the disc's are: KAMATA_DEBUG_CAMERA_CYCLE sets `options.debugCameraCycle` (1 on; unset or 0 off) and KAMATA_CHARACTER_SKIN sets `options.characterSkin` (`auto` or `cpu`, unset is `auto`). Any other value of either is refused, and the status names the
// variable and the value. The entry point calls it once after the arguments are
// parsed; the tests set the fields directly.
core::Status resolveEnvironment(RaceOptions& options);

// Refuses the options that must not meet: the camera cycle and `--autodrive` with `--record` (a recorded race would not reproduce without the cycle or the autopilot).
core::Status checkDebugOptions(const RaceOptions& options);

// The demo race of the attract that `plan` names (`demoRaceStart`), loaded and set up like a race of its own: its source, its scene and frame builder, its session.
core::Outcome<PreparedRace> prepareDemoRace(const RaceOptions& options, const std::string& disc, const core::Clock& clock, const DemoPlan& plan, const LoadProgress& progress = {},
                                            const core::LiveSoundSteps& steps = core::kDefaultSoundSteps);   // (`steps`: the demo plays at the options' volumes the menus left)

// The flow's run (`options.flow`): the screens' data; `progress` is told when it is done (race_load.h).
core::Outcome<FlowRun> prepareFlowRun(const RaceOptions& options, const std::string& disc, const core::Clock& clock, const LoadProgress& progress = {});

// The race `start` names, for the player: the designed pad setups with the vibration `vibration` says, loaded and set up like any race of the player's (the picker's choice, a restart). With `live` (K8 U4d: the pads' set-up
// the menus' controller pages left, 0xB8 bytes in the game's layout) the pads play with that set-up except for the vibration switch, which is the run's (`vibration`: ours, the set-up's own switch is not honoured until the host can reach the vibration page, D2011).
// `teamName` (issue #29): the career's team name the lap and gain signs show (`hudTeamName`); empty: the executable's.
core::Outcome<PreparedRace> prepareRaceOf(const RaceStart& start, Vibration vibration, const RaceOptions& options, const std::string& disc, const core::Clock& clock, const core::LivePadSetups* live = nullptr,
                                          const std::string& teamName = {});

// The name the lap and gain signs of a race with the HUD art `art` show for the career's team name `teamName`: it, or the executable's default the art holds (0x32E6F8) when it is empty.
std::string hudTeamName(const assets::HudArt& art, const std::string& teamName);
// (The options' volume steps the race plays at are `start.soundSteps`: the menus' choice sets them, the default race has the executable's own, 13.)

// The pads' set-ups of a player's race: the designed ones, or the live set-up's (`prepareRaceOf`). The player's stage compares them to tell whether the race in place is the race a choice names.
sim::PadSetups playerPadSetups(Vibration vibration, const core::LivePadSetups* live);

// The race `start` names run as `--race` runs the designed race (its length, idle pads, `options.vibration()`): a choice of the game's menus on the deterministic run (K8 H1).
core::Outcome<PreparedRace> prepareDesignedRace(const RaceStart& start, const RaceOptions& options, const std::string& disc, const core::Clock& clock);

// Opens the source, loads the race from `disc` on `options.threads` threads, prepares the scene and builds frames of `options.width` x `options.height`, and sets the race up.
core::Outcome<PreparedRace> prepareRace(const RaceOptions& options, const std::string& disc, const core::Clock& clock, const LoadProgress& progress = {});

// The load's times on one line: the whole load is what the K3 gate (at most 4.0 s) counts; then, on a second line, what the scene's texture crop did (`render::TextureCropStats`,
// docs/status/k8/memory.md P1).
std::string describeLoad(const PreparedRace& race, unsigned threads);

}  // namespace kamata::host
