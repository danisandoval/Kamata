#pragma once
// The program's window (K3 G slice 2): an SDL window made hidden, shown when the program is ready, its size in pixels, the native handle the RHI's swap chain is made on, and the
// events the run reacts to (the window's close, the Escape key). SDL types stay in `window.cpp`: this header names none, so the code that makes the device and the loop
// does not see SDL. The only file of the windowed run that calls SDL.
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/clock.h"
#include "core/outcome.h"
#include "host/control_state.h"
#include "host/display_event.h"
#include "host/full_screen_mode.h"
#include "host/overlay_keys.h"
#include "host/pad_layout.h"
#include "host/rumble.h"

namespace kamata::host::live {

class Window {
 public:
  // Starts SDL's video system and makes a window of `width` x `height` (pixels; on the Mac the window is density-scaled and SDL's points are converted, so the swap chain has the native pixels), hidden; `fullScreen`: covering the display, borderless, at the desktop's size (`width` x `height` is then the size it takes when switched to a window). Alt+Enter or F11 switches between the two while it runs
  // (`pump`), and the pointer is hidden in full screen. `mode` other than the desktop's: whenever the window is full screen, the display is switched to the mode it has nearest that size (the same or the next larger, at
  // the desktop's refresh rate), and the full-screen window is that size; a display with no such mode keeps the desktop's (`fullScreenModeReport` says which). Fails with SDL's message.
  static core::Outcome<std::unique_ptr<Window>> create(const char* title, std::uint32_t width, std::uint32_t height, bool fullScreen, FullScreenMode mode);
  ~Window();
  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;

  void show();
  // Whether the window has the input focus (a window that is hidden or behind another has not): while it has not, a run played by hand is suspended (`LoopHost::suspended`).
  bool hasFocus() const;
  std::uint32_t width() const;    // in pixels
  std::uint32_t height() const;

  // Asks for a client area of `width` x `height` pixels and waits for the system to make it so (a hidden window too).
  void resize(std::uint32_t width, std::uint32_t height);

  // One line for the log: the window's size in points and pixels, its density scale, the display's size and refresh rate, and whether it is full screen.
  std::string geometryReport() const;

  // The refresh period of the display mode the window's display is in now, as the system lists it (SDL's current mode, from its exact numerator and denominator, not the rounded rate), in nanoseconds; 0 when
  // SDL gives none. Read afresh each time: a change of the display's mode is when it moves (`DisplayEvent::ModeChanged`). The host's pacing choice checks the compositor's period against it (`CompositorTiming::modePeriod`).
  core::Nanoseconds displayModePeriod() const;

  // One line on the full-screen mode `create` was asked for and what the display gave (the mode switched to, or why the desktop's is kept); empty when the desktop's was asked for.
  const std::string& fullScreenModeReport() const;

  // The full-screen mode from now on (settings plan S1b; `create`'s `mode`, kamata.ini `fullscreen_resolution`), at any time: a window that is full screen now has its display switched at once (its size follows: the loop remakes
  // the swap chain and the recorders' sized parts as for a resize), one that is not takes it the next time it is full screen. Returns the report of what was asked and what the display gave (the same as `fullScreenModeReport`,
  // which it replaces). The size is the display's own: a mode the display lacks keeps the desktop's, as in `create`.
  const std::string& setFullScreenMode(FullScreenMode mode);

  // The sizes the window's display offers in full screen (SDL's list, largest first, each size once): the settings menu's Resolution values.
  std::vector<std::pair<std::uint32_t, std::uint32_t>> fullScreenSizes() const;

  // The operating system's handle of the window, opaque (`rhi::SwapchainDesc::nativeWindow`): the HWND on Windows, the window's CAMetalLayer on macOS (its Metal view is made with the window and lives as long as it); null when SDL has none.
  void* nativeHandle() const;

  // Handles what the system has queued for the window (a gamepad plugged in or out too); true while the run goes on, false once the user closed the window or, when `escapeQuits`, pressed Escape.
  bool pump(bool escapeQuits);

  // What `pump` saw of the settings menu's keys since the last call (host/overlay_keys.h): key and pad-button presses, and the d-pad's and the left stick's pushes, oldest first. F1 is `Select` unless
  // `setBrowserOwnsF1` says the screen browser has it. Always collected, whether or not a menu is open: the host drops what no menu wants.
  std::vector<OverlayKey> takeOverlayKeys();
  // With `--browse` F1 belongs to the screen browser (`ControlState::browser`) and is not the menu's `Select`.
  void setBrowserOwnsF1(bool owns);

  // Full screen or a window, now (kamata.ini `fullscreen`; the same switch as Alt+Enter), and the size the window has when it is not full screen (kamata.ini `window_size`): a window changes its size at once, a full-screen
  // one keeps it for the next time it is switched to a window. The loop follows the new size as it follows a resize.
  void setFullScreen(bool on);
  void setWindowedSize(std::uint32_t width, std::uint32_t height);

  // What `pump` saw of the display the window is on since the last call (it moved to another display, the display's mode or refresh changed, its scale changed), oldest first (K10 B6, D2001).
  std::vector<DisplayEvent> takeDisplayEvents();

  // What the player does now, as the pad the game has (controller_sample.h): the arrow keys or WASD (the directions, accelerate on up and brake on down), Q and E (gears), V (view), C (look back),
  // Enter or Space (Start); the gamepads in the layout `setPadLayout` chose (gamepad_mapping.h has both: the game's, where either trigger looks back, and the analog one, where the triggers are the pedals
  // and Circle looks back). With a gamepad plugged in the report is the analog pad's. A gamepad button pressed since the last call is down in this one even if it was let go before it (host/pad_press_latch.h,
  // issue #30): the call takes those presses, so it is the tick's sample (and the settings menu's close, which masks them: host/control_swallow.h), never a look.
  ControlState controls();
  // The gamepads' layout from now on (kamata.ini `pad_layout`, `--pad-layout`; the game's by default).
  void setPadLayout(PadLayout layout);

  // Tells the first gamepad's motors what to do, once a tick: what changed is sent to the platform by a thread of the window's (`RumbleSender`), the tick never waits for it, and the levels
  // are held until the next change. Nothing without a gamepad (or one that cannot vibrate), and the levels are zero while the window has no input focus.
  void rumble(const RumbleLevels& levels);

  bool isFullScreen() const;

 private:
  Window() = default;
  void fillGamepadPlaces(std::uint32_t added);   // gamepads take the first and second player's places in the order they are plugged in
  void switchFullScreen();   // Alt+Enter or F11: full screen to a window (its size and place the first time) or back
  void bindRumblePad();   // after the gamepads' places changed: the sender's thread is given the first player's gamepad
  void applyRumble();   // posts what the race wants, or none while the window has no input focus; the one place that looks at the focus

  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace kamata::host::live
