// The host's input layer without a disc (src/host/controller_sample.h, default_race.h, rumble.h, sim/pad_setup.h; docs/behaviour/pads.md 4.6, host-race.md 4a): the controls as the game's pad
// sample, decoded by the game's own head (`sim::stepPad`) over the game's own setup record; the motors' levels the pad record asks for; and the setup record's two directions.
#include <cstdint>
#include <cstdio>

#include "check.h"
#include "host/control_script.h"
#include "host/controller_sample.h"
#include "host/default_race.h"
#include "host/gamepad_mapping.h"
#include "host/menu_pad_driver.h"
#include "host/pad_press_latch.h"
#include "host/rumble.h"
#include "sim/pad_controls.h"
#include "sim/pad_data.h"
#include "sim/pad_driver.h"
#include "sim/pad_setup.h"

int g_failures = 0;

using namespace kamata;

namespace {

// Tables with the same ranges for every row: the dead zone 0 and the full scale 100. The real rows are on the disc; what is tested is which input each control reaches.
struct StubTables {
  sim::AxisRange steering(std::uint32_t) const { return {0, 100}; }
  sim::AxisRange pressure(std::uint32_t) const { return {0, 100}; }
  std::int32_t wheelLower(std::uint32_t) const { return -100; }
  std::int32_t wheelUpper(std::uint32_t) const { return 100; }
};

// The pad driver's own path from a sample to the record, then the head's reading of it with the game's setup (the first press of every button: `pressedButtons` is the sample's buttons).
sim::PadControls decoded(const host::ControlState& controls) {
  sim::Pad record{};
  sim::presentPad(record, host::controllerSamples(controls)[0]);
  sim::PadDevice pad{};
  pad.connection = record.connection;
  pad.kind = record.kind;
  pad.scheme = record.scheme;
  pad.now = {record.buttons, record.analog, record.wheel};
  pad.pressed = {record.pressedButtons, record.analog, record.wheel};
  return sim::stepPad(pad, host::defaultPadSetups()[0], StubTables{}, false, 0).controls;
}

std::uint32_t steering(const sim::PadControls& controls) { return controls.word & 0xFFu; }

host::ControlState keys() { return {}; }
host::ControlState gamepad() {
  host::ControlState controls;
  controls.gamepad = true;
  return controls;
}

void aKeyboardIsADigitalPad() {
  const sim::PadSamples idle = host::controllerSamples(keys());
  CHECK(idle[0].present && idle[0].type == 0 && idle[0].buttons == 0 && !idle[1].present);
  CHECK(host::idlePadSamples()[0].buttons == 0 && host::idlePadSamples()[0].type == 0);
  const sim::PadControls none = decoded(keys());
  CHECK(sim::throttleLevel(none.word) == 0 && sim::brakeLevel(none.word) == 0 && steering(none) == 0);

  host::ControlState gas = keys(), stop = keys();
  gas.up = true;
  gas.throttle = 0xFF;
  stop.down = true;
  stop.brake = 0xFF;
  CHECK(sim::throttleLevel(decoded(gas).word) == sim::kMaxLevel && sim::brakeLevel(decoded(gas).word) == 0);
  CHECK(sim::brakeLevel(decoded(stop).word) == sim::kMaxLevel && sim::throttleLevel(decoded(stop).word) == 0);

  host::ControlState left = keys(), right = keys(), both = keys();
  left.left = both.left = true;
  right.right = both.right = true;
  CHECK(steering(decoded(left)) == 0x81 && steering(decoded(right)) == 0x7F && steering(decoded(both)) == 0);   // full left and right of the digital pad; both cancel

  host::ControlState gearUp = keys(), gearDown = keys(), view = keys(), back = keys();
  gearUp.r1 = gearDown.l1 = view.triangle = back.lookBack = true;
  CHECK((decoded(gearUp).word & 0x4000u) != 0 && (decoded(gearUp).word & 0x8000u) == 0);   // R1 shifts up, L1 down (the setup's first and second button)
  CHECK((decoded(gearDown).word & 0x8000u) != 0 && (decoded(gearDown).word & 0x4000u) == 0);
  CHECK(decoded(view).extras[0] != 0 && (host::controllerSamples(view)[0].buttons & 0x10) != 0);   // the view button is the pad's Triangle, the setup's view (input 11): the view byte the camera's 0x200E28 reads (playtest-2.md 3)
  CHECK(decoded(back).extras[1] == 0x7F && decoded(back).extras[0] == 0);
}

// Playtest 4, 3: the gamepad is the game's DualShock layout (gamepad_mapping.h; the setup's inputs 7 and 8): either trigger (L2, R2) held past a quarter of its travel is the look back, decoded by the game's
// head as the look-back byte, and is no pedal; Cross and Square (south, west) are the pedals; Circle (east) does nothing and Triangle (north) is the menus' cancel. Before, the triggers were the pedals and a DualShock player's R2 only accelerated.
void theTriggersAreTheGamesLookBack() {
  host::GamepadReading pad;
  pad.rightTrigger = 32767;
  host::ControlState r2;
  host::applyFirstGamepad(pad, host::PadLayout::Game, r2);
  CHECK(r2.gamepad && r2.lookBack && r2.throttle == 0 && r2.brake == 0);
  CHECK(decoded(r2).extras[1] == 0x7F && sim::throttleLevel(decoded(r2).word) == 0);
  pad = {};
  pad.leftTrigger = 0x2000;   // a quarter of the travel
  host::ControlState l2;
  host::applyFirstGamepad(pad, host::PadLayout::Game, l2);
  CHECK(l2.lookBack && l2.brake == 0 && sim::brakeLevel(decoded(l2).word) == 0);
  pad.leftTrigger = 0x1F00;   // under a quarter: nothing
  host::ControlState light;
  host::applyFirstGamepad(pad, host::PadLayout::Game, light);
  CHECK(!light.lookBack);
  pad = {};
  pad.south = true;
  host::ControlState cross;
  host::applyFirstGamepad(pad, host::PadLayout::Game, cross);
  CHECK(cross.throttle == 0xFF && !cross.lookBack && sim::throttleLevel(decoded(cross).word) == sim::kMaxLevel);
  pad = {};
  pad.west = true;
  host::ControlState square;
  host::applyFirstGamepad(pad, host::PadLayout::Game, square);
  CHECK(square.brake == 0xFF && square.square && sim::brakeLevel(decoded(square).word) == sim::kMaxLevel);
  // The menus' cancel is Triangle, the game's (0x20FA88: pressed & 0x10), as is the race's view; Circle is not the cancel in the game's layout (playtest 6: Circle went back and Triangle did not).
  pad = {};
  pad.east = true;
  host::ControlState circle;
  host::applyFirstGamepad(pad, host::PadLayout::Game, circle);
  CHECK(!circle.lookBack && !circle.back && !circle.confirm && !circle.triangle);
  pad = {};
  pad.north = true;
  host::ControlState triangle;
  host::applyFirstGamepad(pad, host::PadLayout::Game, triangle);
  CHECK(triangle.back && triangle.triangle && !triangle.lookBack);
  CHECK((host::menuSampleOf(triangle).buttons & host::kMenuTriangle) != 0 && (host::menuSampleOf(circle).buttons & host::kMenuTriangle) == 0);
  // Circle is the game's 0x20 in the menus' pad (the music player's exit; no other screen reads it), not the cancel; the script names it `circle`.
  CHECK(circle.circle && host::menuSampleOf(circle).buttons == host::kMenuCircle && (host::menuSampleOf(triangle).buttons & host::kMenuCircle) == 0);
  CHECK(host::scriptedButtonOf("circle") == host::ScriptedButton::Circle);
  const host::ScriptedPress exitPress{host::ScriptedButton::Circle, 10};
  CHECK(host::scriptedControls(std::span(&exitPress, 1), 10).circle && !host::scriptedControls(std::span(&exitPress, 1), 10).back);
  // The second player's gamepad: the same rule on the digital pad.
  pad = {};
  pad.rightTrigger = 32767;
  host::SecondPad second;
  host::applySecondGamepad(pad, host::PadLayout::Game, second);
  CHECK(second.lookBack && !second.accelerate && !second.brake);
  pad = {};
  pad.south = true;
  pad.west = true;
  host::SecondPad pedals;
  host::applySecondGamepad(pad, host::PadLayout::Game, pedals);
  CHECK(pedals.accelerate && pedals.brake && !pedals.lookBack);
}

// The analog layout (kamata.ini `pad_layout = analog`, `--pad-layout analog`; ours): the triggers' travel is the throttle (R2) and the brake (L2) as pressures, decoded by the game's head through its pressure row,
// and does not look back; Circle looks back; Cross and Square still drive. The second pad takes a trigger past a quarter as its pedal.
void theAnalogLayoutPutsThePedalsOnTheTriggers() {
  host::GamepadReading pad;
  pad.rightTrigger = 32767;
  host::ControlState r2;
  host::applyFirstGamepad(pad, host::PadLayout::Analog, r2);
  CHECK(r2.throttle == 0xFF && r2.brake == 0 && !r2.lookBack && sim::throttleLevel(decoded(r2).word) == sim::kMaxLevel && decoded(r2).extras[1] == 0);
  pad = {};
  pad.leftTrigger = 0x4000;   // half its travel: half the pressure
  host::ControlState l2;
  host::applyFirstGamepad(pad, host::PadLayout::Analog, l2);
  CHECK(l2.brake == 0x80 && l2.throttle == 0 && !l2.lookBack && sim::brakeLevel(decoded(l2).word) > 0 && sim::brakeLevel(decoded(l2).word) < sim::kMaxLevel);
  pad = {};
  pad.east = true;
  host::ControlState circle;
  host::applyFirstGamepad(pad, host::PadLayout::Analog, circle);
  CHECK(circle.lookBack && decoded(circle).extras[1] == 0x7F);
  pad = {};
  pad.south = true;
  host::ControlState cross;
  host::applyFirstGamepad(pad, host::PadLayout::Analog, cross);
  CHECK(cross.throttle == 0xFF && !cross.lookBack);
  pad = {};
  pad.rightTrigger = 32767;
  pad.leftTrigger = 32767;
  host::SecondPad second;
  host::applySecondGamepad(pad, host::PadLayout::Analog, second);
  CHECK(second.accelerate && second.brake && !second.lookBack);
}

void aGamepadIsThePressureSensitiveAnalogPad() {
  host::ControlState controls = gamepad();
  controls.stickX = 0x10;
  controls.stickY = 0xF0;
  controls.throttle = 0x77;
  controls.brake = 0x33;
  controls.r1 = true;
  const sim::PadSample pad = host::controllerSamples(controls)[0];
  CHECK(pad.present && pad.type == 2);
  CHECK(pad.analog[2] == 0x10 && pad.analog[3] == 0xF0 && pad.analog[0] == 0x80 && pad.analog[1] == 0x80);   // the left stick's bytes, the right stick at rest
  CHECK(pad.analog[10] == 0x77 && pad.analog[11] == 0x33 && pad.analog[13] == 0xFF && pad.analog[12] == 0);   // Cross and Square pressures, R1's, L1's
  CHECK((pad.buttons & 0x40) != 0 && (pad.buttons & 0x80) != 0 && (pad.buttons & 0x8) != 0);                  // the buttons are down with their pressure
  CHECK(host::controllerSamples(gamepad())[0].analog[10] == 0 && (host::controllerSamples(gamepad())[0].buttons & 0x40) == 0);
}

void theGameDecodesTheSticksAndPressuresOfItsOwnScheme() {
  host::ControlState stick = gamepad();
  CHECK(steering(decoded(stick)) == 0);                  // at rest
  stick.stickX = 0x00;
  CHECK(steering(decoded(stick)) == 0x81);               // full left
  stick.stickX = 0xFF;
  CHECK(steering(decoded(stick)) == 0x7F);               // full right
  stick.stickX = 0x90;
  CHECK(steering(decoded(stick)) == 0);                  // inside the game's own dead zone (0x20 of 0x7F)

  host::ControlState gas = gamepad(), half = gamepad(), brake = gamepad();
  gas.throttle = 0xFF;
  half.throttle = 0x40;
  brake.brake = 0xFF;
  const std::uint32_t full = sim::throttleLevel(decoded(gas).word), partial = sim::throttleLevel(decoded(half).word);
  CHECK(full == sim::kMaxLevel && partial > 0 && partial < full);   // a pressure is a level, not an on-off button
  CHECK(sim::brakeLevel(decoded(brake).word) == sim::kMaxLevel && sim::throttleLevel(decoded(brake).word) == 0);
  CHECK(decoded(gas).throttleSignal && *decoded(gas).throttleSignal > 0);   // scheme 2 keeps the pedal's scaled value as a signal

  host::ControlState key = gamepad();   // a key beside the gamepad is the pad's d-pad: its pressure steers
  key.left = true;
  host::ControlState other = gamepad();
  other.right = true;
  CHECK(steering(decoded(key)) != 0 && steering(decoded(key)) != steering(decoded(other)));
}

void theVibrationSwitchIsTheSetupsAndTheMotorsAreTheRecords() {
  CHECK(host::defaultPadSetups()[0].vibrationOff == 1 && host::defaultPadSetups(host::Vibration::Off)[1].vibrationOff == 1 && host::defaultPadSetups(host::Vibration::On)[0].vibrationOff == 0);
  const sim::PadSetup setup = host::defaultPadSetups(host::Vibration::On)[0];
  CHECK(setup.schemes[2][0] == 17 && setup.schemes[2][1] == 34 && setup.schemes[2][2] == 35 && setup.steeringMode == 1 && setup.throttleRow == 1 && setup.centre == 0x80);

  // A pattern whose first step asks for the small motor and a large one, run by the game's own envelope over each kind of pad.
  sim::PadData data;
  data.vibration[0] = {{1, 100, 10}, {0, 0, -1}};
  const auto motors = [&](const host::ControlState& controls, bool vibrationOff) {
    sim::Pad pad{};
    sim::presentPad(pad, host::controllerSamples(controls)[0]);
    pad.channelMode = 1;
    sim::stepPadEnvelope(pad, data, vibrationOff);
    return host::rumbleOf(pad);
  };
  CHECK(motors(gamepad(), false) == (host::RumbleLevels{1, 100}));   // an analog pad with the vibration on: the small level and the peak
  CHECK(motors(keys(), false) == host::RumbleLevels{});              // a keyboard is a digital pad: the envelope holds nothing, the controller is never asked
  CHECK(motors(gamepad(), true) == host::RumbleLevels{});            // the player turned the vibration off
}

void theSetupRecordGoesToTheFileAndBack() {
  const sim::PadSetups setups = host::defaultPadSetups(host::Vibration::On);
  const std::vector<std::uint8_t> block = sim::padSetupsToRecords(setups);
  CHECK(block.size() == sim::kPadSetupBytes * 2);
  const auto back = sim::padSetupsFromRecords(block);   // the simulation's own reader of the record
  CHECK(back.has_value());
  if (!back) return;
  for (std::size_t player = 0; player < back->size(); ++player) {
    const sim::PadSetup &a = setups[player], &b = (*back)[player];
    CHECK(a.schemes == b.schemes && a.vibrationOff == b.vibrationOff && a.steeringMode == b.steeringMode && a.throttleRow == b.throttleRow && a.brakeRow == b.brakeRow);
    CHECK(a.centre == b.centre && a.steerLower == b.steerLower && a.steerUpper == b.steerUpper && a.throttleLower == b.throttleLower && a.throttleUpper == b.throttleUpper);
    CHECK(a.brakeLower == b.brakeLower && a.brakeUpper == b.brakeUpper && a.wheelUpperRow == b.wheelUpperRow && a.wheelLowerRow == b.wheelLowerRow);
  }
  CHECK(sim::padSetupsToRecords(*back) == block);
}

// The second player's port is empty unless the race is the two-player race (K6 H1a); there it is a digital pad with the second keys.
void theSecondPadIsOnlyInTheTwoPlayerRace() {
  host::ControlState controls = keys();
  controls.second.up = true;
  controls.second.accelerate = true;
  controls.second.left = true;
  controls.second.start = true;
  CHECK(!host::controllerSamples(controls)[1].present && host::controllerSamples(controls)[1].buttons == 0);
  const sim::PadSample two = host::controllerSamples(controls, true)[1];
  CHECK(two.present && two.type == 0 && (two.buttons & 0x1000) != 0 && (two.buttons & sim::kPadLeftButton) != 0 && (two.buttons & sim::kPadStartButton) != 0 && (two.buttons & 0x40) != 0);   // up, left, Start, Cross
  CHECK(host::controllerSamples(controls, true)[0].buttons == host::controllerSamples(controls)[0].buttons);   // the first player's pad does not read the second keys
  const sim::PadSamples idle = host::idlePadSamples(true);
  CHECK(idle[1].present && idle[1].buttons == 0 && !host::idlePadSamples()[1].present);
}

// Issue #30: a button pressed and let go between two samples is down in the next sample, once, as the game's gear up (R1) and Start; a held button is not doubled, the places are apart, an unplugged pad's
// presses are forgotten, and a press older than the latch's limit (made while no tick sampled: a wait, the window in the background) is dropped (host/pad_press_latch.h).
void aTapBetweenTwoSamplesIsNotLost() {
  using host::PadButton;
  constexpr std::uint64_t kTick = 16'666'667, t0 = 5'000'000'000;   // ns
  host::PadPressLatch latch;
  const host::GamepadReading released;   // what the pad says at the sample: the tap is over
  CHECK(!latch.take(0, released, t0).rightShoulder);   // nothing pressed: nothing down
  latch.press(0, PadButton::RightShoulder, t0 + 3'000'000);   // a 5 ms tap inside one tick
  latch.press(0, PadButton::Start, t0 + 9'000'000);
  const host::GamepadReading tapped = latch.take(0, released, t0 + kTick);
  CHECK(tapped.rightShoulder && tapped.start && !tapped.leftShoulder && !tapped.south && !tapped.dpadLeft);
  host::ControlState state;
  host::applyFirstGamepad(tapped, host::PadLayout::Game, state);
  CHECK(state.r1 && state.start);   // the gear up and Start reach the game's pad
  const host::GamepadReading next = latch.take(0, released, t0 + 2 * kTick);   // the sample after: it is up (one tick, as a press of a tick)
  CHECK(!next.rightShoulder && !next.start);
  latch.press(0, PadButton::West, t0 + 3 * kTick);   // a tap during a 150 ms stall: the catch-up's first tick has it
  CHECK(latch.take(0, released, t0 + 3 * kTick + 150'000'000).west);
  latch.press(0, PadButton::North, t0);   // a tap made while no tick sampled, a second before
  CHECK(!latch.take(0, released, t0 + 1'000'000'000).north);
  host::GamepadReading held;
  held.south = true;
  latch.press(0, PadButton::South, t0);
  latch.press(0, PadButton::South, t0 + 1'000'000);   // down, up, down again between two samples: one press
  CHECK(latch.take(0, held, t0 + kTick).south && latch.take(0, held, t0 + 2 * kTick).south && !latch.take(0, released, t0 + 3 * kTick).south);   // held, it is down as it is; let go, it is up
  latch.press(1, PadButton::DpadLeft, t0);   // the second place's press is the second place's
  CHECK(!latch.take(0, released, t0 + kTick).dpadLeft && latch.take(1, released, t0 + kTick).dpadLeft);
  latch.press(1, PadButton::East, t0);
  latch.forget(1);   // unplugged
  CHECK(!latch.take(1, released, t0 + kTick).east);
  latch.press(2, PadButton::South, t0);   // no third place
  CHECK(!latch.take(2, released, t0 + kTick).south && !latch.take(0, released, t0 + kTick).south && !latch.take(1, released, t0 + kTick).south);
}

}  // namespace

int main() {
  aTapBetweenTwoSamplesIsNotLost();
  theSecondPadIsOnlyInTheTwoPlayerRace();
  aKeyboardIsADigitalPad();
  aGamepadIsThePressureSensitiveAnalogPad();
  theTriggersAreTheGamesLookBack();
  theAnalogLayoutPutsThePedalsOnTheTriggers();
  theGameDecodesTheSticksAndPressuresOfItsOwnScheme();
  theVibrationSwitchIsTheSetupsAndTheMotorsAreTheRecords();
  theSetupRecordGoesToTheFileAndBack();
  if (g_failures != 0) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("host_controls_unit: all checks passed\n");
  return 0;
}
