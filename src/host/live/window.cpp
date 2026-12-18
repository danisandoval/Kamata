#include "host/live/window.h"

#include <SDL3/SDL.h>
#if defined(__APPLE__)
#include <SDL3/SDL_metal.h>
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "host/gamepad_mapping.h"
#include "host/pad_press_latch.h"
#include "host/rumble_sender.h"

namespace kamata::host::live {

namespace {

// How long the platform keeps a rumble going: as long as it lets (SDL clamps it to 65.5 s). The motors are stopped by a zero pair that is sent (`RumbleSender`), not by this running out, and an
// unchanged pair is never said again: Fukami's note is that re-sending the same level pulsed on the Steam Deck, and a call costs about 1.8 ms there under Proton. A level that no tick changes for
// 65 s (the large motor's changes nearly every tick while the car moves, the small one's lasts 30 ticks at most) would lapse.
constexpr Uint32 kRumbleDurationMs = 0xFFFF;

// The first player's gamepad as the sender's thread reaches it. SDL says SDL_RumbleGamepad is safe from any thread, but not that the gamepad outlives the call: the handle is opened and closed on the
// main thread, which `use`s null (that waits for a call in flight) before it closes the handle, so the thread never has a closed one.
class FirstGamepadMotors final : public RumbleDevice {
 public:
  void use(SDL_Gamepad* pad) {
    const std::lock_guard<std::mutex> lock(mutex_);
    pad_ = pad;
  }
  void send(const RumbleLevels& levels) override {
    const std::lock_guard<std::mutex> lock(mutex_);
    // The large motor is the low-frequency one. The small motor of the original's is on or off; the platform's is a level: on is its full.
    if (pad_ != nullptr) SDL_RumbleGamepad(pad_, static_cast<Uint16>(levels.large * 257u), levels.small != 0 ? 0xFFFF : 0, kRumbleDurationMs);   // false when the controller cannot: the race plays on
  }

 private:
  std::mutex mutex_;
  SDL_Gamepad* pad_ = nullptr;
};

#if defined(__APPLE__)
// A window that can carry a Metal view, and is density-scaled: SDL3 sizes a window in points, and without the flag a Retina display would show the pixels of the swap chain at twice their size (a window
// of the display's points in a full screen of twice the pixels). With it the swap chain has the native pixels (`SDL_GetWindowSizeInPixels`) and `width`/`height`/`resize` here mean pixels, as on Windows.
constexpr SDL_WindowFlags kPlatformWindowFlags = SDL_WINDOW_METAL | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#else
constexpr SDL_WindowFlags kPlatformWindowFlags = 0;
#endif

DisplayModeValue valueOf(const SDL_DisplayMode* mode) {
  DisplayModeValue value;
  if (mode != nullptr) value = {mode->w, mode->h, mode->refresh_rate, mode->pixel_density};
  return value;
}

// What the window's display says now, read from SDL: the display is the window's at the time of the read.
class SdlDisplayReads final : public DisplayReads {
 public:
  explicit SdlDisplayReads(SDL_Window* window) : window_(window) {}
  float windowScale() const override { return SDL_GetWindowDisplayScale(window_); }
  float contentScale() const override { return SDL_GetDisplayContentScale(SDL_GetDisplayForWindow(window_)); }
  DisplayModeValue currentMode() const override { return valueOf(SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_))); }
  DisplayModeValue desktopMode() const override { return valueOf(SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(window_))); }

 private:
  SDL_Window* window_;
};

}  // namespace

struct Window::Impl {
  SDL_Window* window = nullptr;
#if defined(__APPLE__)
  SDL_MetalView metalView = nullptr;   // the view whose layer is the window's native handle (a CAMetalLayer), made with the window and destroyed before it
#endif
  std::array<SDL_Gamepad*, 2> pads{};   // the first gamepad plugged in is the first player's, the second the second player's (K6 H1b); a gamepad pulled out gives its place to the next one plugged in
  bool videoStarted = false;
  RumbleLevels wanted;     // what the race last asked for
  SDL_Gamepad* boundPad = nullptr;      // the gamepad `motors` has now
  FirstGamepadMotors motors;           // the first gamepad, for the sender's thread
  RumbleSender sender{motors};          // makes the platform calls, off the tick; after `motors`, which it uses
  PadLayout padLayout = kDefaultPadLayout;   // the gamepads' layout (`setPadLayout`)
  bool enterSwallowed = false;   // Enter switched full screen (Alt+Enter): it is not Start until it is released, whenever Alt is released
  std::unique_ptr<SdlDisplayReads> displayReads;       // made with the window
  std::unique_ptr<DisplayEventFilter> displayFilter;   // what the window's display said last, to tell a repeat from a change; reads through `displayReads`
  std::vector<DisplayEvent> displayEvents;   // seen by `pump`, taken by `takeDisplayEvents`
  int windowedWidth = 0, windowedHeight = 0;   // a window made full screen: the size it takes, centred, the first time it is switched to a window (then zero)
  std::string fullScreenModeReport;   // `create`'s line on the full-screen mode asked for (empty: the desktop's)
  std::vector<OverlayKey> overlayKeys;   // seen by `pump`, taken by `takeOverlayKeys`
  bool browserOwnsF1 = false;            // `--browse`: F1 is the screen browser's, not the settings menu's
  std::array<int, 2> stick{};            // the left stick's pushes past the threshold (x, y: -1, 0 or 1), to tell a push from a hold
  PadPressLatch latch;                   // the gamepads' button presses `pump` saw since the last `controls` (issue #30: a tap between two samples counts)
  static_assert(PadPressLatch::kPads == std::tuple_size_v<decltype(pads)>, "the latch has a place for each gamepad place");
};

namespace {

std::string sizeText(int width, int height) { return std::to_string(width) + "x" + std::to_string(height); }

// The display mode nearest `mode` on `display` (SDL: the same size or the next larger, at the desktop's refresh rate), or none with `report` saying why.
std::optional<SDL_DisplayMode> closestFullScreenMode(SDL_DisplayID display, FullScreenMode mode, std::string& report) {
  const std::string asked = "fullscreen_resolution " + sizeText(static_cast<int>(mode.width), static_cast<int>(mode.height));
  SDL_DisplayMode closest{};
  if (!SDL_GetClosestFullscreenDisplayMode(display, static_cast<int>(mode.width), static_cast<int>(mode.height), 0.0f, false, &closest)) {
    report = asked + ": the display has no mode of that size or larger (" + SDL_GetError() + "): full screen stays at the desktop's resolution";
    return std::nullopt;
  }
  report = asked + ": full screen switches the display to " + sizeText(closest.w, closest.h) + " at " + std::to_string(static_cast<int>(closest.refresh_rate + 0.5f)) + " Hz";
  return closest;
}

}  // namespace

core::Outcome<std::unique_ptr<Window>> Window::create(const char* title, std::uint32_t width, std::uint32_t height, bool fullScreen, FullScreenMode mode) {
  using Result = core::Outcome<std::unique_ptr<Window>>;
  std::unique_ptr<Window> out(new Window());
  out->impl_ = std::make_unique<Impl>();
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) return Result::failure(std::string("SDL could not start its video and gamepad systems: ") + SDL_GetError());
  out->impl_->videoStarted = true;
  // Full screen is SDL's borderless one at the desktop's mode unless `mode` asks for another (then SDL's full-screen mode: the display is switched to it while the window is full screen, and back when it is not). The window
  // is made at the full-screen size, so that the swap chain and the first pictures are made for it (a hidden window takes its full-screen size only when shown), and `width` x `height`, centred, is the size it takes the
  // first time it is switched to a window (`pump`).
  const std::optional<SDL_DisplayMode> switched = mode.desktop() ? std::nullopt : closestFullScreenMode(SDL_GetPrimaryDisplay(), mode, out->impl_->fullScreenModeReport);
  const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
#if defined(__APPLE__)
  const float density = desktop != nullptr && desktop->pixel_density > 0.0f ? desktop->pixel_density : 1.0f;   // pixels to the point on the primary display (2 on Retina)
#else
  const float density = 1.0f;
#endif
  int madeWidth = static_cast<int>(static_cast<float>(width) / density + 0.5f), madeHeight = static_cast<int>(static_cast<float>(height) / density + 0.5f);   // SDL's size is in points
  if (fullScreen) {
    if (switched) {
      madeWidth = switched->w;
      madeHeight = switched->h;
    } else if (desktop != nullptr && desktop->w > 0 && desktop->h > 0) {
      madeWidth = desktop->w;
      madeHeight = desktop->h;
    }
    out->impl_->windowedWidth = static_cast<int>(static_cast<float>(width) / density + 0.5f);   // points
    out->impl_->windowedHeight = static_cast<int>(static_cast<float>(height) / density + 0.5f);
  }
  out->impl_->window = SDL_CreateWindow(title, madeWidth, madeHeight, SDL_WINDOW_HIDDEN | kPlatformWindowFlags | (fullScreen ? SDL_WINDOW_FULLSCREEN : 0));
  if (out->impl_->window == nullptr) return Result::failure(std::string("SDL could not make the window: ") + SDL_GetError());
#if defined(__APPLE__)
  out->impl_->metalView = SDL_Metal_CreateView(out->impl_->window);   // the swap chain's CAMetalLayer; the window is density-scaled: the layer's drawable is the window's size in pixels
  if (out->impl_->metalView == nullptr) return Result::failure(std::string("SDL could not make the window's Metal view: ") + SDL_GetError());
#endif
  if (switched && !SDL_SetWindowFullscreenMode(out->impl_->window, &*switched)) {   // refused: the desktop's mode, at its size
    out->impl_->fullScreenModeReport += std::string(", but SDL refused it (") + SDL_GetError() + "): full screen stays at the desktop's resolution";
    if (fullScreen && desktop != nullptr && desktop->w > 0 && desktop->h > 0) SDL_SetWindowSize(out->impl_->window, desktop->w, desktop->h);
  }
#if defined(__APPLE__)
  if (fullScreen) {   // borderless desktop full screen (not Spaces: no animation, no new Space, as on Windows), asked for again once the window exists so that macOS covers the display, the menu bar's included
    SDL_SetWindowFullscreen(out->impl_->window, true);
    SDL_SyncWindow(out->impl_->window);
  }
#endif
  if (fullScreen) SDL_HideCursor();
  out->impl_->displayReads = std::make_unique<SdlDisplayReads>(out->impl_->window);
  out->impl_->displayFilter = std::make_unique<DisplayEventFilter>(*out->impl_->displayReads);   // seeded with the display as it is at the start: SDL's events at the window's creation that repeat it are not changes
  return Result::success(std::move(out));
}

Window::~Window() {
  if (!impl_) return;
  impl_->sender.stop();   // the motors are at zero before the gamepad is closed (they would keep their last level: nothing makes them lapse)
  for (SDL_Gamepad* pad : impl_->pads)
    if (pad != nullptr) SDL_CloseGamepad(pad);
#if defined(__APPLE__)
  if (impl_->metalView != nullptr) SDL_Metal_DestroyView(impl_->metalView);
#endif
  if (impl_->window != nullptr) SDL_DestroyWindow(impl_->window);
  if (impl_->videoStarted) SDL_Quit();
}

// Shown and given the focus: the launch window (launch_splash.h) held it until now, and when it closes the system would pass it to whatever window is next, often another program's.
void Window::show() {
  SDL_ShowWindow(impl_->window);
  SDL_RaiseWindow(impl_->window);
}

std::uint32_t Window::width() const {
  int w = 0, h = 0;
  SDL_GetWindowSizeInPixels(impl_->window, &w, &h);
  return static_cast<std::uint32_t>(w);
}

std::uint32_t Window::height() const {
  int w = 0, h = 0;
  SDL_GetWindowSizeInPixels(impl_->window, &w, &h);
  return static_cast<std::uint32_t>(h);
}

void Window::resize(std::uint32_t width, std::uint32_t height) {
  const float density = SDL_GetWindowPixelDensity(impl_->window);   // 1 where the window is not density-scaled
  const float per = density > 0.0f ? density : 1.0f;
  SDL_SetWindowSize(impl_->window, static_cast<int>(static_cast<float>(width) / per + 0.5f), static_cast<int>(static_cast<float>(height) / per + 0.5f));
  SDL_SyncWindow(impl_->window);
}

bool Window::hasFocus() const { return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_INPUT_FOCUS) != 0; }

std::string Window::geometryReport() const {
  int pw = 0, ph = 0, w = 0, h = 0;
  SDL_GetWindowSize(impl_->window, &w, &h);
  SDL_GetWindowSizeInPixels(impl_->window, &pw, &ph);
  const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(impl_->window));
  char text[256];
  std::snprintf(text, sizeof text, "window %dx%d points, %dx%d pixels, scale %.2f, display %dx%d points at %.2f Hz, %s", w, h, pw, ph, SDL_GetWindowPixelDensity(impl_->window),
                desktop != nullptr ? desktop->w : 0, desktop != nullptr ? desktop->h : 0, desktop != nullptr ? desktop->refresh_rate : 0.0f, isFullScreen() ? "full screen" : "windowed");
  return text;
}

core::Nanoseconds Window::displayModePeriod() const {
  const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(impl_->window));
  if (mode == nullptr || mode->refresh_rate_numerator <= 0 || mode->refresh_rate_denominator <= 0) return 0;
  return static_cast<core::Nanoseconds>(1'000'000'000LL * mode->refresh_rate_denominator / mode->refresh_rate_numerator);
}

const std::string& Window::fullScreenModeReport() const { return impl_->fullScreenModeReport; }

// The mode full screen has from now on, on the display the window is on: asked of SDL as `create` asks (the desktop's, or the nearest the display has), and when the window is full screen now the display is switched at
// once (SDL_SyncWindow waits for the system), which changes the window's size: the loop's size policy then remakes the swap chain and the recorders' sized parts as for any resize. A window that is not full screen keeps the
// mode for the next time. The mode in force is what the report says.
const std::string& Window::setFullScreenMode(FullScreenMode mode) {
  std::string& report = impl_->fullScreenModeReport;
  report.clear();
  const std::optional<SDL_DisplayMode> switched = mode.desktop() ? std::nullopt : closestFullScreenMode(SDL_GetDisplayForWindow(impl_->window), mode, report);
  if (!SDL_SetWindowFullscreenMode(impl_->window, switched ? &*switched : nullptr)) {   // refused (or no mode to ask for): SDL keeps the mode it had
    report += std::string(report.empty() ? "" : ", but ") + "SDL refused the full-screen mode (" + SDL_GetError() + ")";
  } else if ((SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_FULLSCREEN) != 0) {
    SDL_SyncWindow(impl_->window);
  }
  return report;
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> Window::fullScreenSizes() const {
  std::vector<std::pair<std::uint32_t, std::uint32_t>> sizes;
  int count = 0;
  SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(impl_->window), &count);
  if (modes == nullptr) return sizes;
  for (int i = 0; i < count; ++i) {
    const std::pair<std::uint32_t, std::uint32_t> size{static_cast<std::uint32_t>(modes[i]->w), static_cast<std::uint32_t>(modes[i]->h)};
    if (std::find(sizes.begin(), sizes.end(), size) == sizes.end()) sizes.push_back(size);   // one entry a size: the modes differ by rate and density too
  }
  SDL_free(modes);
  return sizes;
}

void* Window::nativeHandle() const {
#if defined(__APPLE__)
  return impl_->metalView != nullptr ? SDL_Metal_GetLayer(impl_->metalView) : nullptr;   // the CAMetalLayer
#else
  return SDL_GetPointerProperty(SDL_GetWindowProperties(impl_->window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#endif
}

// Opens the gamepads in the free places: `added` (a device that was just plugged in) first, then the others still plugged in that no place holds. A place is the first or the second player's.
void Window::fillGamepadPlaces(std::uint32_t added) {
  const auto held = [&](SDL_JoystickID id) {
    return std::any_of(impl_->pads.begin(), impl_->pads.end(), [&](SDL_Gamepad* pad) { return pad != nullptr && SDL_GetGamepadID(pad) == id; });
  };
  const auto open = [&](SDL_JoystickID id) {
    if (id == 0 || held(id)) return;
    for (SDL_Gamepad*& place : impl_->pads) {
      if (place == nullptr) {
        place = SDL_OpenGamepad(id);
        return;
      }
    }
  };
  open(added);
  int count = 0;
  SDL_JoystickID* all = SDL_GetGamepads(&count);
  for (int i = 0; all != nullptr && i < count; ++i) open(all[i]);
  SDL_free(all);
  bindRumblePad();
}

// The sender's thread reaches the first player's gamepad only through `motors`; a controller newly in that place is at rest, so what the race wants is sent to it again.
void Window::bindRumblePad() {
  SDL_Gamepad* first = impl_->pads[0];
  if (first == impl_->boundPad) return;
  impl_->boundPad = first;
  impl_->motors.use(first);
  impl_->sender.forget();
}

void Window::switchFullScreen() {
  const bool toWindow = (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_FULLSCREEN) != 0;
  SDL_SetWindowFullscreen(impl_->window, !toWindow);
  SDL_SyncWindow(impl_->window);   // the system has made the change before the window is placed
  if (toWindow && impl_->windowedWidth > 0) {   // made full screen: it has no window's size or place of its own yet
    SDL_SetWindowSize(impl_->window, impl_->windowedWidth, impl_->windowedHeight);
    SDL_SetWindowPosition(impl_->window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_SyncWindow(impl_->window);
    impl_->windowedWidth = impl_->windowedHeight = 0;
  }
}

// The events that say the display under the window changed, in `Window::pump`. A display event of another display than the window's is not the window's business (a second monitor changing its mode
// while the game is on the first). An event that repeats what the display already was (SDL sends scale and mode events at a window's creation and first sync) is no change: `DisplayEventFilter` compares
// it with the last known value.
static std::optional<DisplayEvent> displayEventOf(const SDL_Event& event, SDL_Window* window, DisplayEventFilter& filter) {
  const auto ours = [&](SDL_DisplayID display) { return display == SDL_GetDisplayForWindow(window); };
  switch (event.type) {
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED: return filter.movedToOtherDisplay();
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: return filter.windowScaleEvent();
    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED: return ours(event.display.displayID) ? filter.currentModeEvent() : std::nullopt;
    case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED: return ours(event.display.displayID) ? filter.desktopModeEvent() : std::nullopt;
    case SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED: return ours(event.display.displayID) ? filter.contentScaleEvent() : std::nullopt;
    default: return std::nullopt;
  }
}

std::vector<DisplayEvent> Window::takeDisplayEvents() { return std::exchange(impl_->displayEvents, {}); }

std::vector<OverlayKey> Window::takeOverlayKeys() { return std::exchange(impl_->overlayKeys, {}); }

void Window::setBrowserOwnsF1(bool owns) { impl_->browserOwnsF1 = owns; }

bool Window::isFullScreen() const { return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_FULLSCREEN) != 0; }

void Window::setFullScreen(bool on) {
  if (on != isFullScreen()) switchFullScreen();
}

void Window::setWindowedSize(std::uint32_t width, std::uint32_t height) {
  if (!isFullScreen()) {
    resize(width, height);
    return;
  }
  impl_->windowedWidth = static_cast<int>(width);   // taken the next time the window is switched to a window (`switchFullScreen`)
  impl_->windowedHeight = static_cast<int>(height);
}

namespace {

// The menu's key of a keyboard event, if it is one. The directions repeat while held; Alt+Enter is the full-screen switch, not Confirm.
std::optional<OverlayKey> overlayKeyOfKeyboard(const SDL_Event& event, bool browserOwnsF1) {
  if (event.type != SDL_EVENT_KEY_DOWN) return std::nullopt;
  const bool repeat = event.key.repeat;
  switch (event.key.key) {
    case SDLK_UP: case SDLK_W: return OverlayKey::Up;
    case SDLK_DOWN: case SDLK_S: return OverlayKey::Down;
    case SDLK_LEFT: case SDLK_A: return OverlayKey::Left;
    case SDLK_RIGHT: case SDLK_D: return OverlayKey::Right;
    default: break;
  }
  if (repeat) return std::nullopt;
  switch (event.key.key) {
    case SDLK_F1: return browserOwnsF1 ? std::nullopt : std::optional<OverlayKey>(OverlayKey::Select);
    case SDLK_RETURN: case SDLK_KP_ENTER: return (event.key.mod & SDL_KMOD_ALT) != 0 ? std::nullopt : std::optional<OverlayKey>(OverlayKey::Confirm);
    case SDLK_SPACE: return OverlayKey::Confirm;
    case SDLK_ESCAPE: case SDLK_BACKSPACE: return OverlayKey::Back;
    case SDLK_Q: case SDLK_PAGEUP: return OverlayKey::PagePrevious;
    case SDLK_E: case SDLK_PAGEDOWN: return OverlayKey::PageNext;
    default: return std::nullopt;
  }
}

// The menu's key of a gamepad button press: the d-pad moves, Cross confirms, Triangle and Circle go back, the shoulders turn the page, Back/Select opens and closes the menu.
std::optional<OverlayKey> overlayKeyOfButton(const SDL_Event& event) {
  if (event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN) return std::nullopt;
  switch (event.gbutton.button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return OverlayKey::Up;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return OverlayKey::Down;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return OverlayKey::Left;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return OverlayKey::Right;
    case SDL_GAMEPAD_BUTTON_SOUTH: return OverlayKey::Confirm;
    case SDL_GAMEPAD_BUTTON_NORTH: case SDL_GAMEPAD_BUTTON_EAST: return OverlayKey::Back;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return OverlayKey::PagePrevious;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return OverlayKey::PageNext;
    case SDL_GAMEPAD_BUTTON_BACK: return OverlayKey::Select;
    default: return std::nullopt;
  }
}

// The latch's name of a gamepad button (pad_press_latch.h), or none for a button no reading has.
std::optional<PadButton> padButtonOf(Uint8 button) {
  switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return PadButton::DpadLeft;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return PadButton::DpadRight;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return PadButton::DpadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return PadButton::DpadDown;
    case SDL_GAMEPAD_BUTTON_SOUTH: return PadButton::South;
    case SDL_GAMEPAD_BUTTON_EAST: return PadButton::East;
    case SDL_GAMEPAD_BUTTON_WEST: return PadButton::West;
    case SDL_GAMEPAD_BUTTON_NORTH: return PadButton::North;
    case SDL_GAMEPAD_BUTTON_START: return PadButton::Start;
    case SDL_GAMEPAD_BUTTON_BACK: return PadButton::Back;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return PadButton::LeftShoulder;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return PadButton::RightShoulder;
    default: return std::nullopt;
  }
}

// Whether a gamepad event (a button or an axis) comes from `first`, the first player's gamepad; any other event is not a gamepad's and is let through.
bool firstPadEvent(const SDL_Event& event, SDL_Gamepad* first) {
  SDL_JoystickID from = 0;
  if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) from = event.gbutton.which;
  else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) from = event.gaxis.which;
  else return true;
  return first != nullptr && SDL_GetGamepadID(first) == from;
}

constexpr int kStickPush = 16384, kStickRelease = 8192;   // half and a quarter of the stick's travel

// A push of the left stick past half its travel is one press of the direction (until it is back under a quarter), so that the menu can be worked with the stick alone (the Steam Deck's).
void noteStick(const SDL_Event& event, std::array<int, 2>& stick, std::vector<OverlayKey>& keys) {
  if (event.type != SDL_EVENT_GAMEPAD_AXIS_MOTION || (event.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTX && event.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTY)) return;
  const bool horizontal = event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX;
  int& state = stick[horizontal ? 0 : 1];
  const int value = event.gaxis.value;
  if (state == 0 && (value > kStickPush || value < -kStickPush)) {
    state = value > 0 ? 1 : -1;
    keys.push_back(horizontal ? (state > 0 ? OverlayKey::Right : OverlayKey::Left) : (state > 0 ? OverlayKey::Down : OverlayKey::Up));
  } else if (state != 0 && value < kStickRelease && value > -kStickRelease) {
    state = 0;
  }
}

}  // namespace

bool Window::pump(bool escapeQuits) {
  bool running = true;
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    if (const auto key = overlayKeyOfKeyboard(event, impl_->browserOwnsF1)) impl_->overlayKeys.push_back(*key);
    // The settings menu is the first player's: only the first place's gamepad works it. A remapper (DS4Windows, Steam) shows one controller as two gamepads, and a press read from both would count twice
    // (Select opening and closing the menu at once, a direction moving two rows).
    if (firstPadEvent(event, impl_->pads[0])) {
      if (const auto key = overlayKeyOfButton(event)) impl_->overlayKeys.push_back(*key);
      noteStick(event, impl_->stick, impl_->overlayKeys);
    }
    if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {   // noted for the next sample if it comes from one of the two places' gamepads (a tap released before the sample is still a press: pad_press_latch.h)
      const auto button = padButtonOf(event.gbutton.button);
      for (std::size_t place = 0; button && place < impl_->pads.size(); ++place) {
        if (impl_->pads[place] != nullptr && SDL_GetGamepadID(impl_->pads[place]) == event.gbutton.which) impl_->latch.press(place, *button, event.gbutton.timestamp);   // SDL_GetTicksNS's clock
      }
    }
    if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) running = false;
    if (escapeQuits && event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE) running = false;
    // Alt+Enter or F11 switches between full screen and a window; the run follows the new size as it follows a resize (the swap chain and the recorders are made again).
    const bool enter = (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) && (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER);
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && (event.key.key == SDLK_F11 || (enter && (event.key.mod & SDL_KMOD_ALT) != 0))) {
      if (enter) impl_->enterSwallowed = true;
      switchFullScreen();
    }
    if (event.type == SDL_EVENT_KEY_UP && enter) impl_->enterSwallowed = false;
    if (event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN) SDL_HideCursor();   // no pointer over the game in full screen
    if (event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) SDL_ShowCursor();
    if (const auto display = displayEventOf(event, impl_->window, *impl_->displayFilter)) impl_->displayEvents.push_back(*display);
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST || event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) applyRumble();   // the focus is looked at in one place
    if (event.type == SDL_EVENT_GAMEPAD_ADDED) fillGamepadPlaces(event.gdevice.which);
    if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
      for (std::size_t place = 0; place < impl_->pads.size(); ++place) {
        SDL_Gamepad*& pad = impl_->pads[place];
        if (pad == nullptr || SDL_GetGamepadID(pad) != event.gdevice.which) continue;
        if (&pad == &impl_->pads[0]) {   // the rumble is the first player's: the sender's thread lets go of the handle (waiting for a call in flight) before it is closed
          impl_->boundPad = nullptr;
          impl_->motors.use(nullptr);
        }
        SDL_CloseGamepad(pad);
        pad = nullptr;
        impl_->latch.forget(place);   // its presses are not the next gamepad's in the place
      }
      fillGamepadPlaces(0);   // another one still plugged in takes the place
    }
  }
  return running;
}

namespace {

constexpr std::uint8_t kFullPressure = 0xFF;   // a key held is a pedal fully pressed

// A gamepad's report this tick as `gamepad_mapping.h` takes it (what the game's pad makes of it is decided there).
GamepadReading readingOf(SDL_Gamepad* pad) {
  const auto button = [&](SDL_GamepadButton b) { return SDL_GetGamepadButton(pad, b); };
  GamepadReading r;
  r.dpadLeft = button(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
  r.dpadRight = button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  r.dpadUp = button(SDL_GAMEPAD_BUTTON_DPAD_UP);
  r.dpadDown = button(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
  r.south = button(SDL_GAMEPAD_BUTTON_SOUTH);
  r.east = button(SDL_GAMEPAD_BUTTON_EAST);
  r.west = button(SDL_GAMEPAD_BUTTON_WEST);
  r.north = button(SDL_GAMEPAD_BUTTON_NORTH);
  r.start = button(SDL_GAMEPAD_BUTTON_START);
  r.back = button(SDL_GAMEPAD_BUTTON_BACK);
  r.leftShoulder = button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
  r.rightShoulder = button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
  r.leftX = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
  r.leftY = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
  r.leftTrigger = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
  r.rightTrigger = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
  return r;
}

}  // namespace

void Window::setPadLayout(PadLayout layout) { impl_->padLayout = layout; }

ControlState Window::controls() {
  ControlState state;
  const bool* keys = SDL_GetKeyboardState(nullptr);
  state.left = keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A];
  state.right = keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D];
  state.up = keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W];
  state.down = keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S];
  state.throttle = state.up ? kFullPressure : 0;   // the keyboard's accelerator and brake are the up and down keys
  state.brake = state.down ? kFullPressure : 0;
  // Alt+Enter switches full screen (`pump`): it is not Start, neither while Alt is held nor while the Enter that switched is held after Alt is released.
  const bool alt = keys[SDL_SCANCODE_LALT] || keys[SDL_SCANCODE_RALT];
  state.start = (!alt && !impl_->enterSwallowed && (keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_KP_ENTER])) || keys[SDL_SCANCODE_SPACE];
  state.confirm = state.start;
  state.escape = keys[SDL_SCANCODE_ESCAPE];
  state.back = state.escape;
  state.circle = state.escape;   // the music player's exit (the game's Circle); no other screen reads it
  state.l1 = keys[SDL_SCANCODE_Q];   // gear down
  state.r1 = keys[SDL_SCANCODE_E];   // gear up
  state.triangle = keys[SDL_SCANCODE_V];   // the view
  state.lookBack = keys[SDL_SCANCODE_C];
  state.square = keys[SDL_SCANCODE_X];   // the menus' Square
  state.select = !impl_->browserOwnsF1 && keys[SDL_SCANCODE_F1];   // the settings menu's key (its press is taken from the events: `takeOverlayKeys`)
  state.devWin = keys[SDL_SCANCODE_F9];   // the developer's win key (`--dev-win-key`: host/race_stage.h)
  state.browser = {keys[SDL_SCANCODE_F1], keys[SDL_SCANCODE_F2], keys[SDL_SCANCODE_F3], keys[SDL_SCANCODE_F4], keys[SDL_SCANCODE_F5]};   // the screen browser's keys (a developer's mode)
  // The second player of a two-player race: the keyboard's second half (I J K L, U and O the gears, P Start, N the look-back) and, when a second gamepad is plugged in, that gamepad (a key or a button either way).
  SecondPad& second = state.second;
  const std::uint64_t now = SDL_GetTicksNS();   // the noted presses' clock (their events' timestamps): one older than the latch's limit is dropped
  second.left = keys[SDL_SCANCODE_J];
  second.right = keys[SDL_SCANCODE_L];
  second.up = keys[SDL_SCANCODE_I];
  second.down = keys[SDL_SCANCODE_K];
  second.accelerate = second.up;
  second.brake = second.down;
  second.start = keys[SDL_SCANCODE_P];
  second.confirm = second.start;
  second.l1 = keys[SDL_SCANCODE_U];
  second.r1 = keys[SDL_SCANCODE_O];
  second.lookBack = keys[SDL_SCANCODE_N];
  if (SDL_Gamepad* pad = impl_->pads[1]) {
    second.connected = true;   // the menus see the pad at port 1 while it is plugged in
    applySecondGamepad(impl_->latch.take(1, readingOf(pad), now), impl_->padLayout, second);
  }
  if (SDL_Gamepad* pad = impl_->pads[0]) applyFirstGamepad(impl_->latch.take(0, readingOf(pad), now), impl_->padLayout, state);   // the player's layout (gamepad_mapping.h): by default the game's, L2 and R2 the look back
  return state;
}

void Window::rumble(const RumbleLevels& wanted) {
  impl_->wanted = wanted;
  applyRumble();
}

void Window::applyRumble() {
  const bool focused = (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_INPUT_FOCUS) != 0;   // a window nobody looks at (hidden, behind another) never vibrates the controller
  impl_->sender.post(focused ? impl_->wanted : RumbleLevels{});   // only a change is sent, and by the sender's thread: the tick does not wait for the platform
}

}  // namespace kamata::host::live
