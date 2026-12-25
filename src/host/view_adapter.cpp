#include "host/view_adapter.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>
#include <tuple>
#include <variant>

#include "core/angle.h"
#include "core/atan.h"
#include "core/race_mode.h"
#include "core/rotation.h"
#include "host/course_reach.h"
#include "host/light_facts.h"
#include "render/frontend/frame_views.h"
#include "sim/animated_props.h"
#include "sim/car_build.h"
#include "sim/car_cull.h"
#include "sim/car_draw_frame.h"
#include "sim/draw_select_fog.h"
#include "sim/cars_by_ref.h"
#include "sim/hud_driver.h"
#include "sim/intro_fade.h"
#include "sim/lamp_table.h"
#include "sim/light_trails.h"
#include "sim/race_run.h"
#include "sim/particle_pool.h"
#include "sim/race_flow_stage.h"
#include "sim/race_mode_rules.h"
#include "sim/shadow_frame.h"
#include "sim/spark_burst_log.h"
#include "sim/start_countdown_clock.h"
#include "sim/wheel.h"
#include "sim/wheel_aim.h"

static_assert(kamata::view::kMaxCars == kamata::sim::kMaxRaceCars && kamata::view::kWheelsPerCar == kamata::sim::kWheelCount);
static_assert(kamata::view::kHudLapRows == kamata::sim::kHudMaxLapRows);
// The animated props' choice ranges are written in the simulation and in the view (view_facts.h); the view's are asserted against the scene's and the assets' in render/frontend/scene_animation.cpp.
static_assert(kamata::sim::kAnimatedSmallFrames == kamata::view::kPropSmallFrames && kamata::sim::kAnimatedBigPictures == kamata::view::kPropBigPictures);
static_assert(static_cast<std::size_t>(kamata::view::kMaxSceneryObjects) == kamata::sim::kSceneryPool && static_cast<std::size_t>(kamata::view::kMaxSceneryLamps) == kamata::sim::kSceneryLampsMax);
static_assert(kamata::view::kMaxSceneryParts >= kamata::sim::mostSceneryParts() && kamata::view::kSceneryTypeCount == kamata::sim::kSceneryTypeCount);

namespace kamata::host {

namespace {

float distanceSquared(const core::Vec4& a, const core::Vec4& b) {
  const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
  return dx * dx + dy * dy + dz * dz;
}

// The wheel as the picture sees it. The simulation keeps the angle wrapped once each tick; the step is the wrapped difference from the last tick's
// angle (under the precondition that the step of one tick is below half a turn: the stage folds it about a per-class unit, and `view_adapter_disc_test` reads that every unit is at most pi; `docs/behaviour/view.md` 8). The first two
// wheels are the front pair, the ones the steering angle is stored into.
view::WheelFacts wheelFacts(const sim::Wheel& wheel, const core::Vec4& anchor, float spinBefore, bool started, const sim::WheelAim& aim) {
  view::WheelFacts out;
  out.anchor = anchor;   // the vector the draw adds, in the car's mesh frame (`sim::carDrawFrame`, view.md 1)
  out.spin = wheel.spinAngle;
  out.spinStep = started ? core::angleDifference(wheel.spinAngle, spinBefore) : 0.0f;
  out.yaw = aim.yaw;
  out.camber = aim.camber;
  return out;
}

// The game draws a field of 224 lines through a projection whose y scale is `projectionYScale` and whose focal length is the camera's: the picture's half height is
// 112 lines, so the vertical field of view is 2 atan(112 / (yScale * focal)) (ours, assumed from the projection's matrix, `0x220A90`: a point at depth z is
// drawn `focal * yScale * y / z` lines from the centre; 49.1 degrees at the stock 530 and 0.46). The horizontal one is the game's too: its x scale is 1.0 (the word `0x1DE0CB4`, set by
// `0x220988` and written by nothing else) over 640 columns, so 2 atan(320 / (xScale * focal)); the render frontend widens it for a wider window (docs/behaviour/render-frontend.md 1).
constexpr float kHalfFieldLines = 112.0f;
constexpr float kHalfFieldColumns = 320.0f;
constexpr float kProjectionXScale = 1.0f;   // a code-set constant (written by `0x220988`, never rewritten: no data-section word to read, unlike the y scale in `CameraScales`)

// The game's table of the arctangent (core/atan_table.h): indices 0 to 16383.

// The camera as the picture sees it. The game's world-to-view matrix is a rotation (the rows of the world's axes in the view) and the eye's negated, carried through it; the
// camera-to-world pose is its transpose (a rotation's inverse: no trigonometry, and exact against the state) with the eye in row 3, in the course's units. The game's y runs down,
// the screen's too, and its view looks along +z (docs/behaviour/view.md 1).
view::CameraFacts cameraFacts(const sim::CameraState& camera, const CameraScales& scales, float halfLines = kHalfFieldLines) {
  view::CameraFacts out;
  out.mode = static_cast<std::uint8_t>(camera.mode);
  out.cut = camera.cut;
  if (!camera.posed) {   // no camera step has run over this state: no pose yet, which is an identity pose with no field of view and no planes, never a degenerate one (`view::isPosed` says so)
    out.pose = core::identity();
    return out;
  }
  const core::Mat4& v = camera.worldToView;
  out.pose.row[0] = {v.row[0].x, v.row[1].x, v.row[2].x, 0.0f};
  out.pose.row[1] = {v.row[0].y, v.row[1].y, v.row[2].y, 0.0f};
  out.pose.row[2] = {v.row[0].z, v.row[1].z, v.row[2].z, 0.0f};
  out.pose.row[3] = {camera.eye.x, camera.eye.y, camera.eye.z, 1.0f};   // the eye's units are the cars' and the course's (view.md 1): no division
  out.verticalFieldOfView = 2.0f * core::arctangent(halfLines / (scales.projectionYScale * camera.focal));
  out.horizontalFieldOfView = 2.0f * core::arctangent(kHalfFieldColumns / (kProjectionXScale * camera.focal));
  out.nearDistance = camera.nearDistance;
  out.farDistance = camera.farDistance;
  return out;
}

// The course blocks the selection chose, nearest first: the first `nearCount` are drawn with the near program (detail 0), the rest with the far one (detail 1), as the original's
// course draw loops them (0x21D438; docs/behaviour/draw-select.md 2). The selection's own count is at most 256, below the contract's room.
view::CourseFacts courseFacts(const sim::VisibleBlocks& blocks) {
  static_assert(sim::kMaxVisibleBlocks <= view::kMaxDrawnBlocks);
  view::CourseFacts out;
  out.blockCount = static_cast<std::uint16_t>(blocks.count);
  for (std::uint32_t i = 0; i < blocks.count; ++i) out.blocks[i] = {blocks.blocks[i], static_cast<std::uint8_t>(i < blocks.nearCount ? 0 : 1)};
  return out;
}

// The same with the player's longer draw distance (`sim::reachedBlocks`): the blocks of the neighbouring sections come after the game's, so after its far group; the renderer ignores the near and far variant.
view::CourseFacts reachedCourseFacts(const ReachedBlocks& blocks) {
  static_assert(kMaxReachedBlocks == view::kMaxDrawnBlocks);
  view::CourseFacts out;
  out.blockCount = static_cast<std::uint16_t>(blocks.count);
  for (std::uint32_t i = 0; i < blocks.count; ++i) out.blocks[i] = {blocks.blocks[i], static_cast<std::uint8_t>(i < blocks.nearCount ? 0 : 1)};
  return out;
}

// The reflection map's facts as the contract holds them: the same integers and angle as the selection's (`sim::carReflection`).
// The course's table holds the mode 3 as well (D1104; 0x226460 reads the strip picture's register from the word table at 0x2F5230 by the mode: 3 is the T4HL picture with the palette 0x2399, the sky and the
// rest as for 2: `slti mode, 2` is the only test above 1). The contract's `Sky` is another thing (the cinematic's scenery map), so mode 3 is carried as `OpenThird`: the open road's map with the third strip picture
// (docs/formats/ENV_MAP.md 2). The loader refuses a mode above 3 (`sim::kMaxReflectionMode`); one that reaches here anyway is refused, not cast.
core::Outcome<view::ReflectionFacts> reflectionFacts(const sim::CarReflection& reflection) {
  using Result = core::Outcome<view::ReflectionFacts>;
  static_assert(sim::kMaxReflectionMode == 3, "the switch below names every mode up to sim::kMaxReflectionMode");
  view::ReflectionMode mode = view::ReflectionMode::None;
  switch (reflection.mode) {
    case 0: mode = view::ReflectionMode::None; break;
    case 1: mode = view::ReflectionMode::Tunnel; break;
    case 2: mode = view::ReflectionMode::Open; break;
    case 3: mode = view::ReflectionMode::OpenThird; break;
    default: return Result::failure("a car's reflection mode " + std::to_string(reflection.mode) + " is not one of the table's (0 to " + std::to_string(sim::kMaxReflectionMode) + ")");
  }
  return Result::success({.fade = reflection.fade, .angle = reflection.angle, .vOffset = reflection.heading, .uOffset = reflection.uOffset, .mode = mode, .decal = reflection.decal});
}

// A car's light trails: the ring's matrices (the picture's own record) and the levels and flags the update's state holds for the car's status slot, as the draw left them (render-trails.md 1.3).
view::TrailFacts trailFactsOf(const sim::LightTrails& trails, const sim::SimState& state, std::size_t car, std::size_t slot, std::size_t viewBank = 0) {
  static_assert(view::kTrailEntries == sim::kTrailEntries && view::kTrailChannels == static_cast<int>(sim::kTrailChannels));
  view::TrailFacts out{};
  const sim::TrailLevels& bank = state.facts.trailLevels[viewBank][slot];   // the view's own bank: the second view of the two-player race has bank 1
  const sim::TrailRing& ring = trails.rings[slot];
  for (std::size_t e = 0; e < ring.entries.size(); ++e) {
    out.localToView[e] = ring.entries[e].localToView;
    for (std::size_t c = 0; c < sim::kTrailChannels; ++c) out.level[e][c] = bank.levels[c][e];
  }
  for (std::size_t c = 0; c < sim::kTrailChannels; ++c) out.finished[c] = bank.finished[c];
  out.newest = trails.cars[car].newest;
  out.written = ring.written;
  out.drawn = trails.cars[car].drawn;
  return out;
}

// The car's colour table as the contract holds it: the game's own bytes.
// The car's lamp glow as the game's gate reads it (0x228D98; docs/behaviour/car-lamp-glow.md 2): the level is the status record's first level (the word 0x228CF0 copies to the table's first colour), the
// class its `index`: one lamp for the class 0x11, two (the second mirrored in x) below it, the disc's alpha over 6 for the class 0x10. No glow for a level of zero or a class the table does not hold.
view::GlowFacts glowFactsOf(const sim::LampGlowData& data, const sim::PlayerStatus& status) {
  constexpr std::int32_t kSingleLampClass = 0x11, kDimmedClass = 0x10;
  view::GlowFacts glow;
  const std::int32_t statusClass = status.index;
  if (status.slotFirst <= 0 || statusClass < 0 || statusClass >= static_cast<std::int32_t>(sim::kLampGlowClasses)) return glow;
  const auto row = static_cast<std::size_t>(statusClass);
  glow.point = data.point[row];
  glow.push = data.push[row];
  glow.level = static_cast<std::uint16_t>(std::min<std::int32_t>(status.slotFirst, 0xFFFF));
  glow.lamps = statusClass < kSingleLampClass ? std::uint8_t{2} : std::uint8_t{1};
  glow.divisor = statusClass == kDimmedClass ? std::uint8_t{6} : std::uint8_t{1};
  return glow;
}

// The fog as the contract holds it: the two distance words as distances and the colour's three integers over 255 (ours, assumed, docs/behaviour/view.md 4; the fourth lane has no use here).
// A selection no step has filled has no fog: its distances are 0, which the renderer reads as off. The ramp's start is the game's own, from the camera's focal length (`sim::fogRampStart`).
view::FogFacts fogFacts(const sim::Fog& fog, float focal) {
  view::FogFacts out;
  out.nearDistance = static_cast<float>(fog.nearWord);
  out.farDistance = static_cast<float>(fog.farWord);
  out.rampStart = sim::fogRampStart(fog, focal);
  out.colour = {static_cast<float>(fog.colour[0]) / 255.0f, static_cast<float>(fog.colour[1]) / 255.0f, static_cast<float>(fog.colour[2]) / 255.0f};
  return out;
}

// The live particles of the pool, in the pool's order (the small ring, then the large: the order `0x209EA0` walks them in), each as the smoke draw reads it. A particle still near its car (phase
// below 3) is in the car's own frame, and the draw turns it by the car's matrix (`+0x3E0`, which is `carMatrix`: the one the ageing turns it by when it leaves), so the fact holds the world
// position. A particle whose owner names no car is not drawn (the ageing refuses such a state). The alpha byte is the one the ageing last wrote (a spawn does not write it).
// The position is a homogeneous point, as the draw passes it on: its w lane drifts above 1 for a body particle (whose velocity has w = 1), the turn by the matrix takes the car's translation w times, and the
// projection divides by the w that comes out. So the point is the turned position over w (the offset from the car shrinks, the car's own translation does not) and the size over w too (the sprite is
// `size / W` and W carries the factor). Observed: the 18 flames of `r4ex1` field 3631, whose w has drifted to 1.067, are drawn at one place by this (docs/behaviour/render-smoke.md 3.4).
view::ParticleFacts particleFacts(const sim::SimState& state) {
  static_assert(view::kMaxParticles == sim::kParticleCount);
  view::ParticleFacts out;
  const auto add = [&](const sim::ParticleRecord& record) {
    if (!(record.remaining > 0.0f)) return;
    core::Vec4 position = record.position;
    if (record.phase < 3) {
      if (record.owner == 0 || sim::poolIndexOfRef(record.owner) >= state.cars.size()) return;
      position = core::transform(state.cars[sim::poolIndexOfRef(record.owner)].carMatrix, position);
    }
    const float w = position.w;
    if (!(w > 0.0f)) return;   // a non-positive w lane has no point to project (an unbuilt car matrix; the ageing never makes one)
    const core::Vec4 world = {position.x / w * sim::kPositionScale, position.y / w * sim::kPositionScale, position.z / w * sim::kPositionScale, 1.0f};   // the draw's world is 16 times the simulation's (`sim::kPositionScale`: the body matrix's translation too)
    out.particles[out.count++] = {.position = world, .size = record.size / w, .colour = record.colour, .alpha = record.alpha, .texture = record.texture};
  };
  for (const sim::ParticleRecord& record : state.particles.small) add(record);
  for (const sim::ParticleRecord& record : state.particles.large) add(record);
  return out;
}

// The bursts of sparks alive, oldest first, each with its age in ticks (the log's clock less the tick it started on, `SparkBurstLog::ageOf`; `sim::stepSparkLog` drops one at the life's end, so the age is below
// it). The origin and the direction are the event's own, in the car's units.
view::SparkFacts sparkFacts(const sim::SparkBurstLog& log) {
  static_assert(view::kMaxSparkBursts == static_cast<int>(sim::kSparkBurstLogSize));
  view::SparkFacts out;
  for (std::uint32_t i = 0; i < log.count; ++i) {
    const sim::SparkBurstLogEntry& entry = log.at(i);
    out.bursts[out.count++] = {.age = log.ageOf(i), .origin = entry.burst.origin, .direction = entry.burst.direction, .libraryRandomBefore = entry.burst.libraryRandomBefore};
  }
  return out;
}

// The map marker of a car, as `0x253568` takes it from the car's record: the position (+0), and the matrix its angles (+0x20) make there, the identity turned about z, then y, then x by the
// angles themselves (`0x2CA7C0`; the draw's `bodyMatrix` turns by their negatives in another order, which is a different matrix).
view::MapMarkerFacts markerOf(const sim::Car& car) {
  core::Mat4 turn = core::rotateRows(core::rotationZ(car.angles.z), core::identity());
  turn = core::rotateRows(core::rotationY(car.angles.y), turn);
  turn = core::rotateRows(core::rotationX(car.angles.x), turn);
  return {.shown = true, .x = car.bodyPosition.x, .z = car.bodyPosition.z, .acrossX = turn.row[0].x, .acrossZ = turn.row[0].z, .depthX = turn.row[2].x, .depthZ = turn.row[2].z};
}

// The yellow marker (hud.md 9.4): the leading computer car. The original's `0x215C48` scans the computer list (hub +0x40, `computerCount` at hub +0xB0; never the player) for the lowest rank below its start
// value 14, the first of equals in list order, and `0x2538F0` marks `computerList[index]`: so a player in the lead keeps the yellow marker on the best computer car behind (playtest 4, docs/status/k8/playtest-4-race.md 2).
// With no computer car ranked below 14 the scan returns -1 and the game reads the word before the list (hub +0x3C, the second player's ref: none in the races that draw this marker): no marker here.
constexpr std::uint32_t kLeaderScanStart = 14;

// The computer list's place `k` as a car of the pool: none past `computerCount` (held to the list's size) or for a ref that names no car of the pool (the adapter draws nothing for it).
const sim::Car* computerCarAt(const sim::SimState& state, std::int32_t k) {
  const std::int32_t count = std::min<std::int32_t>(state.race.computerCount, static_cast<std::int32_t>(std::size(state.race.computerList)));
  if (k < 0 || k >= count) return nullptr;
  const std::uint32_t ref = state.race.computerList[static_cast<std::size_t>(k)];
  if (ref == 0 || sim::poolIndexOfRef(ref) >= state.cars.size()) return nullptr;
  return &state.cars[sim::poolIndexOfRef(ref)];
}

view::MapMarkerFacts leadingComputerMarker(const sim::SimState& state) {
  view::MapMarkerFacts out;
  std::uint32_t lowest = kLeaderScanStart;
  for (std::int32_t k = 0; k < state.race.computerCount; ++k) {
    const sim::Car* car = computerCarAt(state, k);
    if (car != nullptr && car->rank < lowest) {
      lowest = car->rank;
      out = markerOf(*car);
    }
  }
  return out;
}

// The duel's rivals' markers (`0x2538F0` in race mode 1: the computer cars, one for a duel, four for Battle Royal): the computer list's first cars, each as the player's own is.
void foldRivals(view::HudFacts& record, const sim::SimState& state, std::int32_t classWord) {
  record.opponent = 0;
  record.rivals = 0;
  if (sim::raceModeOf(state.race) != core::RaceMode::Duel) return;
  record.opponent = classWord;
  record.rivals = sim::isBattleRoyal(core::RaceMode::Duel, classWord) ? view::kMaxRivals : 1;
  for (std::int32_t k = 0; k < record.rivals; ++k)
    if (const sim::Car* car = computerCarAt(state, k)) record.markers[static_cast<std::size_t>(view::kRivalMarker + k)] = markerOf(*car);
}

// The message line's clock (`0x255E80`, hud.md 9.6): the line is drawn while the car is going the wrong way (the flag the car's countdown stage sets, which is its count being non-zero:
// `0x204170` sets the count and the flag together) and then until the clock, which counts one a tick unless the pads are held, has run to 0xF0 and back to 0. The line is drawn at the
// clock's value before the tick's increment.
constexpr std::int32_t kMessageClockEnd = 0xF0;
void foldMessageClock(view::HudFacts& record, const sim::Race& race, std::size_t player) {
  if (!record.message) return;
  const bool wrongWay = race.countdownSlots[player] != 0;   // (the second player's: [assumed] the same slot of its own car, `0x255E68(car + 0xE1C)`)
  if (!wrongWay && record.messageTimer == 0) return;
  record.messageShown = record.messageTimer;
  if (sim::raceIsPaused(race)) return;
  if (++record.messageTimer == kMessageClockEnd) record.messageTimer = 0;
}

// The player's HUD record after the tick (docs/behaviour/hud.md 2): the record `before` it, with what the tick's calls set. The dynamics, the place and the times are the record's and
// stay until a call sets them again; the banner, the message and the results are what this tick asked for. The best lap is the rules' at all times (slot 0 is no call). Only the
// first player has a HUD here (the driver refuses a second).
view::HudFacts foldHud(view::HudFacts record, const sim::SimState& state, const sim::Events& events, std::size_t player, std::int32_t classWord) {
  record.banner = {};
  record.message = false;
  record.results = -1;
  record.messageShown = -1;
  struct Fold {
    view::HudFacts& record;
    // The calls of the record's own player (the two-player race has a record for each; the others only the first).
    std::size_t player;
    void operator()(const sim::hud_call::Dynamics& call) const {
      if (static_cast<std::size_t>(call.player) != player) return;
      record.revs = call.revs;
      record.shownSpeed = call.speed;
      record.gear = call.gear;
      record.manual = call.manual;
    }
    void operator()(const sim::hud_call::Place& call) const {
      if (static_cast<std::size_t>(call.player) == player) record.place = call.place;
    }
    void operator()(const sim::hud_call::Slot& call) const {
      if (static_cast<std::size_t>(call.player) != player) return;
      if (call.slot == sim::kSlotTotal) record.total = call.milliseconds;
      else if (call.slot == sim::kSlotCountdown) record.countdown = call.milliseconds;
      else if (call.slot >= sim::kSlotFirstRow && call.slot < sim::kSlotFirstRow + view::kHudLapRows) record.lapRows[static_cast<std::size_t>(call.slot - sim::kSlotFirstRow)] = call.milliseconds;
    }
    void operator()(const sim::hud_call::Message& call) const {
      if (static_cast<std::size_t>(call.player) == player) record.message = true;
    }
    void operator()(const sim::hud_call::Banner& call) const { record.banner = {call.kind, call.value, call.timer}; }
    void operator()(const sim::hud_call::Results& call) const { record.results = call.worldCount; }
    void operator()(const sim::hud_call::Player&) const {}   // the layout's trigger, nothing the record keeps
  };
  for (const sim::HudEvent& call : events.hud) std::visit(Fold{record, player}, call);
  foldMessageClock(record, state.race, player);
  record.startClock = sim::startCountdownClock(state.race);   // the countdown routine's clock (start_countdown_clock.h)
  record.bestLap = state.race.bestLap;
  record.lapRowCount = sim::hudLapRowCount(state.race.lapThreshold);
  record.raceMode = sim::raceModeOf(state.race);
  record.lapThreshold = state.race.lapThreshold;
  // The first player's car: a ref is 0 for none, else the pool index plus one; a list that names no car of the pool (a ref of 0, or one past the pool) is a race with no player car here.
  const std::uint32_t playerRef = state.race.playerList[player];
  const bool hasPlayer = static_cast<std::int32_t>(player) < state.race.playerCount && playerRef != 0 && sim::poolIndexOfRef(playerRef) < state.cars.size();
  const sim::Car* car = hasPlayer ? &state.cars[sim::poolIndexOfRef(playerRef)] : nullptr;
  record.lit = car != nullptr && (car->nodeBits & 2u) != 0;
  record.lap = car != nullptr ? static_cast<std::int32_t>(car->lap) : 0;
  record.markers = {};
  if (car != nullptr) record.markers[view::kPlayerMarker] = markerOf(*car);
  record.markers[view::kLeaderMarker] = leadingComputerMarker(state);
  foldRivals(record, state, classWord);
  record.section = car != nullptr ? static_cast<std::int32_t>(car->standing) : 0;
  for (std::size_t i = 0; i < record.bestSections.size(); ++i) record.bestSections[i] = state.race.bestLapSectionsBefore[i];
  record.player = static_cast<std::int32_t>(player);
  record.timeLimit = state.race.timeLimit;
  return record;   // (the record's car words are the adapter's: set once from the players' cars)
}


// The props' lit state: the start signal's record as the facts carry it, and the hub's reverse word (`reverse`: nonzero when the course runs in reverse), by which the draw picks its records.
// The counter is the signal's: the race steps it, and so does the replay handler (`stepReplayView`, `0x221528` in `0x216620`); a demo does not, and its counter is whatever it was. Harmless: the choice reads it only in the race modes
// with the silence word zero, which are the modes the signal is stepped in, so a demo shows the defaults whatever the counter holds.
view::PropFacts propFacts(const sim::StartSignal& signal, const sim::Race& race) {
  view::PropFacts props;
  props.redFade = signal.redFade;
  props.greenFade = signal.greenFade;
  props.yellowFade = signal.yellowFade;
  props.message = signal.message;
  props.sign = signal.sign;
  props.reverse = race.reverse != 0;
  const sim::AnimatedPropsChoice animated = sim::animatedPropsChoice(race.raceMode, static_cast<std::int32_t>(race.silence), race.trackChoice, signal.counter);   // what the tick's draws read: this tick's own choice (D65, D170; measured, animated_props.h)
  props.smallFrame = animated.smallFrame;
  props.bigPicture = animated.bigPicture;
  return props;
}

// The flyover's fades (sim::introFades) as the view's facts: the alpha is 0 to the game's 0x80, which fits a byte.
view::ScreenFadeFacts screenFadeFacts(const sim::IntroFades& fades) {
  static_assert(view::kMaxScreenFades == std::tuple_size_v<decltype(sim::IntroFades::layers)> && view::kScreenFadeOpaque == sim::kIntroFadeAlphaOne, "the view's fades are the flyover's");
  view::ScreenFadeFacts out;
  for (std::size_t i = 0; i < fades.layers.size(); ++i) {
    out.fades[i].colour = fades.layers[i].colour;
    out.fades[i].alpha = static_cast<std::uint8_t>(fades.layers[i].alpha);
  }
  return out;
}

view::DepthOfFieldFacts depthOfFieldFacts(const sim::DepthOfFieldRecord& record) {
  view::DepthOfFieldFacts out;
  out.roundTrips = static_cast<std::uint8_t>(record.roundTrips);   // 0 to 7: three bits of the record's options
  out.projectionNear = record.projectionNear;
  out.projectionFar = record.projectionFar;
  out.rect = record.rect;
  return out;
}

// A lamp that shows on this field (docs/behaviour/scenery-objects.md 4.2), as the contract holds it.
view::SceneryLampFacts lampFacts(const sim::SceneryLamp& lamp) {
  return {lamp.place, lamp.colour, lamp.facing, static_cast<std::uint16_t>(lamp.levelA), static_cast<std::uint16_t>(lamp.levelB), lamp.sizeMin, lamp.sizeMul};
}

}  // namespace

std::array<view::TableColour, view::kTableTypes> tableColoursOf(const sim::LampTable& table) {
  static_assert(view::kTableTypes == sim::kLampTypes);
  std::array<view::TableColour, view::kTableTypes> out;
  for (std::size_t i = 0; i < out.size(); ++i) out[i] = {table[i].red, table[i].green, table[i].blue, table[i].alpha};
  return out;
}

namespace {

// The two halves of the picture in the two-player race (the original's layouts 2 and 3 of `0x220150`: the rows 0 to 0x6F and 0x70 to 0xDF of the 224).
// Each half is 112 of the 224 rows, so half the one view's half-height: the vertical field of view is made over 56 lines (the focal length and the scales are the game's own, docs/behaviour/view.md 10).
constexpr float kSplitHalfLines = 56.0f;
constexpr view::ViewportFacts kTopHalf{0.0f, 0.0f, 1.0f, 0.5f}, kBottomHalf{0.0f, 0.5f, 1.0f, 0.5f};

// What a view's own camera, draw selection and light trails decide, over the facts of a view that already holds the scene: the camera, the course blocks, the fog, the billboards' weight, each car's level of detail,
// visibility, light, reflection and light trails (bank `bank`), and the scene's light, which is the viewer's. `halfLines` is half the lines the view is drawn over (112 for the whole picture, 56 for a half of the
// two-player race's). The one place the per-view part is filled, for the first view and the second. Fails for a car's reflection mode outside the table's.
core::Status applyViewPart(view::ViewFacts& facts, const sim::SimState& state, const sim::CarDrawFrames& frames, const sim::CameraState& camera, const sim::DrawSelection& selection, const sim::LightTrails& trails, std::size_t bank,
                           float halfLines, const sim::BillboardTint& billboard, const CameraScales& scales, const ViewChoices& choices, const sim::DrawData* draw) {
  facts.camera = cameraFacts(camera, scales, halfLines);
  facts.course = choices.drawDistance != 0 && draw != nullptr ? reachedCourseFacts(reachedBlocks(*draw, selection, choices.drawDistance)) : courseFacts(selection.blocks);
  facts.fog = fogFacts(selection.fog, camera.focal);
  facts.billboard.weight = sim::billboardWeight(billboard, camera.angles.y);
  facts.light = {};
  for (std::size_t i = 0; i < static_cast<std::size_t>(facts.carCount); ++i) {
    view::CarFacts& car = facts.cars[i];
    car.light = {};
    car.reflection = {};
    car.trail = trailFactsOf(trails, state, i, frames[i].player, bank);
    // A car is drawn when the car pass was given it and its cull and level of detail (0x226EB0) kept it; until the camera has a pose the intro's view draws every car (K6's).
    car.visible = !selection.posed || (selection.handedToCarPass[i] && selection.cars[i].drawn);
    car.detail = std::uint8_t{0};   // ours (pt6): every car drawn is drawn at its most detailed level, whatever the game's level for its distance (the cull distance still applies; `DrawSelection` keeps the game's level)
    // D77: a car only the 4:3 window's left or right side hid, for a wider picture (its span in half-widths of the window from its centre, and its level).
    const sim::CarCull& cull = selection.cars[i];
    car.sideHidden = selection.posed && selection.handedToCarPass[i] && !cull.drawn && cull.sideHidden;
    car.spanLeft = car.sideHidden ? sim::windowHalfWidths(cull.frontLeft) : 0.0f;
    car.spanRight = car.sideHidden ? sim::windowHalfWidths(cull.frontRight) : 0.0f;
    if (selection.lit[i]) car.light = lightFactsOf(selection.light[i].directions, selection.light[i].colours);
    if (selection.posed && selection.handedToCarPass[i]) {
      const core::Outcome<view::ReflectionFacts> reflection = reflectionFacts(selection.reflection[i]);
      if (!reflection.ok()) return core::failed("car " + std::to_string(i) + ": " + reflection.error);
      car.reflection = reflection.value;
    }
  }
  // The scene's light is the viewer's (the course is drawn with the light of the car lit last, which is no better a choice).
  if (selection.viewer >= 0 && selection.lit[static_cast<std::size_t>(selection.viewer)]) facts.light = facts.cars[static_cast<std::size_t>(selection.viewer)].light;
  return core::done();
}

// The two-player race's frame: the first view's facts (which hold the scene both views share) become both views, each over its half of the picture with its own part (docs/behaviour/view.md 10).
core::Status makeTwoViews(view::FrameFacts& out, const sim::SimState& state, const sim::ViewRun& run, const sim::BillboardTint& billboard, const CameraScales& scales, const ViewChoices& choices, const sim::DrawData* draw) {
  out.viewCount = 2;
  out.views[1] = out.views[0];
  out.views[0].viewport = kTopHalf;
  out.views[1].index = 1;
  out.views[1].viewport = kBottomHalf;
  out.views[1].listener.follows = false;
  if (const core::Status first = applyViewPart(out.views[0], state, run.carFrames, run.camera, run.selection, run.trails, 0, kSplitHalfLines, billboard, scales, choices, draw); !first.ok()) return first;
  return applyViewPart(out.views[1], state, run.carFrames, run.second.camera, run.second.selection, run.second.trails, 1, kSplitHalfLines, billboard, scales, choices, draw);
}

// The one-player race's rear mirror (`0x220150` layout 1, table `0x2F43D0`; docs/status/k8/playtest-4-race.md 3b): the scissor's columns 200 to 439 and field rows 19 to 48 of the 640 x 224 field (top centre),
// the projection's scales x 0.8 and y 0.368 (`0x332ECC`, `0x332EC8`) with its centre moved onto the window. PARKED (docs/status/k8/rear-mirror.md): the scales are these constants, not read from the executable.
constexpr view::ViewportFacts kMirrorWindow{200.0f / 640.0f, 38.0f / 448.0f, 240.0f / 640.0f, 60.0f / 448.0f};
constexpr float kMirrorHalfColumns = 120.0f, kMirrorHalfLines = 15.0f, kMirrorXScale = 0.8f, kMirrorYScale = 0.368f;
const sim::LightTrails kNoTrails{};   // the mirror's trails: none (bank 1 is not stepped)

// The mirror's frame: the first view's facts as view 0 over the whole picture, and over them view 1 in the mirror's window, with the mirror's camera and selection, shown reversed, no HUD and no listener.
core::Status makeMirrorView(view::FrameFacts& out, const sim::SimState& state, const sim::ViewRun& run, const sim::BillboardTint& billboard, const CameraScales& scales, const ViewChoices& choices, const sim::DrawData* draw) {
  out.viewCount = 2;
  out.views[1] = out.views[0];
  view::ViewFacts& mirror = out.views[1];
  mirror.index = 1;
  mirror.viewport = kMirrorWindow;
  mirror.listener.follows = false;
  mirror.mirrored = true;
  mirror.hud.shown = false;   // the game draws the HUD once, over both views (here: the first view's, under the mirror)
  // PARKED (docs/status/k8/rear-mirror.md): the trails' bank 1 is not stepped, so the mirror's cars have none.
  if (const core::Status part = applyViewPart(mirror, state, run.carFrames, run.second.camera, run.second.selection, kNoTrails, 0, kMirrorHalfLines, billboard, scales, choices, draw); !part.ok()) return part;
  // The window's fields of view, the game's: half its columns and lines over the layout's scales and the focal (the renderer's horizontal-plus already takes the viewport's shape, build_frame.cpp).
  const float focal = run.second.camera.focal;
  mirror.camera.verticalFieldOfView = 2.0f * core::arctangent(kMirrorHalfLines / (kMirrorYScale * focal));
  mirror.camera.horizontalFieldOfView = 2.0f * core::arctangent(kMirrorHalfColumns / (kMirrorXScale * focal));
  return core::done();
}

}  // namespace

ViewAdapter::ViewAdapter(const ViewAdapterSetup& setup)
    : appearance_(setup.appearance), sceneCut_(setup.sceneCut), scales_(setup.scales), billboard_(setup.billboard), glow_(setup.glow), sceneryLamps_(setup.scenery.lamps), beacon_(setup.scenery.beacon), choices_(setup.choices), draw_(setup.draw),
      classWord_(setup.classWord), playerCars_(setup.playerCars), hud_{.kind = setup.hudKind} {
  hud_.carClass = playerCars_[0].carClass;
  hud_.carVariant = playerCars_[0].variant;
}

// The scenery objects alive, in the order the game draws them (by type, then by slot; `0x23A290`), each with its parts' matrices (part `i` is drawn with bone `i`, or with bone 0 when the skeleton has one bone),
// its light and its generation: the slot's counter, which goes up whenever the slot holds a new object or an object whose animation did not step on from the last tick (it started over, or the pool was cleared), so that the
// interpolation never blends two objects or a loop's last pose with its first.
core::Status ViewAdapter::sceneryFacts(const sim::SceneryPool& pool, view::SceneryFacts& out) {
  for (std::size_t slot = 0; slot < sim::kSceneryPool; ++slot) {
    const sim::SceneryObject& object = pool.objects[slot];
    SceneryMemory& before = sceneryBefore_[slot];
    // An object continues when it was posed one frame on, or not posed at all: a paused tick does not run the keyframe step (the pause word 0x1DC0150 stops it, scenery-objects.md 3.3, and the simulation's view step does not run), so the
    // object keeps its frame and is the same object, not a new one the renderer should cut to.
    const bool posedOn = object.posedFrame == before.posedFrame + 1 || object.posedFrame == before.posedFrame;
    // A path that jumps is a cut as well: the course's vehicles in the tunnel play animations whose frames hold a jump of thousands of units (the first race's: frame 150 to 151 of a 370-frame loop, from x -4087 to
    // -6902), and the original, which does not blend, shows the jump in one picture; blended, the vehicle would stand mid-road for the pictures between two ticks.
    const core::Vec4& place = object.bones[0].world.row[3];
    const bool jumped = object.alive && before.alive && kTeleportDistance * kTeleportDistance < distanceSquared(before.place, place);
    const bool continues = object.alive && before.alive && before.event == object.event && before.type == object.type && posedOn && !jumped;
    if (object.alive && !continues) ++before.generation;
    before.alive = object.alive;
    before.place = place;
    before.event = object.event;
    before.type = object.type;
    before.posedFrame = object.posedFrame;
  }
  for (std::int32_t type = 0; type < static_cast<std::int32_t>(sim::kSceneryTypeCount); ++type) {
    for (std::size_t slot = 0; slot < sim::kSceneryPool; ++slot) {
      const sim::SceneryObject& object = pool.objects[slot];
      if (!object.alive || object.type != type) continue;
      const std::uint32_t parts = sim::kSceneryTypes[static_cast<std::size_t>(type)].parts;
      if (parts == 0 || parts > view::kMaxSceneryParts || (object.boneCount != 1 && parts > object.boneCount)) {
        return core::failed("scenery object of type " + std::to_string(type) + " has " + std::to_string(parts) + " parts and " + std::to_string(object.boneCount) + " bones");
      }
      view::SceneryObjectFacts& facts = out.objects[out.count++];
      facts.slot = static_cast<std::uint8_t>(slot);
      facts.type = static_cast<std::uint8_t>(type);
      facts.partCount = static_cast<std::uint8_t>(parts);
      facts.generation = sceneryBefore_[slot].generation;
      if (object.lit) facts.light = lightFactsOf(object.light.directions, object.light.colours);
      for (std::uint32_t part = 0; part < parts; ++part) facts.parts[part] = object.bones[object.boneCount == 1 ? 0 : part].world;
      const sim::SceneryLampSet& set = sceneryLamps_[static_cast<std::size_t>(type)];
      for (std::uint8_t lamp = 0; lamp < set.count; ++lamp) {
        if ((object.shownMask >> lamp) & 1u) facts.lamps[facts.lampCount++] = lampFacts(set.lamps[lamp]);
      }
    }
  }
  out.beacon = {pool.beacon.turned, beacon_.facing, beacon_.colour, pool.beacon.world};
  return core::done();
}

core::Status ViewAdapter::update(const sim::SimState& state, const sim::ViewRun& view, const sim::Events& events, view::FrameFacts& out, bool replayTick) {
  const sim::CameraState& camera = view.camera;
  const sim::DrawSelection& selection = view.selection;
  if (view.carFrames.serial == shownFrames_) return core::failed("the cars' draw frames are those of the tick before (serial " + std::to_string(shownFrames_) + "): the view side did not make them for this tick");
  shownFrames_ = view.carFrames.serial;
  if (!sim::raceCountFits(state.race)) return core::failed("the race's car count does not fit the pool of cars");
  out.viewCount = 1;
  out.views[1] = {};
  out.views[0] = {};
  view::ViewFacts& facts = out.views[0];   // filled in place (a frame is some 187 KB: it is never copied on the stack)
  facts.sceneCut = sceneCut_;
  facts.listener.follows = true;   // the one view of a one-player race is the one the listener follows (view 0; the viewport is the whole picture, the default)
  facts.raceTicks = static_cast<std::uint32_t>(state.race.raceClock);
  facts.props = propFacts(view.signal, state.race);
  facts.carCount = static_cast<std::uint8_t>(state.race.carCount);
  for (std::size_t i = 0; i < static_cast<std::size_t>(facts.carCount); ++i) {
    const sim::Car& car = state.cars[i];
    const sim::CarDrawFrame& frame = view.carFrames[i];
    const std::uint32_t player = frame.player;   // the car word +0x4B0: the status record 0x228CF0 copies the lamps' colours from
    if (player >= state.status.size()) return core::failed("car " + std::to_string(i) + " names a status record (" + std::to_string(player) + ") outside the table");
    CarMemory& before = before_[i];
    view::CarFacts& carFacts = facts.cars[i];
    // The draw's frame (the body's matrix and each wheel's vector), made once a tick by the view side (`sim::carDrawFrames`; the lockstep against the original's draw record is `wheel_lockstep`).
    carFacts.pose = frame.pose;
    for (std::size_t w = 0; w < carFacts.wheels.size(); ++w) {
      const sim::WheelAim& aim = frame.aims[w];
      carFacts.wheels[w] = wheelFacts(car.wheels[w], frame.wheelAnchors[w], before.spin[w], started_, aim);
      before.spin[w] = car.wheels[w].spinAngle;
    }
    carFacts.tableColours = tableColoursOf(sim::lampTable(state.status[player]));
    carFacts.extra = {state.status[player].slotAmount, car.wheels[0].steeringAngleWrapped};   // what `0x227298` turns the extra pieces by: the status record's `+0x24` and the car's `+0x514`
    const sim::ShadowFrame& shadow = frame.shadow;   // `0x201540`'s `+4`, `+0x50`
    carFacts.shadow = {true, shadow.roll, shadow.pitch, shadow.drop, shadow.endDrop};
    carFacts.glow = glowFactsOf(glow_, state.status[player]);
    carFacts.model = appearance_[i].model;
    if (started_ && kTeleportDistance * kTeleportDistance < distanceSquared(before.position, car.bodyPosition)) ++before.cut;
    before.position = car.bodyPosition;
    carFacts.cut = before.cut;
  }
  // the first view's own part (the second's is made with `makeTwoViews`)
  if (const core::Status part = applyViewPart(facts, state, view.carFrames, camera, selection, view.trails, 0, kHalfFieldLines, billboard_, scales_, choices_, draw_); !part.ok()) return part;
  hud_ = foldHud(hud_, state, events, 0, classWord_);
  facts.hud = hud_;
  // The flyover before the countdown has no HUD, and neither the demo's wrapper nor the replay handler `0x216620` calls the HUD's driver `0x218060` (its one caller is the race handler `0x212748`;
  // playtest 2 B): the record keeps folding, only its picture is off.
  facts.hud.shown = !replayTick && !sim::inFlyover(state.race) && sim::raceModeOf(state.race) != core::RaceMode::Demo;
  facts.depthOfField = depthOfFieldFacts(camera.depthOfField);
  // (the flyover runs one clock step a tick, so the tick's last is its only one)
  if (!events.intro.empty()) facts.screenFade = screenFadeFacts(sim::introFades(events.intro.back(), state.intro.skip));   // the flyover's ticks only: the clock's step is in the events
  else facts.screenFade = screenFadeFacts(view.handlerFade);   // the demo wrapper's or the replay handler's own fade (none in a race: the record is empty)
  facts.particles = particleFacts(state);
  facts.sparks = sparkFacts(view.sparks);
  if (const core::Status scenery = sceneryFacts(view.scenery, facts.scenery); !scenery.ok()) return scenery;
  started_ = true;
  if (sim::hasSecondView(state)) {
    // The second player's HUD record (the two-player race's HUD driver calls the second player's slots too): it rides the second view, as the first player's rides the first.
    if (!secondHudStarted_) {
      secondHud_ = hud_;   // the records start alike (the same kind; everything else is overwritten by the driver's calls)
      secondHud_.carClass = playerCars_[1].carClass;   // the second player's own car, not the first's
      secondHud_.carVariant = playerCars_[1].variant;
      secondHud_.countdown = 0;   // the second record's slot 2 is the loader's 0, nothing writes the -1 the first player's set-up does (the oracle's record of k6-two, every tick: hud.md 10); no mode-6 row shows it
      secondHudStarted_ = true;
    }
    secondHud_ = foldHud(secondHud_, state, events, 1, classWord_);
    if (const core::Status views = makeTwoViews(out, state, view, billboard_, scales_, choices_, draw_); !views.ok()) return views;
    out.views[1].hud = secondHud_;
    out.views[1].hud.shown = out.views[0].hud.shown;
  } else if (!replayTick && sim::hasMirrorView(state, view)) {
    if (const core::Status mirror = makeMirrorView(out, state, view, billboard_, scales_, choices_, draw_); !mirror.ok()) return mirror;
  }
  return core::done();
}

std::size_t splitViewRects(core::RaceMode mode, std::uint32_t width, std::uint32_t height, std::array<render::PictureRect, view::kMaxViews>& out) {
  if (mode != core::RaceMode::TwoPlayers) return 0;   // the one-player race is one view (the rear mirror, ours and off, is another view that is made at its first frame)
  out[0] = render::pixelRectOf(kTopHalf, width, height);
  out[1] = render::pixelRectOf(kBottomHalf, width, height);
  return 2;
}

}  // namespace kamata::host
