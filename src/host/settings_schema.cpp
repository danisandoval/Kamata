#include "host/settings_schema.h"

#include <cstdlib>
#include <string_view>

#include "host/rate_choice.h"

namespace kamata::host {

namespace {

bool readBool(const std::string& text, bool& out) {
  const std::string v = lowerAscii(text);
  if (v == "true" || v == "1" || v == "yes" || v == "on") out = true;
  else if (v == "false" || v == "0" || v == "no" || v == "off") out = false;
  else return false;
  return true;
}

bool readCount(const std::string& text, std::uint64_t& out) {
  char* end = nullptr;
  const unsigned long long v = std::strtoull(text.c_str(), &end, 10);
  if (text.empty() || text[0] == '-' || end != text.c_str() + text.size()) return false;
  out = v;
  return true;
}

// A size written WIDTHxHEIGHT, each 1 to 16384 (window_size, fullscreen_resolution).
bool readSize(const std::string& text, std::uint32_t& width, std::uint32_t& height) {
  const std::size_t x = lowerAscii(text).find('x');
  std::uint64_t w = 0, h = 0;
  if (x == std::string::npos || !readCount(text.substr(0, x), w) || !readCount(text.substr(x + 1), h) || w == 0 || h == 0 || w > 16384 || h > 16384) return false;
  width = static_cast<std::uint32_t>(w);
  height = static_cast<std::uint32_t>(h);
  return true;
}

// One key: where it lives, how its value reads into the settings (false with `why` set: it does not), and the lines a fresh file shows for it.
struct Key {
  std::string_view section, key;
  bool (*read)(const std::string&, PlayerSettings&, std::string&);
  std::string_view comment;        // the comment lines above it (each starts with "; ")
  std::string_view defaultValue;   // as written in a fresh file
};

// Two [graphics] keys, apart so that `keys()` stays short.
Key lightingKey() {
  return {"graphics", "lighting",
          [](const std::string& v, PlayerSettings& s, std::string& why) {
            why = "lighting is game or rt";
            const auto lighting = lightingNamed(lowerAscii(v));
            if (!lighting) return false;
            s.lighting = *lighting;
            return true;
          },
          "; game: the game's own lighting. rt: the ray-traced look (needs a graphics card with ray queries, else game is used; it turns the ray-traced sun shadows on; changes at the next race) (--rt-lighting and --no-rt-lighting win over it).", "game"};
}

Key antiAliasingKey() {
  return {"graphics", "anti_aliasing",
          [](const std::string& v, PlayerSettings& s, std::string& why) {
            why = "anti_aliasing is off, taa, dlaa or fsr";
            const std::string word = lowerAscii(v);
            if (word == "off") {
              s.antiAliasing = render::AntiAliasing::Taa;
              s.temporal = false;
              return true;
            }
            const auto aa = antiAliasingNamed(word);
            if (!aa) return false;
            s.antiAliasing = *aa;
            s.temporal = true;
            return true;
          },
          "; off: none (the sharpest picture, with jagged edges; the ray-traced effects may look noisier); taa: Kamata's own temporal anti-aliasing; dlaa (NVIDIA RTX cards) or fsr (any card): the vendor's,\n"
          "; at the picture's own size (--anti-aliasing, --taa and --no-taa win over it).", "taa"};
}

// The [display] key of the full-screen mode, apart so that `keys()` stays short.
Key fullScreenModeKey() {
  return {"display", "fullscreen_resolution",
          [](const std::string& v, PlayerSettings& s, std::string& why) {
            why = "fullscreen_resolution is desktop or WIDTHxHEIGHT, each 1 to 16384 (for example 1920x1080)";
            if (lowerAscii(v) == kDesktopFullScreenMode) {
              s.fullScreenMode = {};
              return true;
            }
            FullScreenMode mode;
            if (!readSize(v, mode.width, mode.height)) return false;
            s.fullScreenMode = mode;
            return true;
          },
          "; desktop: full screen covers the display at the desktop's resolution, as Windows has it (nothing is switched). WIDTHxHEIGHT (for example 1920x1080): the display is\n"
          "; switched to that resolution while the game is full screen, at the desktop's refresh rate (the nearest mode the display has, the same size or the next larger; the log names it).",
          kDesktopFullScreenMode};
}

// The two [graphics] keys of the textures, apart so that `keys()` stays short.
Key textureFilteringKey() {
  return {"graphics", "texture_filtering", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "texture_filtering is off or on"; return readBool(v, s.textureFiltering); },
          "; on: the world's textures (the course, the sky and the cars) are read with 16x anisotropic filtering over full mipmaps, so that they stay sharp at a distance and along the road (changes at the next race; the HUD and the menus are not touched).\n"
          "; Off: the game's own texture filtering. (--texture-filtering on and --texture-filtering off win over it.)", "on"};
}

Key textureCompressionKey() {
  return {"graphics", "texture_compression", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "texture_compression is off or on"; return readBool(v, s.textureCompression); },
          "; on: the textures of the races, the menus' 3D scenes and the opening are held compressed on the graphics card (BC7, with their transparency kept exact), about half the video memory;\n"
          "; they are compressed on the graphics card at each load, which makes it up to a second longer (changes at the next race). Off: as the game's files have them.\n"
          "; (--texture-compression on and --texture-compression off win over it.)", "on"};
}

const std::vector<Key>& keys() {
  static const std::vector<Key> table = {
      {"game", "disc", [](const std::string& v, PlayerSettings& s, std::string&) { s.disc = v; return true; },
       "; The game's files: a folder of your disc's files or a CHD. Empty: not set up yet; the first start asks for your\n"
       "; Ridge Racer V (USA) CHD, unpacks it into the folder \"disc\" beside kamata.exe and writes disc = disc here.\n"
       "; A relative path is from this file's folder. KAMATA_DISC_FOLDER, KAMATA_DISC_CHD and --disc win over it.",
       ""},
      {"game", "career", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "the career file needs a name"; s.career = v; return !v.empty(); },
       "; Your career (the saves), relative to this file's folder unless a full path is given.", "career.kcar"},
      {"display", "fullscreen", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "fullscreen is true or false"; return readBool(v, s.fullScreen); },
       "; true: the game covers the display (borderless); false: a window of window_size. Alt+Enter or F11 switches while it runs.\n"
       "; --fullscreen, --windowed and --size win over it.",
       "true"},
      fullScreenModeKey(),
      {"display", "window_size",
       [](const std::string& v, PlayerSettings& s, std::string& why) {
         why = "window_size is WIDTHxHEIGHT, each 1 to 16384 (for example 1280x720)";
         return readSize(v, s.windowWidth, s.windowHeight);
       },
       "; The window's size when fullscreen is false (--size wins over it).", "1280x720"},
      {"display", "rate",
       [](const std::string& v, PlayerSettings& s, std::string& why) {
         why = "rate is " + std::string(kRateProblem);
         return readRate(v, s.rate);
       },
       "; Pictures a second: 0 follows the display's refresh; 60 to 1000 is that many on Kamata's own clock; uncapped draws as fast as the computer goes, with tearing (it needs a system that allows\n"
       "; tearing, else the display's refresh is used). The game runs at 60 ticks a second whatever you choose. --rate wins over it; --rate 0 sets it back.", "0"},
      {"display", "vrr", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "vrr is true or false"; return readBool(v, s.vrr); },
       "; true for a variable-refresh (G-Sync, FreeSync) display: pictures come as fast as the machine draws them, capped at 97 % of the display's top rate so that it stays in its variable-refresh range (--vrr and --no-vrr win over it).", "false"},
      {"display", "adapter", [](const std::string& v, PlayerSettings& s, std::string&) { s.adapter = v; return true; },
       "; The graphics adapter, by its number or part of its name; empty: the best graphics card that can run Kamata, as Windows ranks them; `adapter = Intel` (or its number) picks a specific card, for example the integrated one to save battery (--adapter wins over it; --adapter \"\" is the empty value).", ""},
      {"display", "frame_latency",
       [](const std::string& v, PlayerSettings& s, std::string& why) {
         why = "frame_latency is auto, 1 or 2";
         const auto setting = frameLatencySettingNamed(lowerAscii(v));
         if (!setting) return false;
         s.frameLatency = *setting;
         return true;
       },
       "; How many pictures the computer may prepare ahead of the display. auto: 2 under Proton or Wine (the Steam Deck), 1 on Windows. 1: the lowest input latency, the processor waits for the graphics card.\n"
       "; 2: smoother on the Steam Deck, whose graphics clock idles between pictures, at up to one picture more input latency (--frame-latency wins over it).", "auto"},
      {"display", "draw_distance",
       [](const std::string& v, PlayerSettings& s, std::string& why) {
         why = "draw_distance is 0 (the game's) to 16";
         std::uint64_t n = 0;
         if (!readCount(v, n) || n > kMaxDrawDistance) return false;
         s.view.drawDistance = static_cast<unsigned>(n);
         return true;
       },
       "; How far the course is drawn, so that its buildings and trees do not appear as you come to them. 0: the game's own (it draws what it listed for the section you are in). 1 to 16: the lists of that many sections on each side of yours are drawn too; more costs more time to draw (--draw-distance N wins over it).", "0"},
      {"display", "extra_chase_camera", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "extra_chase_camera is true or false"; return readBool(v, s.extraChaseCamera); },
       "; true: the race's view button has a third camera, the chase camera from farther back: view from the car, chase camera, far chase camera, view from the car. false: the game's two (changes at the next race;\n"
       "; --extra-chase-camera and --no-extra-chase-camera win over it).", "false"},
      textureFilteringKey(), textureCompressionKey(),
      {"graphics", "ray_shadows", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "ray_shadows is off or on"; return readBool(v, s.rayShadows); },
       "; on: ray-traced sun shadows (needs a graphics card with ray queries; changes at the next race). Off: the game's own shadows alone. (--ray-shadows and --no-ray-shadows win over it.)", "off"},
      {"graphics", "ray_reflections", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "ray_reflections is off or on"; return readBool(v, s.rayReflections); },
       "; on: ray-traced reflections on the cars and the scenery (needs a graphics card with ray queries; changes at the next race). Off: the game's own reflections alone. (--ray-reflections and --no-ray-reflections win over it.)", "off"},
      lightingKey(),
      antiAliasingKey(),
      {"sound", "sound",[](const std::string& v, PlayerSettings& s, std::string& why) { why = "sound is true or false"; return readBool(v, s.sound); },
       "; false: no sound device is opened (--sound and --no-sound win over it).", "true"},
      {"controls", "rumble", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "rumble is true or false"; return readBool(v, s.rumble); },
       "; false: the controller never vibrates (--rumble and --no-rumble win over it).", "true"},
      {"controls", "pad_layout",
       [](const std::string& v, PlayerSettings& s, std::string& why) {
         why = "pad_layout is game or analog";
         const auto layout = padLayoutNamed(v);
         if (!layout) return false;
         s.padLayout = *layout;
         return true;
       },
       "; game: a gamepad as the game's DualShock (Cross and Square the pedals, L2 and R2 look back, Triangle the view in a race and back in the menus); analog: the triggers are analog pedals (R2 the throttle, L2 the brake) and Circle looks back (--pad-layout wins over it).",
       "game"},
      {"performance", "threads",
       [](const std::string& v, PlayerSettings& s, std::string& why) {
         why = "threads is auto or a count from 1 to 64";
         if (lowerAscii(v) == "auto") {
           s.threads = kAutomaticThreads;
           return true;
         }
         std::uint64_t n = 0;
         if (!readCount(v, n) || n == 0 || n > 64) return false;
         s.threads = static_cast<unsigned>(n);
         return true;
       },
       "; The threads that load a race and the menus. auto: as many as this computer's processor runs at once, at most 8; or a count from 1 to 64 (--threads wins over it).", "auto"},
      {"log", "log_file", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "log_file is true or false"; return readBool(v, s.logFile); },
       "; true: Kamata started with no terminal writes what it says to kamata.log beside this file (the last run's is kamata.prev.log).", "true"},
      {"kamata", "settings_shown", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "settings_shown is true or false"; return readBool(v, s.settingsShown); },
       "; true once the settings menu (Select, or F1) has been shown at the first start; set it to false to see it again at the next start.", "false"},
      {"kamata", "check_updates", [](const std::string& v, PlayerSettings& s, std::string& why) { why = "check_updates is true or false"; return readBool(v, s.checkUpdates); },
       "; true: at the start Kamata asks GitHub for the number of the latest release and, when it is newer than this one, asks once whether to update (it downloads the new version from GitHub only if you say yes) or, where it cannot update itself, whether to open the download page.\n"
       "; false: no connection is made. The environment variable KAMATA_NO_UPDATE_CHECK (any text) also turns it off.", "true"},
      {"kamata", "update_notified", [](const std::string& v, PlayerSettings& s, std::string&) { s.updateNotified = v; return true; },
       "; The release you were last asked about (written by Kamata); you are asked again only for a later one. Empty: none.", ""},
  };
  return table;
}

}  // namespace

std::vector<SchemaKey> schemaKeys() {
  std::vector<SchemaKey> out;
  for (const Key& key : keys()) out.push_back({key.section, key.key, key.defaultValue});
  return out;
}

bool readSettingValue(std::string_view section, std::string_view key, const std::string& value, PlayerSettings& into, std::string& why) {
  for (const Key& known : keys()) {
    if (known.section == section && known.key == key) return known.read(value, into, why);
  }
  why = "no setting [" + std::string(section) + "] " + std::string(key);
  return false;
}

SettingsRead readPlayerSettings(const IniDocument& doc) {
  SettingsRead out;
  for (const IniDocument::Entry& entry : doc.entries()) {
    const Key* known = nullptr;
    for (const Key& key : keys()) {
      if (key.section == entry.section && key.key == entry.key) known = &key;
    }
    if (known == nullptr) {
      out.warnings.push_back({entry.line, "no setting [" + entry.section + "] " + entry.key + ": it is ignored"});
      continue;
    }
    std::string why;
    if (!known->read(entry.value, out.settings, why)) out.problems.push_back({entry.line, why + ", not \"" + entry.value + "\""});
  }
  return out;
}

IniDocument repairedSettings(std::string_view text) {
  std::vector<IniProblem> notSettings;
  IniDocument doc = IniDocument::parse(text, notSettings);
  for (const IniProblem& line : notSettings) doc.commentOut(line.line);
  for (const IniDocument::Entry& entry : doc.entries()) {
    for (const Key& key : keys()) {
      if (key.section != entry.section || key.key != entry.key) continue;
      PlayerSettings scratch;
      std::string why;
      if (!key.read(entry.value, scratch, why)) doc.setValueAt(entry.line, key.defaultValue);   // that line, not the key's last one: a good duplicate keeps its value
    }
  }
  return doc;
}

std::vector<std::string> addMissingSettings(IniDocument& doc) {
  std::vector<std::string> added;
  for (const Key& key : keys()) {
    if (doc.value(key.section, key.key)) continue;
    doc.set(key.section, key.key, key.defaultValue, key.comment);
    added.push_back(std::string(key.key));
  }
  return added;
}

std::string defaultSettingsText() {
  std::string text =
      "; Kamata's settings. The settings menu (Select, or F1) changes these too; edit them by hand while Kamata is closed. A line you delete takes its default again.\n"
      "; A command-line switch wins over the setting it names. Lines starting with ; are comments.\n";
  std::string_view section;
  for (const Key& key : keys()) {
    if (key.section != section) {
      section = key.section;
      text += "\n[" + std::string(section) + "]\n";
    }
    text += std::string(key.comment) + "\n" + std::string(key.key) + " = " + std::string(key.defaultValue) + "\n";
  }
  return text;
}

}  // namespace kamata::host
