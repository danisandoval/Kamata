// The music player's machine over made-up tracks and a scripted sound (music_room_machine.h; the oracle comparison is menu_music_room_trace): the track count's three lengths and their wraps, Circle only once the
// set-up ran, Start's repeat (the track's chain restarts the track, state 99), Up/Down's panel, Left/Right's change, and the way out (the goodbye cue, -98 then -99). Then the screen: its pool made at the first
// step, kept across visits, and the preview's reset.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "ui/menu/kit/ext/exe_tables.h"
#include "ui/menu/kit/menu_state.h"
#include "ui/menu/machine/menu_machine.h"
#include "ui/menu/machine/menu_screen.h"
#include "ui/menu/screens/music_room/music_room.h"
#include "ui/menu/screens/music_room/music_room_machine.h"

namespace {

using namespace kamata::ui::menu;
using namespace kamata::ui::menu::music_room;

int failures = 0;
#define CHECK(cond)                                                     \
  do {                                                                  \
    if (!(cond)) {                                                      \
      std::printf("menu_music_room_unit: FAILED %s (line %d)\n", #cond, __LINE__); \
      ++failures;                                                       \
    }                                                                   \
  } while (0)

// A sound that plays nothing: every speech and pair has ended, the stream is ready, the ramps are at 0. It keeps the calls a test asks about.
class ScriptedSound final : public MusicRoomSound {
 public:
  std::vector<std::string> calls;
  std::vector<std::int32_t> starts;   // 0x2A0A50's ids
  std::vector<std::int32_t> streams;  // 0x2A1118's streams
  std::int32_t rampNow = 0;
  bool speech = false;

  void rampTo(std::int32_t, std::int32_t, std::int32_t) override { calls.push_back("rampTo"); }
  void rampSet(std::int32_t, std::int32_t) override { calls.push_back("rampSet"); }
  std::int32_t rampLevel(std::int32_t) override { return rampNow; }
  std::int32_t optionLevel(std::int32_t) override { return 0x3FFF; }
  std::int32_t levelWord(std::int32_t) override { return 0x2000; }
  std::int32_t musicCeiling() override { return 0x3000; }
  std::int32_t startPair(std::int32_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t) override { calls.push_back("startPair"); return 7; }
  bool pairPlaying(std::int32_t) override { return false; }
  void stopPair() override { calls.push_back("stopPair"); }
  void stopGameSound() override { calls.push_back("stopGameSound"); }
  bool playing() override { return speech; }
  void soundStart(std::int32_t id, std::int32_t, std::int32_t) override { starts.push_back(id); }
  void musicStart(std::int32_t stream, bool) override { streams.push_back(stream); }
  bool musicReady() override { return true; }
  void musicGo() override { calls.push_back("musicGo"); }
  void musicStop() override { calls.push_back("musicStop"); }
  bool clipBufferHeld() override { return true; }
  void clipBufferTake(std::int32_t, std::int32_t) override {}
  void streamsSetUp(std::int32_t) override {}
  void reverbDepth(std::int32_t, std::int32_t, std::int32_t, std::int32_t) override {}
  void streamWait() override { calls.push_back("streamWait"); }
  void stopVoices(std::int32_t) override {}
  void releaseBanks(std::int32_t set) override { calls.push_back("releaseBanks" + std::to_string(set)); }
  std::int32_t random() override { return 12345; }

  bool called(const std::string& name) const {
    for (const std::string& c : calls)
      if (c == name) return true;
    return false;
  }
};

MusicRoomTracks madeTracks(std::int32_t countWord, std::int32_t duration) {
  MusicRoomTracks tracks;
  tracks.countWord = countWord;
  for (std::size_t i = 0; i < kMaxTracks; ++i) tracks.rows[i] = {static_cast<std::int32_t>(6 + i), static_cast<std::int32_t>(i), duration, 1, 0};
  return tracks;
}

// The executable's 30 initial words of the player (0x3343E8 onward) as the menu_music_room_trace test reads them from the user's file: the track and the track's state -1, the panel and the fade 1, the title's
// format at 0x334440; the rest 0. A test fixture: the product reads them from the image (`initialRoom`).
class InitialWords final : public kamata::ui::menu::kit::ext::exe::ExeReader {
 public:
  std::uint8_t byte(std::uint32_t) const override { return 0; }
  std::uint16_t half(std::uint32_t) const override { return 0; }
  float real(std::uint32_t) const override { return 0.0f; }
  std::uint32_t word(std::uint32_t address) const override {
    switch (address) {
      case 0x3343EC: return 0xFFFFFFFFu;   // track
      case 0x3343F0: return 1;             // panel
      case 0x334408: return 0xFFFFFFFFu;   // trackState
      case 0x334418: return 1;             // fading
      case 0x334440: return 0x22732522u;   // nameFormat
      default: return 0;
    }
  }
};
const InitialWords kInitialWords;

MusicRoom initialRoom() { return music_room::initialRoom(kInitialWords); }

// One tick as the screen makes it: the panel's fade, the drawing's steps, the machine.
std::int32_t tick(MusicRoom& room, std::uint16_t pad, const MusicRoomTracks& tracks, ScriptedSound& sound) {
  stepPanelFade(room);
  stepAfterDrawing(room);
  return stepMusicRoom(room, pad, tracks, sound);
}

// A visit as the preview's load leaves it, stepped until the first track plays (the set-up, the DJ's intro).
MusicRoom visitToFirstTrack(const MusicRoomTracks& tracks, ScriptedSound& sound) {
  MusicRoom room = initialRoom();
  prepareRoom(room);
  for (int i = 0; i < 400 && room.track < 0; ++i) tick(room, 0, tracks, sound);
  return room;
}

void trackCounts() {
  CHECK(trackCount(madeTracks(0, 100)) == 14 && trackCount(madeTracks(0xD, 100)) == 17 && trackCount(madeTracks(0xE, 100)) == 18);
  for (const std::int32_t word : {0, 0xD, 0xE}) {
    const MusicRoomTracks tracks = madeTracks(word, 100);
    const std::int32_t last = trackCount(tracks) - 1;
    CHECK(nextTrack(tracks, last) == 0 && nextTrack(tracks, 0) == 1);
    CHECK(previousTrack(tracks, 0) == last && previousTrack(tracks, last) == last - 1);
  }
}

void circleWaitsForTheSetUp() {
  const MusicRoomTracks tracks = madeTracks(0, 100);
  ScriptedSound sound;
  MusicRoom room = initialRoom();   // state 0: the preview's load has not run
  stepMusicRoom(room, kPadCircle, tracks, sound);
  CHECK(room.state != 6 && sound.starts.empty());
}

void padToggles() {
  const MusicRoomTracks tracks = madeTracks(0, 100);
  ScriptedSound sound;
  MusicRoom room = visitToFirstTrack(tracks, sound);
  CHECK(room.track == 0 && room.state == 5 && !sound.streams.empty() && sound.streams.back() == 6);
  CHECK(room.repeat == 0 && room.panel == 1);
  tick(room, kPadStart, tracks, sound);
  CHECK(room.repeat == 1);
  tick(room, kPadStart, tracks, sound);
  CHECK(room.repeat == 0);
  tick(room, 0x1000, tracks, sound);   // Up
  CHECK(room.panel == 0);
  tick(room, 0x4000, tracks, sound);   // Down
  CHECK(room.panel == 1);
  tick(room, music_room::kPadRight, tracks, sound);
  CHECK(room.track == 1 && room.state == 7 && sound.streams.back() == 7);
  tick(room, music_room::kPadLeft, tracks, sound);
  tick(room, music_room::kPadLeft, tracks, sound);
  CHECK(room.track == 13 && sound.streams.back() == 6 + 13);   // 0, then the wrap to the 14th track
}

void repeatRestartsTheTrack() {
  const MusicRoomTracks tracks = madeTracks(0, 30);
  ScriptedSound sound;
  MusicRoom room = visitToFirstTrack(tracks, sound);
  tick(room, kPadStart, tracks, sound);
  bool restarted = false;
  for (int i = 0; i < 600 && !restarted; ++i) {
    tick(room, 0, tracks, sound);
    restarted = room.trackState == 99;
  }
  CHECK(restarted && room.track == 0);
}

void circleLeaves() {
  const MusicRoomTracks tracks = madeTracks(0, 100);
  ScriptedSound sound;
  MusicRoom room = visitToFirstTrack(tracks, sound);
  sound.starts.clear();
  sound.speech = true;   // the goodbye plays
  CHECK(tick(room, kPadCircle, tracks, sound) == kAnswerLeaving);
  CHECK(room.state == 6 && room.track == -1 && sound.starts.size() == 1 && sound.starts[0] == 0x38);
  CHECK(tick(room, kPadCircle, tracks, sound) == kAnswerLeaving && sound.starts.size() == 1);   // Circle again while leaving: nothing
  sound.speech = false;
  std::int32_t previous = 0, answer = 0;
  int ticks = 0;
  for (; ticks < 50 && answer != kAnswerLeft; ++ticks) {
    previous = answer;
    answer = tick(room, 0, tracks, sound);
  }
  CHECK(answer == kAnswerLeft && previous == kAnswerLeaving);
  CHECK(sound.called("musicStop") && sound.called("streamWait") && sound.called("releaseBanks4"));
}

void hiddenPanelDropsBackdrop() {
  struct Silent final : MenuServices {
    std::int32_t sound(Site, SoundFn, std::span<const std::int32_t>) override { return 0; }
    std::uint32_t random(Site) override { return 0; }
  } services;
  kit::ext::exe::ExeTables exe{};
  exe.image = &kInitialWords;
  KitTables tables{};
  tables.exe = &exe;
  CallRecorder recorder;
  kamata::career::Record record{};
  kamata::view::MenuCallFrame frame;
  MenuContext context{frame, services, tables, recorder, record};
  MenuState state{};
  MenuPads pads{};
  MenuKit kit(state, pads, context);
  const auto row = static_cast<std::size_t>(findScreenByName("music_room"));
  MusicRoomPool pool{};
  pool.made = 1;
  pool.room.top = 10;   // already running, the first tick would restore the panel
  pool.room.shown = 1;
  pool.room.panel = 0;
  pool.room.panelFade = 2;
  pool.room.panelStep = -1;
  writePool(state, row, pool);
  stepMusicRoomScreen(kit, row);
  CHECK(!frame.calls.empty());   // the last visible tick of the fade
  frame.clear();
  recorder.reset();
  stepMusicRoomScreen(kit, row);
  CHECK(frame.calls.empty());
  CHECK(readPool<MusicRoomPool>(state, row).room.grid == 2);
  pads.pad[0].pressed = 0x1000;
  stepMusicRoomScreen(kit, row);   // Up takes effect after drawing
  pads.pad[0].pressed = 0;
  stepMusicRoomScreen(kit, row);
  CHECK(!frame.calls.empty());
}

void screenPoolPersists() {
  MenuState state{};
  const int found = findScreenByName("music_room");
  CHECK(found >= 0);
  if (found < 0) return;
  const std::size_t row = static_cast<std::size_t>(found);
  CHECK(screenRegistry()[row].kind == ScreenKind::RaceSide);
  prepareVisit(state, row, kInitialWords);
  MusicRoomPool pool = readPool<MusicRoomPool>(state, row);
  CHECK(pool.made == 1 && pool.room.state == 3 && pool.room.repeat == 0 && pool.room.track == -1 && pool.room.nameFormat == 0x22732522u);
  pool.room.cueCount = 5;   // a visit's count stays for the next
  pool.room.repeat = 1;
  writePool(state, row, pool);
  prepareVisit(state, row, kInitialWords);
  pool = readPool<MusicRoomPool>(state, row);
  CHECK(pool.room.cueCount == 5 && pool.room.repeat == 0);
}

}  // namespace

int main() {
  trackCounts();
  circleWaitsForTheSetUp();
  padToggles();
  repeatRestartsTheTrack();
  circleLeaves();
  hiddenPanelDropsBackdrop();
  screenPoolPersists();
  if (failures != 0) return 1;
  std::printf("menu_music_room_unit: all checks passed\n");
  return 0;
}
