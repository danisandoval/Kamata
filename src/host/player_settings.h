#pragma once
// The player's settings that kamata.ini holds (ours, the portable launch: docs/status/k8/portable-launch.md 2), as values: what a run played by hand takes where the command line gives nothing
// (`parseRaceOptions`), and the files every run uses. How the file reads and what a fresh one says is host/settings_schema.h; the file itself host/settings_file.h.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "host/frame_latency_choice.h"
#include "host/full_screen_mode.h"
#include "host/pad_layout.h"
#include "host/rate_choice.h"
#include "host/view_choices.h"
#include "render/frontend/settings.h"

namespace kamata::host {

// The anti-aliasing a setting's or a switch's word names ("taa", "dlaa", "fsr"), none for any other word; and the word of one.
inline std::optional<render::AntiAliasing> antiAliasingNamed(std::string_view word) {
  if (word == "taa") return render::AntiAliasing::Taa;
  if (word == "dlaa") return render::AntiAliasing::Dlaa;
  if (word == "fsr") return render::AntiAliasing::Fsr;
  return std::nullopt;
}
inline const char* antiAliasingName(render::AntiAliasing aa) { return aa == render::AntiAliasing::Dlaa ? "dlaa" : aa == render::AntiAliasing::Fsr ? "fsr" : "taa"; }

// The lighting a setting's word names ("game", "rt"), none for any other word; and the word of one.
inline std::optional<render::Lighting> lightingNamed(std::string_view word) {
  if (word == "game") return render::Lighting::Game;
  if (word == "rt") return render::Lighting::Rt;
  return std::nullopt;
}
inline const char* lightingName(render::Lighting lighting) { return lighting == render::Lighting::Rt ? "rt" : "game"; }

// The defaults a run has with no ini and no switch: the one place they are written (`RaceOptions` and `PlayerSettings` both start from them).
inline constexpr unsigned kDefaultThreads = 8;
// kamata.ini's `threads = auto` (owner playtest 9): as many threads as the processor runs at once (`hardware`, std::thread::hardware_concurrency: 0 when it cannot tell, then `kDefaultThreads`), at most
// `kMaxAutomaticThreads` (the load's painting gains little past it, and the menus' and the sound's threads run beside it).
inline constexpr unsigned kAutomaticThreads = 0, kMaxAutomaticThreads = 8;
constexpr unsigned automaticThreads(unsigned hardware) { return hardware == 0 ? kDefaultThreads : (hardware < kMaxAutomaticThreads ? hardware : kMaxAutomaticThreads); }
inline constexpr std::uint32_t kDefaultWindowWidth = 1280, kDefaultWindowHeight = 720;
inline constexpr bool kDefaultVrr = false, kDefaultSound = true, kDefaultRumble = true;

struct PlayerSettings {
  // [game]
  std::string disc;                     // the disc, UTF-8: a folder of its files or a CHD; relative to the ini's folder; empty: not set up yet (the first start asks)
  std::string career = "career.kcar";   // the career file, UTF-8, relative to the ini's folder
  // [display]
  bool fullScreen = true;
  FullScreenMode fullScreenMode;        // host/full_screen_mode.h: the desktop's mode, or the size the display is switched to in full screen
  std::uint32_t windowWidth = kDefaultWindowWidth, windowHeight = kDefaultWindowHeight;
  RateChoice rate = kDefaultRate;                 // host/rate_choice.h: the display's refresh, 60 to 1000 a second, or uncapped; as --rate
  bool vrr = kDefaultVrr;
  std::string adapter;                  // empty: the high-performance adapter (Windows' ranking)
  FrameLatencySetting frameLatency = FrameLatencySetting::Auto;   // auto: 2 under Wine or Proton and on the Mac (Metal), else 1 (host/frame_latency_choice.h)
  ViewChoices view;                    // what the race's picture shows beyond the game's: cars at their best detail, a longer draw distance (host/view_choices.h)
  bool extraChaseCamera = false;       // the view button's extra chase camera (ours): a chase camera farther back after the game's; part of the race (its recording keeps it), so not a `ViewChoices`
  // [graphics] (K9: ray tracing and the anti-aliasing; a run nobody plays has them off whatever they say: host/apply_settings.h)
  bool rayShadows = false;
  bool rayReflections = false;
  bool textureFiltering = true;         // texture_filtering: the world's textures at 16x anisotropic filtering over full mip chains (on for the player; a run nobody plays has it off: host/apply_settings.h)
  bool textureCompression = true;       // texture_compression: the scenes' textures held as BC7 with an exact alpha, cached on disk (on for the player; a run nobody plays has it off, as above)
  render::AntiAliasing antiAliasing = render::AntiAliasing::Taa;
  bool temporal = true;                 // anti_aliasing = off: false, the picture the scene pass gives (no temporal resolve, no jitter: RaceOptions::temporal); `antiAliasing` is then Taa
  render::Lighting lighting = render::Lighting::Game;   // RT piece S: game, or the ray-traced look (it implies the ray-traced shadows)
  // [sound], [controls], [performance], [log]
  bool sound = kDefaultSound;
  bool rumble = kDefaultRumble;
  PadLayout padLayout = kDefaultPadLayout;   // the gamepads' layout: the game's, or analog pedals on the triggers
  unsigned threads = kAutomaticThreads;   // kAutomaticThreads: `automaticThreads` of this computer's processor (`applyPlayerSettings`)
  bool logFile = true;                 // a run with no terminal writes kamata.log
  // [kamata]
  bool settingsShown = false;          // the settings menu has been shown at the first start (nothing reads it yet: S2 of docs/SETTINGS_PLAN.md)
  bool checkUpdates = true;            // the launch asks GitHub for the latest release's number (host/update_check.h), and offers to update; a run nobody plays never does
  std::string updateNotified;          // the release the player was last asked about ("1.2.0"), written by the launch; empty: none
};

// The section and key the disc is written under by the first start.
inline constexpr std::string_view kDiscSection = "game", kDiscKey = "disc";

}  // namespace kamata::host
