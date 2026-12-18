#include "host/prepared_race.h"

#include "load/disc_game.h"

#include "assets/hud/hud_files.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "host/apply_settings.h"
#include "host/default_race.h"
#include "sim/pad_setup.h"
#include "host/demo_race.h"
#include "host/light_facts.h"
#include "render/frontend/rt_shadows.h"
#include "host/race_modes.h"
#include "sim/draw_select_light.h"
#include "sim/draw_select_reflection.h"
#include "host/sound_steps.h"

namespace kamata::host {

namespace {

// The race is the first of the run (the renderer sees a new scene by this count).
constexpr std::uint32_t kFirstSceneCut = 1;
// What the race's HUD takes from the start: its kind and the players' cars (one source for both).
struct RaceHud {
  std::int32_t kind = 0;                                   // the two-player race's, which the game forces (`0x251710`), else the first player's car's (`assets::hudKindOfCar`: each car has its own tachometer, pointer and red zone)
  std::array<HudCar, sim::kPlayerSpecCount> cars{};        // the players' cars as the HUD's records carry them (the second one matters in the two-player race)
};
core::Outcome<RaceHud> raceHud(const RaceStart& start) {
  using Result = core::Outcome<RaceHud>;
  RaceHud hud;
  for (std::size_t p = 0; p < hud.cars.size(); ++p) hud.cars[p] = {start.selection.players[p].carClass, start.selection.players[p].variant};
  if (start.config.mode == core::RaceMode::TwoPlayers) {
    hud.kind = assets::kTwoPlayerHudKind;
    return Result::success(hud);
  }
  const auto kind = assets::hudKindOfCar(hud.cars[0].carClass, hud.cars[0].variant);
  if (!kind.ok()) return Result::failure("the HUD's kind: " + kind.error);
  hud.kind = kind.value;
  return Result::success(hud);
}

}  // namespace

std::string discPath(const RaceOptions& options) {
  if (!options.disc.empty()) return options.disc;
  for (const char* name : {"KAMATA_DISC_FOLDER", "KAMATA_DISC_CHD"}) {   // the extracted folder first: the same bytes, read without decompressing (D1952)
    const char* value = std::getenv(name);
    if (value != nullptr && *value != 0) return value;
  }
  return {};
}

core::Status resolveEnvironment(RaceOptions& options) {
  const auto policy = characterSkinPolicyOf(std::getenv("KAMATA_CHARACTER_SKIN"));
  if (!policy.ok()) return core::failed(policy.error);
  options.characterSkin = policy.value;
  const char* value = std::getenv("KAMATA_DEBUG_CAMERA_CYCLE");
  options.debugCameraCycle = false;
  if (value == nullptr || value[0] == 0 || (value[0] == '0' && value[1] == 0)) return core::done();
  if (value[0] == '1' && value[1] == 0) {
    options.debugCameraCycle = true;
    return core::done();
  }
  return core::failed(std::string("KAMATA_DEBUG_CAMERA_CYCLE=") + value + " is neither 1 nor 0");
}

core::Status checkDebugOptions(const RaceOptions& options) {
  if (options.record.empty() || options.padsReproduceRace()) return core::done();   // (the recordings' plan reads the same rule)
  if (options.debugCameraCycle) return core::failed("KAMATA_DEBUG_CAMERA_CYCLE=1 and --record: a race recorded with the camera cycle would not reproduce without it (the camera's mode reaches the state hash through the cars' particle permission); unset the variable or leave out --record");
  return core::failed("--autodrive and --record: the autopilot's driving is not in the pad samples a recording holds, so the recorded race would not reproduce without it; leave out one of them");
}

namespace {

// The designed race the options name (`--mode`, `--reverse`, `--time-of-day`, `--laps`; parsing checked them against the mode): none when they name nothing, so that the default race is what it always was.
std::optional<RaceStart> designedStartOf(const RaceOptions& options) {
  if (!options.mode && !options.reverse && !options.timeOfDay && !options.laps) return std::nullopt;
  const RaceModeEntry& entry = raceModes()[options.mode.value_or(0)];
  return raceStartOfMode(entry, options.reverse, options.timeOfDay.value_or(0), options.laps.value_or(defaultRaceStart().config.lapThreshold));
}

// Whose race is prepared. Both are heard (the demo since K8 A2: its sound assets are loaded and its `RaceSound` made, as the player's are); only the player's race starts its generator where the sound's load left it
// (`libraryRandomAtStart`): the demo's is the flow's, carried in at its first tick (`DemoFlowScreen`). The music player's preview is a demo with no car sound (`RaceLoadParts::carSound`).
enum class RaceKind : std::uint8_t { Player, Demo, Preview };

// The runtime material table (render/frontend/material_table.h) of the course the race's selection names: the labels are keyed by the course's place in the release's list, which the disc says.
core::Outcome<render::MaterialTable> materialTableOf(const std::string& disc, const load::RaceSelection& selection, const render::Scene& scene, const assets::RenderAssets& assets) {
  using Result = core::Outcome<render::MaterialTable>;
  auto game = load::DiscGame::open(disc);
  if (!game.ok()) return Result::failure(game.error);
  const auto course = assets::courseIndexOf(game.value->release(), selection.group, selection.courseSub);
  if (!course.ok()) return Result::failure("the material table's course: " + course.error);
  return Result::success(render::buildMaterialTable(scene, assets, course.value));
}

// A source made ready: the load of the race its start names, the scene and frame builder over it, and the session set up. `withFlow` loads the screens' data with it.
// `progress` is told the part done: the load to 0.96, the scene and the session the rest (the scene is 0.16 s of 4.3 on the owner's PC).
// `teamName`: the career's team name the lap and gain signs show (issue #29: the game draws the record's `name_long` at 0x1E2D160); empty: the executable's default the HUD's art read.
core::Outcome<PreparedRace> prepareFrom(RaceSource source, const RaceOptions& options, const std::string& disc, const core::Clock& clock, std::optional<FlowData>* screens, std::optional<FlowMusicParts>* music, RaceKind kind,
                                        const LoadProgress& progress = {}, const std::string& teamName = {}) {
  using Result = core::Outcome<PreparedRace>;
  constexpr float kAfterLoad = 0.96f;
  PreparedRace race;
  const bool player = kind == RaceKind::Player;
  race.source = player ? source.withCameraCycle(options.debugCameraCycle).withExtraChaseCamera(options.extraChaseCamera) : std::move(source);   // (the attract's demo race has no player's button; a replay file's race takes no cycle and keeps its own extra chase camera)
  const auto hud = raceHud(race.source.start());
  if (!hud.ok()) return Result::failure(hud.error);
  auto loaded = loadRace(disc, race.source.start(), hud.value.kind, options.threads, clock, {.flow = screens != nullptr, .soundAssets = true, .carSound = kind != RaceKind::Preview, .progress = progressPart(progress, 0.0f, kAfterLoad)});
  if (!loaded.ok()) return Result::failure(loaded.error);
  if (player && options.autodrive) loaded.value.data->testing.autodrive = true;   // --autodrive (ours): the game's autopilot drives the player's car, as the oracle's own autodrive does in the tests
  race.load = loaded.value.times;
  // The options' volume steps the race starts with are the start block's (the menus' at a choice, a replay file's, else the defaults): the words the race's sound reads in place.
  if (const core::Status applied = applySoundSteps(loaded.value.data->sound.rampLevels, race.source.start().soundSteps); !applied.ok()) return Result::failure(applied.error);
  if (screens != nullptr) {
    if (!loaded.value.flow) return Result::failure("the flow's load has no data of the screens");
    *screens = std::move(loaded.value.flow);
    if (music != nullptr) *music = std::move(loaded.value.flowMusic);
  }

  render::Settings settings;
  settings.renderWidth = options.width;
  settings.renderHeight = options.height;
  settings.temporal = options.temporal;
  carryGraphicsChoices(options, settings);
  const core::Nanoseconds sceneBegin = clock.now();
  loaded.value.hudArt.signTexts.rival = hudTeamName(loaded.value.hudArt, teamName);
  auto frames = FrameBuilder::make(loaded.value.assets, std::move(loaded.value.hudArt), settings, render::MipRule::Lifted);
  if (!frames.ok()) return Result::failure(frames.error);
  race.frames = std::move(frames.value);
  const bool rtLighting = render::rtOptionsOf(settings).rtLighting;   // (R-2: with RT lighting off nothing of the sun at load is read or copied)
  sim::ReflectionData courseReflection;
  sim::LightData courseLight;
  if (rtLighting) {
    courseReflection = loaded.value.view.draw.reflection;
    courseLight = loaded.value.view.draw.light;
  }
  // (the session takes the view's data below; RT lighting's sun at load needs the light where the player's car starts)
  race.sceneTime = clock.now() - sceneBegin;
  if (rtLighting || options.rtDebugMaterials) {   // (the assets are moved on below: the table is made here, once; RT lighting (L2b) takes its classes, the class factors of the course's albedo using the compiled-in labels too)
    auto table = materialTableOf(disc, race.source.start().selection, race.frames->scene(), loaded.value.assets);
    if (!table.ok()) return Result::failure(table.error);
    if (rtLighting) {
      std::vector<render::MaterialClass> classes;
      classes.reserve(table.value.textures.size());
      for (const render::TextureClass& t : table.value.textures) classes.push_back(t.classId);
      race.frames->setTextureClasses(std::move(classes));
    }
    if (options.rtDebugMaterials) race.materials = std::move(table.value);
  }

  const auto appearance = carAppearance(loaded.value.entries);
  if (!appearance.ok()) return Result::failure(appearance.error);
  const RaceStart& start = race.source.start();
  sim::RaceConfig config = start.config;
  config.libraryRandom = libraryRandomAtStart(start, race.source.fromReplay(), player, loaded.value.data->sound);
  const SessionSetup setup{config, start.seed, race.source.setups(), appearance.value, kFirstSceneCut, hud.value.kind, hud.value.cars, options.view, race.source.cameraCycle(), start.extraChaseCamera};
  auto session = RaceSession::start(setup, std::move(loaded.value.data), std::move(loaded.value.view));
  if (!session.ok()) return Result::failure(session.error);
  race.session = std::move(session.value);
  if (rtLighting && courseLight.nodeCount != 0) {   // RT lighting (L2a): the sun is derived at load from the course's light, by the per-frame rule: the light where the player's car starts, or, where that zone has none (a tunnel's lights have no direction),
                                      // the first node on from there that has one (the first frame outside a tunnel, on the way the race goes). Read only when RT lighting is on.
    const sim::SimState& state = race.session->state();
    // The reference car: the first player's; the demo has no player (`playerList[0]` is 0), its first car of the race's list stands in (the sun and the tunnels are the course's, not a car's).
    const std::int32_t ref = state.race.playerList[0] != 0 ? static_cast<std::int32_t>(state.race.playerList[0]) : static_cast<std::int32_t>(state.race.allCars[0]);
    if (ref > 0 && static_cast<std::size_t>(ref) <= state.cars.size()) {
      const sim::Car& car = state.cars[static_cast<std::size_t>(ref) - 1];
      std::optional<view::LightFacts> chosen;
      const sim::CourseView road(race.session->data().course);
      // The game's tunnels by node, by its one rule: the car's environment there is the tunnel's strips (`kTunnelEnvironmentMode`, its reflection table's mode 1). The sun does not reach a tunnel, the bake warms its walls and
      // the probes light a car there. A node's place is in the draw's world (16 times the simulation's).
      const auto tunnelNodesOf = [&] {
        std::vector<render::RtTunnelNode> nodes(courseLight.nodeCount);
        for (std::uint32_t node = 0; node < courseLight.nodeCount; ++node) {
          sim::Car probe = car;
          probe.node = static_cast<decltype(probe.node)>(node);
          probe.carFraction = 0.0f;
          const core::Vec4 point = road.start(static_cast<std::int32_t>(node));
          nodes[node] = {{point.x * sim::kPositionScale, point.y * sim::kPositionScale, point.z * sim::kPositionScale},
                         sim::carReflection(courseReflection, state.race, road, probe).mode == render::kTunnelEnvironmentMode};
        }
        return nodes;
      };
      std::vector<render::RtTunnelNode> tunnelNodes = tunnelNodesOf();
      for (std::uint32_t step = 0; step < courseLight.nodeCount; ++step) {
        const std::uint32_t node = (static_cast<std::uint32_t>(car.node) + step) % courseLight.nodeCount;
        const sim::CarLight at = sim::carLight(courseLight, node, car.acrossOverWidth, car.carFraction);
        const view::LightFacts facts = lightFactsOf(at.directions, at.colours);
        if (!chosen) chosen = facts;   // (the start's, if no node has a sun)
        core::Vec4 sun;
        if (!tunnelNodes[node].tunnel && render::chooseRtSunOfLight(facts, sun)) {
          chosen = facts;
          break;
        }
      }
      if (chosen) race.frames->setStartLight(*chosen);
      race.frames->setTunnelNodes(std::move(tunnelNodes));
    }
  }
  race.sound = std::make_unique<RaceSound>(std::move(loaded.value.sound));
  if (progress) progress(1.0f);
  return Result::success(std::move(race));
}

}  // namespace

core::Outcome<PreparedRace> prepareDemoRace(const RaceOptions& options, const std::string& disc, const core::Clock& clock, const DemoPlan& plan, const LoadProgress& progress,
                                            const core::LiveSoundSteps& steps) {
  if (disc.empty()) return core::Outcome<PreparedRace>::failure("no disc: give --disc <CHD or folder> or set KAMATA_DISC_CHD or KAMATA_DISC_FOLDER");
  RaceStart start = demoRaceStart(plan);
  start.soundSteps = steps;   // the game's volume bytes are global: the demo plays at the player's
  return prepareFrom(RaceSource::designed(start, demoPadSetups()), options, disc, clock, nullptr, nullptr, isPreview(plan) ? RaceKind::Preview : RaceKind::Demo, progress);
}

sim::PadSetups playerPadSetups(Vibration vibration, const core::LivePadSetups* live) {
  if (live == nullptr) return defaultPadSetups(vibration);
  // The menus' controller pages edited the game's own set-up: the pads play with it. The vibration is the run's switch, not the set-up's (ours: the menus' set-up starts with the switch off and the keyboard's pad
  // cannot reach the vibration page, D2011).
  sim::PadSetups setups = *sim::padSetupsFromRecords(*live);
  for (sim::PadSetup& setup : setups) setup.vibrationOff = vibration == Vibration::On ? 0 : 1;
  return setups;
}

std::string hudTeamName(const assets::HudArt& art, const std::string& teamName) { return teamName.empty() ? art.signTexts.rival : teamName; }

core::Outcome<PreparedRace> prepareRaceOf(const RaceStart& start, Vibration vibration, const RaceOptions& options, const std::string& disc, const core::Clock& clock, const core::LivePadSetups* live,
                                          const std::string& teamName) {
  if (disc.empty()) return core::Outcome<PreparedRace>::failure("no disc: give --disc <CHD or folder> or set KAMATA_DISC_CHD or KAMATA_DISC_FOLDER");
  return prepareFrom(RaceSource::designed(start, playerPadSetups(vibration, live)), options, disc, clock, nullptr, nullptr, RaceKind::Player, {}, teamName);
}

core::Outcome<PreparedRace> prepareDesignedRace(const RaceStart& start, const RaceOptions& options, const std::string& disc, const core::Clock& clock) {
  using Result = core::Outcome<PreparedRace>;
  if (disc.empty()) return Result::failure("no disc: give --disc <CHD or folder> or set KAMATA_DISC_CHD or KAMATA_DISC_FOLDER");
  auto source = RaceSource::open("", options.vibration(), start);   // the designed length (`kDefaultRaceTicks`) and idle pads, as `--race` runs
  if (!source.ok()) return Result::failure(source.error);
  return prepareFrom(std::move(source.value), options, disc, clock, nullptr, nullptr, RaceKind::Player);
}

core::Outcome<PreparedRace> prepareRace(const RaceOptions& options, const std::string& disc, const core::Clock& clock, const LoadProgress& progress) {
  using Result = core::Outcome<PreparedRace>;
  if (disc.empty()) return Result::failure("no disc: give --disc <CHD or folder> or set KAMATA_DISC_CHD or KAMATA_DISC_FOLDER");
  auto source = RaceSource::open(options.replay, options.vibration(), designedStartOf(options));
  if (!source.ok()) return Result::failure(source.error);
  return prepareFrom(source.value.withViewPresses(options.viewPressTicks), options, disc, clock, nullptr, nullptr, RaceKind::Player, progress);   // `--race-press view@T`: the view button pressed in the run's own pads
}

core::Outcome<FlowRun> prepareFlowRun(const RaceOptions& options, const std::string& disc, const core::Clock& clock, const LoadProgress& progress) {
  using Result = core::Outcome<FlowRun>;
  if (disc.empty()) return Result::failure("no disc: give --disc <CHD or folder> or set KAMATA_DISC_CHD or KAMATA_DISC_FOLDER");
  auto source = RaceSource::open(options.replay, options.vibration());   // the default race's start (a flow has no replay): its words, not its load
  if (!source.ok()) return Result::failure(source.error);
  const RaceStart& start = source.value.start();
  const auto hud = raceHud(start);
  if (!hud.ok()) return Result::failure(hud.error);
  auto screens = loadFlowScreens(disc, start, hud.value.kind, clock, /*music=*/true);
  if (!screens.ok()) return Result::failure(screens.error);
  if (progress) progress(1.0f);
  DemoPlanner planner(screens.value.flow.demoRamps, screens.value.flow.demoCars, screens.value.flow.previewCars);   // the first demo is the selector's first pick
  const DemoPlan firstPlan = planner.next();
  FlowRun run{source.value.libraryRandom(), std::move(screens.value.hudArt), screens.value.time, firstPlan, std::optional<DemoPlanner>(planner), std::move(screens.value.flow), nullptr, nullptr};
  if (screens.value.music) {
    run.music = std::make_unique<FlowMusic>(std::move(screens.value.music->assets), screens.value.music->levels);
    run.cinematicMusic = std::make_unique<CinematicMusic>(*run.music);
  }
  return Result::success(std::move(run));
}

std::string describeLoad(const PreparedRace& race, unsigned threads) {
  const auto seconds = [](core::Nanoseconds ns) { return static_cast<double>(ns) / 1e9; };
  const LoadTimes& t = race.load;
  char text[320];
  std::snprintf(text, sizeof text, "load: open %.3f s, race data %.3f s, view data %.3f s, render assets %.3f s (%u threads), HUD art %.3f s, sound tables %.3f s, sound assets %.3f s, scene %.3f s; whole load %.3f s",
                seconds(t.open), seconds(t.raceData), seconds(t.viewData), seconds(t.renderAssets), threads, seconds(t.hudArt), seconds(t.soundTables), seconds(t.sound), seconds(race.sceneTime),
                seconds(t.total + race.sceneTime));
  // What the scene's texture crop did (docs/status/k8/memory.md P1).
  return std::string(text) + "\nscene: " + race.frames->textureCrops().summary();
}

}  // namespace kamata::host
