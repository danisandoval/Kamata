#pragma once
// A gamepad button pressed and released between two samples of the pads still counts (ours; public issue #30, "fails to register inputs"). The tick reads each button's state as it is at its sample
// (host/live/window.cpp, `Window::controls`): a tap that goes down and up between two samples, shorter than a tick or made while a slow picture held the loop up, was never seen. The window notes every
// button-down event here as `pump` reads it, and the next sample takes each noted button as down for that one tick (it is up at the next sample if it was let go). A press is never doubled: a button
// still held is down anyway, and a press and release and press again between two samples is one press. A press older than `kMaxAgeNs` at the sample is dropped: the loop was not sampling (a wait that
// runs no tick, the window in the background), and a tap made then is not the game's on the first tick after. Pure (no SDL): the window maps its buttons to `PadButton` and gives the times.
#include <array>
#include <cstddef>
#include <cstdint>

#include "host/gamepad_mapping.h"

namespace kamata::host {

// The buttons of `GamepadReading` (not the sticks and triggers: they are read as they are).
enum class PadButton : std::uint8_t { DpadLeft, DpadRight, DpadUp, DpadDown, South, East, West, North, Start, Back, LeftShoulder, RightShoulder, Count };

class PadPressLatch {
 public:
  static constexpr std::size_t kPads = 2;   // the first and second player's places (`Window::Impl::pads`)
  static constexpr std::uint64_t kMaxAgeNs = 250'000'000;   // 15 ticks: longer than any stall a played run catches up from, shorter than a load's wait

  // `button` of the gamepad in place `pad` went down at `atNs` (a clock of the caller's, the same as `take`'s; a place out of range is ignored).
  void press(std::size_t pad, PadButton button, std::uint64_t atNs) {
    if (pad < kPads && button < PadButton::Count) pressedAt_[pad][static_cast<std::size_t>(button)] = atNs == 0 ? 1 : atNs;
  }

  // The sample of the gamepad in place `pad` at `nowNs`: `now`, with every button pressed since the last `take` of that place, and at most `kMaxAgeNs` before, down; the presses are forgotten.
  GamepadReading take(std::size_t pad, GamepadReading now, std::uint64_t nowNs) {
    if (pad >= kPads) return now;
    std::array<bool, kButtons> down{};
    for (std::size_t b = 0; b < kButtons; ++b) {
      const std::uint64_t at = pressedAt_[pad][b];
      down[b] = at != 0 && (nowNs < at || nowNs - at <= kMaxAgeNs);
      pressedAt_[pad][b] = 0;
    }
    const auto was = [&down](PadButton b) { return down[static_cast<std::size_t>(b)]; };
    now.dpadLeft = now.dpadLeft || was(PadButton::DpadLeft);
    now.dpadRight = now.dpadRight || was(PadButton::DpadRight);
    now.dpadUp = now.dpadUp || was(PadButton::DpadUp);
    now.dpadDown = now.dpadDown || was(PadButton::DpadDown);
    now.south = now.south || was(PadButton::South);
    now.east = now.east || was(PadButton::East);
    now.west = now.west || was(PadButton::West);
    now.north = now.north || was(PadButton::North);
    now.start = now.start || was(PadButton::Start);
    now.back = now.back || was(PadButton::Back);
    now.leftShoulder = now.leftShoulder || was(PadButton::LeftShoulder);
    now.rightShoulder = now.rightShoulder || was(PadButton::RightShoulder);
    return now;
  }

  // The gamepad in place `pad` was unplugged: what it pressed is not the next one's in the place.
  void forget(std::size_t pad) {
    if (pad < kPads) pressedAt_[pad] = {};
  }

 private:
  static constexpr std::size_t kButtons = static_cast<std::size_t>(PadButton::Count);
  std::array<std::array<std::uint64_t, kButtons>, kPads> pressedAt_{};   // 0: not pressed since the last take
};

}  // namespace kamata::host
