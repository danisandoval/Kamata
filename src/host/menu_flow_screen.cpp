#include "host/menu_flow_screen.h"

#include "ui/menu/kit/ext/turntable.h"

#include <algorithm>
#include <cstdio>
#include <utility>

#include "career/rules/options.h"
#include "core/race_mode.h"
#include "host/menu_live_pads.h"
#include "host/menu_pad_words.h"
#include "host/menu_sound.h"
#include "host/record_sound_steps.h"
#include "host/record_team_name.h"
#include "ui/loading/loading_look.h"
#include "ui/menu/kit/menu_pads.h"
#include "ui/menu/screens/vs_entry/vs_entry.h"
#include "ui/menu/machine/menu_screen.h"
#include "ui/menu/screens/music_player/music_player.h"
#include "ui/menu/screens/music_room/music_room.h"
#include "ui/menu/screens/runner_grand_prix/runner_grand_prix.h"
#include "ui/menu/screens/select_course/select_course.h"
namespace kamata::host {

namespace {

constexpr std::uint32_t kMenusHandler = 0x50001;   // the flow's handler word while a menu is the handler (D1345: the hint strip reads it)
constexpr std::uint32_t kResultsHandler = 0x20002;   // the race's results handler (`0x212DA8`, K8 H4)
constexpr std::uint32_t kChancesAddress = 0x1E2D140, kRecordPrefixAddress = 0x1E2D100, kChancesAtRaceStart = 3;   // the runner's state 6
constexpr std::uint32_t kLettersHandle = 1;         // the 3D letters' model is the builder's art (D1542): any non-zero handle, as the pause's
constexpr std::uint32_t kMenusFirstTickGroup = 0;   // the block's group on the menus' first tick (`0x24D668`, the machine's `kGroupFirstTick`)

// The pad record's connection and identification words as the reference machine has them in every walk (K8 U4, register D1677): port 0 a connected digital pad (+0x10 is 4, +0x0C is 0x6E: the options open its
// controller page), port 1 no pad (+0x10 is -1: the options dim its item and refuse its page).
// A gamepad (type 2) is the DualShock 2 in its analog mode (+0x10 is 6, as the oracle's second pad in the VS probe).
constexpr std::uint32_t kConnectedDigitalPad = 4, kConnectedAnalogPad = 6, kNoPad = 0xFFFFFFFFu, kDigitalPadId = 0x6E;

ui::menu::MenuPad padOf(const flow::PadWords& w, std::size_t port) {
  ui::menu::MenuPad pad = menuPadOf(w);
  pad.mode = port == 0 ? (pad.controllerType == 0 ? kConnectedDigitalPad : kConnectedAnalogPad) : kNoPad;
  pad.id = port == 0 ? kDigitalPadId : 0;
  return pad;
}

const char* nameOfScreen(std::uint32_t group, std::uint32_t screen) {
  const int row = ui::menu::findScreen(group, screen);
  return row >= 0 ? ui::menu::screenRegistry()[static_cast<std::size_t>(row)].name : "?";
}

// A text call of the overlay: font 3, white, opaque, at chip coordinates; the string goes into the frame's pool.
void overlayText(view::MenuCallFrame& frame, int x, int y, const std::string& text, std::uint16_t index) {
  const std::uint32_t at = static_cast<std::uint32_t>(frame.textPool.size());
  frame.textPool.insert(frame.textPool.end(), text.begin(), text.end());
  frame.textPool.push_back('\0');
  view::MenuCall call;
  call.primitive = view::MenuPrimitive::Text;
  call.intCount = 5;
  call.site = 0x00F00000;   // not a site of the game
  call.index = index;
  call.ints = {3u, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), view::text_ref::runtime(at), 0x80FFFFFFu, 0, 0, 0};
  frame.calls.push_back(call);
}

}  // namespace

MenuFlowScreen::MenuFlowScreen(Parts parts) : parts_(std::move(parts)), state_(std::make_unique<ui::menu::MenuState>()), record_(parts_.record), quiet_(parts_.quiet) {
  services_.quiet(parts_.quiet);
  services_.useSound(parts_.sound);
  services_.useHeapMark(parts_.heapMark);
  if (parts_.demos != nullptr) {   // the music player's preview is the attract's source's
    preview_.emplace(*parts_.demos, parts_.sound);
    services_.useRaceLoad([this] { return pollPreview(); });
  }
  // K8: `--screen` naming one of the ending's handlers (an attract-list screen, not the dispatcher's) leaves the menus for the ending at their first tick, as the Grand Prix runner does when the career is complete.
  if (ui::menu::isEndingScreen(parts_.screen)) {
    endingFirst_ = true;
    parts_.screen.clear();
  }
  if (parts_.browse || !parts_.screen.empty()) {
    browser_.emplace();
    if (!parts_.screen.empty() && !browser_->choose(parts_.screen)) note("--screen " + parts_.screen + ": no screen of that name is reached by the dispatcher; the main menu starts");
  }
  picture_.layers = parts_.layers;
  picture_.frame = &frame_;
  livePads_ = menuLivePadConfig();
  if (parts_.textBank != nullptr) parts_.textBank->follow(&state_->kit.layoutBlock);   // the information line reads the section the machine last installed
}

void MenuFlowScreen::note(const std::string& line) {
  if (!quiet_) std::fprintf(stderr, "menus: %s\n", line.c_str());
}

void MenuFlowScreen::reset() {
  *state_ = ui::menu::makeMenuStart();
  const std::size_t n = std::min(parts_.colours.size(), state_->kit.colours.size());
  for (std::size_t i = 0; i < n; ++i) state_->kit.colours[i] = parts_.colours[i];
  services_.forgetLoaded();
}

// The menus' first tick (`0x24D668`, the machine's `resetCareer`) leaves the record the game's boot makes: the first difficulty's defaults over a zero record, the default options, no awards. A run started from a loaded
// career (`--save`) means "the player loaded this career", so the loaded record goes back over it, every byte (D1758: the difficulty read EASY after a save), and its options reach the sound as a load's would (D1881).
// The first tick's own sound calls (the default levels) were made before this, in the same tick, so these win. `held` is the record before the rebuild: `--save`'s at the start, then the session's, so a
// later first tick (after a race, after an unported screen) keeps what the player did since.
void MenuFlowScreen::putLoadedRecord(const career::Record& held) {
  record_ = held;
  // The game's Load also hands the career's two controller configurations to the live set-up, so a saved controller choice is what the page starts from and what the races play with. A career with no configuration
  // (all zero: a record that never held one) leaves the live set-up as it is.
  const bool holdsConfig = std::any_of(record_.pad_config.begin(), record_.pad_config.end(), [](const career::PadConfig& c) { return std::any_of(c.begin(), c.end(), [](std::uint8_t b) { return b != 0; }); });
  if (holdsConfig)
    for (std::size_t port = 0; port < record_.pad_config.size(); ++port) std::copy(record_.pad_config[port].begin(), record_.pad_config[port].end(), livePads_.begin() + port * core::kPadSetupRecordBytes);
  if (parts_.sound == nullptr) return;
  const career::AppliedOptions options = career::applied_options(record_);
  const core::LiveSoundSteps steps = soundStepsOf(record_);   // (a byte of a corrupt save past the tables is the last step here as in the races)
  parts_.sound->setOptionLevel(0, steps[0]);
  parts_.sound->setOptionLevel(1, steps[1]);
  parts_.sound->setOptionLevel(2, steps[2]);
  parts_.sound->setStereo(options.stereo);
}

void MenuFlowScreen::enterBrowsed(int row) {
  if (row < 0) return;
  const ui::menu::ScreenEntry& entry = ui::menu::screenRegistry()[static_cast<std::size_t>(row)];
  reset();
  state_->block[ui::menu::word::kGroup] = entry.group;
  state_->block[ui::menu::word::kScreen] = entry.screen;
  state_->block[ui::menu::word::kState] = 0;   // the entry values: state 0 over the chosen record
  state_->block[ui::menu::word::kPrelude] = entry.entryPrelude;   // and the prelude the game's way in leaves (the carousel's screens: the profile strip and the information line)
  unportedTicks_ = 0;
  unportedName_.clear();
}

flow::ScreenStatus MenuFlowScreen::step(const flow::ScreenInput& input, flow::ScreenContext& context) {
  // A new entry is a tick that does not follow the screen's last one (the flow keeps `entered` for the whole stay, so it cannot be read on every tick). From the title (or the first tick) the menus start again; from a
  // race, the ending or a failed load they go on where they were.
  const bool entry = !started_ || context.tick != lastTick_ + 1;
  lastTick_ = context.tick;
  loadingShown_ = false;   // (a step that returns early shows the menus' layer, never a stale loading frame)
  if (entry) {
    const bool fromRace = started_ && (context.entered == flow::ScreenExit::Finished || context.entered == flow::ScreenExit::RoundFinished || context.entered == flow::ScreenExit::Left ||
                                       context.entered == flow::ScreenExit::Restart || context.entered == flow::ScreenExit::Replay);
    afterRace_ = fromRace;
    if (context.entered == flow::ScreenExit::MusicPlayer) endMusicPlayer();
    if (!started_ || context.entered == flow::ScreenExit::Menus) {
      reset();
      started_ = true;
      firstScreenEntered_ = false;
      chosenRace_.reset();
      chosenChoice_.reset();
    }
  }
  // Every entry (from the title, a race, the ending or a failed load) starts the sound again as the set-up leaves it: the race start stops the music and the menus' first tick stops it again (0x217678, 0x24C838 state 4).
  // Never inside a tick: the sound's state is swapped only here, before `beginTick`.
  // The loader's sound set-up (`0x29A580`, called by `0x24C838` once the sound data is in) then sets the reverb's depth.
  if (entry && parts_.sound != nullptr) {
    parts_.sound->restart();
    setScreenReverbDepth(*parts_.sound, kMenusReverbDepth);
  }
  if (endingFirst_) {   // `--screen ending_*`: once, before any menu tick
    endingFirst_ = false;
    exit_ = flow::ScreenExit::Ending;
    return flow::ScreenStatus::Done;
  }
  if (browser_ && !firstScreenEntered_) {
    firstScreenEntered_ = true;
    if (browser_->chosenAny()) enterBrowsed(browser_->row());
  }
  bool run = true;
  const std::optional<ControlState>* controls = parts_.controls != nullptr ? &parts_.controls->controls() : nullptr;
  if (parts_.browse && browser_ && controls != nullptr && controls->has_value()) {
    const MenuBrowser::Decision decision = browser_->update((*controls)->browser);
    if (decision.enter) enterBrowsed(browser_->row());
    run = decision.run;
  }
  flow::ScreenStatus status = flow::ScreenStatus::Running;
  if (parts_.sound != nullptr) {   // the race's order in a tick: the streams' callbacks and the flush first, the menu's calls, then the block (below); a held browser tick has its block too
    parts_.sound->bind(&context.random);
    parts_.sound->beginTick();
  }
  if (run) {
    exit_ = flow::ScreenExit::Next;
    ui::menu::MenuPads pads;
    for (std::size_t port = 0; port < 2; ++port) pads.pad[port] = padOf(input.pads[port], port);
    writeInputs();
    services_.bind(&context.random);
    services_.startTick();
    parts_.tables.bindPool(&frame_.textPool);
    // The one career file is the card in both ports (`storePort1`: the VS players' load of player 2 reads port 1).
    ui::menu::MenuContext menu{frame_, services_, parts_.tables.kit(), calls_, record_, parts_.store, &livePads_, parts_.store};
    const std::uint32_t frameScreen = state_->block[ui::menu::word::kGroup] << 16 | state_->block[ui::menu::word::kScreen];   // the screen this tick's frame is of: the step may enter another
    const bool firstTick = state_->block[ui::menu::word::kGroup] == kMenusFirstTickGroup;
    std::optional<career::Record> held;   // the career before the first tick's rebuild: `--save`'s at the run's start, the session's (a race's odometer, a sound page's levels, a save) on a later first tick
    if (firstTick && parts_.recordLoaded) held = record_;
    const ui::menu::MenuResult result = ui::menu::stepMenu(*state_, pads, menu);
    if (held) putLoadedRecord(*held);
    if (parts_.demos != nullptr) parts_.demos->useSoundSteps(soundStepsOf(record_));   // (the game's volume bytes are global: the demos that follow play at what the page and the loaded career left)
    parts_.tables.bindPool(nullptr);
    services_.bind(nullptr);
    if (parts_.layers != nullptr) {
      parts_.layers->setLoaded(services_.loadedEntries(), services_.loadedVersion());
      parts_.layers->observe(frame_, frameScreen);   // the tick's shifts, for the next tick's easing (K8 R4, D1448)
    }
    ++ticks_;
    if (parts_.logStates) {
      namespace w = ui::menu::word;
      const std::array<std::uint32_t, 6> now{state_->block[w::kGroup], state_->block[w::kScreen], state_->block[w::kState], state_->block[w::kSubMode], state_->block[w::kSelH], state_->block[w::kSelV]};
      if (now != lastLogged_) {
        lastLogged_ = now;
        std::fprintf(stderr, "menus: tick %llu (flow %llu): %s group %u screen %u state %u sub %d selection %d,%d\n", static_cast<unsigned long long>(ticks_ - 1), static_cast<unsigned long long>(context.tick),
                     nameOfScreen(now[0], now[1]), static_cast<unsigned>(now[0]), static_cast<unsigned>(now[1]), static_cast<unsigned>(now[2]), static_cast<int>(now[3]), static_cast<int>(now[4]), static_cast<int>(now[5]));
      }
    }
    status = finish(result);
    afterRace_ = false;
  }
  if (parts_.sound != nullptr) {
    if (status == flow::ScreenStatus::Done) parts_.sound->stopAll();   // the menus end for a race, the title or the ending: the race builds its own sound (D711)
    parts_.sound->endTick();
    if (status == flow::ScreenStatus::Done) parts_.sound->finishBlock();   // the screen's leave: the last block is mixed before the race's sound writes the same ring (a failed block is the sound's failure, never thrown: `bind(nullptr)` always runs)
    parts_.sound->bind(nullptr);
  }
  makeOverlay();
  showLoading();
  return status;
}

void MenuFlowScreen::showLoading() {
  if (parts_.loading == nullptr) return;
  for (const view::MenuCall& c : frame_.calls) {
    const std::optional<std::uint32_t> counter = view::loading_draw::counterOf(c);
    if (!counter) continue;
    loadingFrame_ = view::LoadingFrame{};
    loadingFrame_.tick = *counter > 0 ? *counter - 1 : 0;   // the counter is 1 on the wait's first tick
    ui::fillLoadingPicture(loadingFrame_, *parts_.loading, *counter);
    loadingShown_ = true;
    break;   // (a screen draws it once a tick)
  }
}

flow::ScreenStatus MenuFlowScreen::finish(const ui::menu::MenuResult& result) {
  using ui::menu::MenuResultKind;
  switch (result.kind) {
    case MenuResultKind::Stay: return flow::ScreenStatus::Running;
    case MenuResultKind::RaceStart: {
      if (afterRace_) {   // the runner's state still says "start the race": the menus come back from a race on the tick the game would show the standings (not ported), so they start again at the main menu
        afterRace_ = false;
        note("the race is over; the Grand Prix's standings and next round are not ported: back to the main menu");
        reset();
        return flow::ScreenStatus::Running;
      }
      const MenuRaceChoice choice{result.payload[ui::menu::race_start::kCourse], result.payload[ui::menu::race_start::kTimeOfDay], result.payload[ui::menu::race_start::kClass],
                                  result.payload[ui::menu::race_start::kRound],  result.payload[ui::menu::race_start::kLaps],      result.payload[ui::menu::race_start::kReverse],
                                  result.payload[ui::menu::race_start::kCar],    result.payload[ui::menu::race_start::kNumber],
                                  static_cast<std::int32_t>(result.payload[ui::menu::race_start::kTrack]), result.payload[ui::menu::race_start::kMode],
                                  result.payload[ui::menu::race_start::kVariant]};
      // The VS menu's race (mode 6) is the VS machine's pool, not the runner's words: the rules and both players' cars (D2009).
      auto start = choice.mode == core::word(core::RaceMode::TwoPlayers)
                       ? raceStartOfVs(ui::menu::vsRaceChoice(*state_, parts_.tables.exe().carRows), record_, choice.track)
                       : raceStartOfMenus(choice, record_, parts_.tables.exe().carRows);
      if (!start.ok()) {   // a choice no race can have: said on the overlay and the log, and the main menu again, as an unported screen (the runner would ask for the same race every tick; the run never fails for a menu)
        refuseRace(start.error);
        return flow::ScreenStatus::Running;
      }
      chosenRace_ = start.value;
      chosenChoice_ = choice;
      if (parts_.races == nullptr) {
        if (!raceNoteDone_) note("a race was chosen (" + describeMenuRace(choice) + "); this run has no races to load, the menus go on");
        raceNoteDone_ = true;
        return flow::ScreenStatus::Running;
      }
      note("race chosen: " + describeMenuRace(choice));
      startRaceWords();
      parts_.races->usePadSetups(livePads_);   // what the controller pages left (K8 U4d)
      parts_.races->useSoundSteps(soundStepsOf(record_));   // and the sound page's volumes, which the race's sound reads in place (0x334380)
      parts_.races->useTeamName(teamNameOf(record_));   // and the team's name, which the lap and gain signs draw (issue #29)
      parts_.races->load(start.value);
      exit_ = flow::ScreenExit::RaceChosen;
      return flow::ScreenStatus::Done;
    }
    case MenuResultKind::Exit:
      if (result.code == ui::menu::kMenuExitBack) {
        exit_ = flow::ScreenExit::Back;
        return flow::ScreenStatus::Done;
      }
      if (result.code == ui::menu::kMenuExitEnding) {
        exit_ = flow::ScreenExit::Ending;
        return flow::ScreenStatus::Done;
      }
      if (result.code == ui::menu::kMenuExitMusicPlayer && preview_ && preview_->ready()) {   // the options' MUSIC PLAYER: its preview is in place, the flow's player follows
        exit_ = flow::ScreenExit::MusicPlayer;
        return flow::ScreenStatus::Done;
      }
      if (result.code == ui::menu::kMenuExitMusicPlayer) {   // with no player to run: the menus go on into the options' loading state, where the game returns from it
        if (preview_) {   // a preview that failed: dropped (and the music's level given back), so the next hand-off tries again
          endMusicPlayer();
          return flow::ScreenStatus::Running;
        }
        if (exitCodesSeen_.insert(result.code).second) note("the music player is not running in this run; back to the options menu");
        return flow::ScreenStatus::Running;
      }
      if (exitCodesSeen_.insert(result.code).second) note("the menus' exit code " + std::to_string(result.code) + " is not one the host knows; the menus go on");
      return flow::ScreenStatus::Running;
    case MenuResultKind::Unported: {
      ++unportedCount_;
      const std::uint32_t group = result.code, screen = result.payload[0], prelude = result.payload[1];
      char line[160];
      std::snprintf(line, sizeof line, "NOT PORTED: %s (group %u, screen %u%s)", nameOfScreen(group, screen), static_cast<unsigned>(group), static_cast<unsigned>(screen), prelude != 0 ? ", prelude word set" : "");
      unportedName_ = line;
      unportedTicks_ = 180;
      if (unportedSeen_.insert({group, screen, prelude}).second) note(unportedName_ + (parts_.browse ? "" : "; back to the main menu"));
      if (!parts_.browse) reset();   // the run never fails for a missing screen: the main menu again
      return flow::ScreenStatus::Running;
    }
  }
  return flow::ScreenStatus::Running;
}

// The words the game keeps outside the menu block that the host provides before each tick (docs/status/k8/k5.md "the host must", k4.md D1384): the flow's handler word, the layout handles (which section of the archive's
// layout entry a screen's `layoutBlock` installs: the text bank follows them), the hardware counter the runner's generator reseeds from, and the turntable's frame count.
void MenuFlowScreen::writeInputs() {
  namespace out = ui::menu::outside_word;
  auto& o = state_->outside;
  o[out::kFlowHandler] = kMenusHandler;
  o[out::kLayoutPage] = layoutHandle(kSectionPage);
  o[out::kLayoutIntro] = layoutHandle(kSectionIntro);
  o[out::kLayoutRunner] = layoutHandle(kSectionRunner);
  o[out::kLayoutDuel] = layoutHandle(kSectionDuel);
  o[out::kLayoutTimeAttack] = layoutHandle(kSectionTimeAttack);
  o[out::kLayoutFreeRun] = layoutHandle(kSectionFreeRun);
  o[out::kLayoutTrial99] = layoutHandle(kSectionTrial99);
  o[out::kLayoutEatIt] = layoutHandle(kSectionEatIt);
  o[out::kLayoutCarSelect] = layoutHandle(kSectionCarSelect);
  o[out::kLayoutOptions] = layoutHandle(kSectionOptions);
  o[out::kLayoutCard] = layoutHandle(kSectionCard);
  o[out::kLayoutGarage] = layoutHandle(kSectionGarage);
  o[out::kLayoutRecords] = layoutHandle(kSectionRecords);
  o[out::kLayoutFactory] = layoutHandle(kSectionFactory);
  o[out::kLayoutVs] = layoutHandle(kSectionVs);
  o[out::kGameRngSeed] = static_cast<std::uint32_t>(ticks_ * 0x4B0000u + ((ticks_ * 2654435761u) >> 12));   // a counter that moves a tick's worth of cycles a tick and is not a multiple of 65536 (D1422)
  o[out::kTurntableFrames] = turntableFrames();
}

// Playtest 4: the count the status report's turntable runs to, as the game's loads set it from the path they read: the screen says whose (`kit::ext::turntable::turntableCount`), the disc's paths give it. Without them,
// or for a model or an engine past them, the intro's 0x4B0 (this disc's car paths' count, the screen's input before playtest 4), said once.
std::uint32_t MenuFlowScreen::turntableFrames() {
  constexpr std::int32_t kIntroFrames = 0x4B0;
  const ui::menu::kit::ext::turntable::TurntableCount count = ui::menu::kit::ext::turntable::turntableCount(*state_, record_, parts_.tables.exe());
  const std::optional<std::int32_t> frames = parts_.turntableFrames != nullptr ? parts_.turntableFrames->of(count.engine, count.index) : std::nullopt;
  if (!frames && !turntableMissNoted_ && !parts_.quiet) {
    std::fprintf(stderr, "menus: no turntable frame count for %s %u: the status report runs to 0x4B0\n", count.engine ? "engine" : "car model", static_cast<unsigned>(count.index));
    turntableMissNoted_ = true;
  }
  return static_cast<std::uint32_t>(frames.value_or(kIntroFrames));
}

// The runner's states 6 and 8 (`0x2824B0`), which the flow's own wait replaces (the runner answers at state 5): the Grand Prix's chances (the halfword 0x1E2D140) are 3 for the race, and the block's state is 0xB with
// sub 0 when the race starts, which the results read (K8 H4, docs/status/k8/h4.md 1). The menus' tick after the race does not see these words before the results have run.
void MenuFlowScreen::startRaceWords() {
  namespace out = ui::menu::outside_word;
  std::uint32_t& chances = state_->outside[out::kRecordPrefix + (kChancesAddress - kRecordPrefixAddress) / 4];
  chances = (chances & 0xFFFF0000u) | kChancesAtRaceStart;
  state_->block[ui::menu::word::kState] = ui::menu::word::kRaceStartState;
  state_->block[ui::menu::word::kSubMode] = 0;
}

void MenuFlowScreen::putGrandPrixFinalRound() {
  namespace out = ui::menu::outside_word;
  constexpr std::uint32_t kFinalRound = 3;
  const auto setHalf = [&](std::size_t word, bool high, std::uint32_t value) {
    std::uint32_t& w = state_->outside[word];
    w = high ? (w & 0x0000FFFFu) | (value << 16) : (w & 0xFFFF0000u) | value;
  };
  record_.difficulty = 1;
  record_.gp_progress = 0;
  record_.gp_milestones = 2;
  putRecordClass(0);                                      // class 0
  setHalf(out::kGpRoundWord, false, 0);                  // the poke's word 0x1E2D14C is 0x30000: its low half is 0 ...
  setHalf(out::kGpRoundWord, true, kFinalRound);         // ... and its high half the last round
  state_->outside[out::kGpPlacesWord] = 0;               // the four rounds' places
  state_->outside[out::kGpPlacesWord + 1] = 0;
  startRaceWords();
}

void MenuFlowScreen::putRecordClass(std::uint32_t value) {
  std::uint32_t& w = state_->outside[ui::menu::outside_word::kGpClassWord];
  w = (w & 0x0000FFFFu) | (value << 16);   // the word 0x1E2D148's high half
}

void MenuFlowScreen::putSettledFades() {
  state_->kit.fadeIn = 0x80;
  state_->kit.fadeOut = 0;
}

void MenuFlowScreen::beginRaceSide() {
  state_->block[ui::menu::word::kState] = ui::menu::word::kRaceStartState;   // 0x250440
  state_->block[ui::menu::word::kSubMode] = 0;
  if (parts_.sound != nullptr) parts_.sound->restart();   // the results' cues play on the menus' sound: the race's sound renders nothing once its stage is closed
}

void MenuFlowScreen::takeQuitLeave(std::uint32_t state, std::uint32_t subMode, std::uint32_t leaveTo) {
  state_->block[ui::menu::word::kState] = state;
  state_->block[ui::menu::word::kSubMode] = subMode;
  state_->block[ui::menu::word::kLeaveTo] = leaveTo;
}

void MenuFlowScreen::endRaceSide() {
  if (parts_.sound != nullptr) parts_.sound->stopAll();
  if (parts_.textBank != nullptr) parts_.textBank->useMenus();   // K8 R7: the menus' layout blocks again
}

// One tick of the registry's screen `row` outside the dispatcher (a race-side screen, an attract-list handler): the sound bracket (`sound`, null for none), the pads, the inputs and the caller's own words
// (`words`, written after the inputs), the services and the kit, then the unbinds. The picture is the menus' frame again.
ui::menu::MenuResult MenuFlowScreen::runScreenTick(std::size_t row, const std::array<flow::PadWords, 2>& pads, flow::ScreenContext& context, MenuSound* sound, const std::function<void()>& words) {
  if (sound != nullptr) {
    sound->bind(&context.random);
    sound->beginTick();
  }
  ui::menu::MenuPads menuPads;
  for (std::size_t port = 0; port < 2; ++port) menuPads.pad[port] = padOf(pads[port], port);
  writeInputs();
  words();
  frame_.clear();
  calls_.reset();
  services_.bind(&context.random);
  services_.startTick();
  parts_.tables.bindPool(&frame_.textPool);
  ui::menu::MenuContext menu{frame_, services_, parts_.tables.kit(), calls_, record_, parts_.store, &livePads_, parts_.store};   // the one career file in both card ports
  ui::menu::MenuKit kit(*state_, menuPads, menu);
  const ui::menu::MenuResult result = ui::menu::screenRegistry()[row].step(kit, row);
  parts_.tables.bindPool(nullptr);
  services_.bind(nullptr);
  if (sound != nullptr) {
    sound->endTick();
    sound->bind(nullptr);
  }
  picture_.frame = &frame_;   // the menus' own picture is their frame again when they are next in front (no overlay is kept over such a tick)
  return result;
}

ui::menu::MenuResult MenuFlowScreen::stepRaceSide(std::size_t row, const std::array<flow::PadWords, 2>& pads, std::uint32_t raceMode, const ui::menu::RaceFacts& race, flow::ScreenContext& context,
                                                  RaceSideSound sound) {
  namespace out = ui::menu::outside_word;
  return runScreenTick(row, pads, context, sound == RaceSideSound::Menus ? parts_.sound : nullptr, [&] {
    state_->outside[out::kFlowHandler] = kResultsHandler;   // the results' handler, not the menus' (the page's drawing over the menus is another branch of R1)
    state_->outside[out::kRaceMode] = raceMode;
    state_->outside[out::kRacePort] = 0;   // the results read port 0 (U2b)
    state_->outside[out::kRaceTouch] = 0;
    state_->outside[out::kRaceLetters] = kLettersHandle;
    state_->race = race;
    if (raceMode != static_cast<std::uint32_t>(core::word(core::RaceMode::Demo))) previewGroup_ = race.course;   // the hub's course group is the last race's (the music player's preview takes it)
    if (parts_.textBank != nullptr) parts_.textBank->useRace(raceMode);   // K8 R7: the race's loader installed the mode's text file as the layout block (`0x25AA78` state 7)
  });
}

ui::menu::MenuResult MenuFlowScreen::stepHandler(std::size_t row, const std::array<flow::PadWords, 2>& pads, std::uint32_t handler, flow::ScreenContext& context) {
  return runScreenTick(row, pads, context, parts_.sound, [&] { state_->outside[ui::menu::outside_word::kFlowHandler] = handler; });
}

ui::menu::MenuResult MenuFlowScreen::stepMusicRoom(std::size_t row, const std::array<flow::PadWords, 2>& pads, bool soundEnd, flow::ScreenContext& context) {
  return runScreenTick(row, pads, context, parts_.sound, [&] {
    state_->outside[ui::menu::outside_word::kFlowHandler] = kMusicPlayerHandler;
    if (soundEnd && parts_.sound != nullptr) parts_.sound->musicStop();   // `0x219070` at the fade's count 10, before the player's call (`0x29A4E0` ends a race sound the preview does not have)
  });
}

// The hand-off's poll (screen 0B state 3, `0x217678`): what is loaded is what the hub's words the page wrote say (its pool words: the mode `0x1DBFCE0` and class `0x1DBFCEC`, 8 and 1 for the player's preview,
// the only load this loader makes) at the time of day `0x1DBFCFC`.
std::int32_t MenuFlowScreen::pollPreview() {
  namespace player = ui::menu::music_player;
  const int pickerRow = ui::menu::findScreenByName("music_player");
  const int roomRow = ui::menu::findScreenByName("music_room");
  if (pickerRow < 0 || roomRow < 0) return 1;
  const auto& hub = state_->screen[static_cast<std::size_t>(pickerRow)];
  // Defensive until the hub record is shared (D1777): today only screen 0B's state 1 writes these words, so this cannot fail.
  if (core::raceModeOfWord(static_cast<std::int32_t>(hub[player::kHubMode])) != core::RaceMode::Demo || hub[player::kHubClass] != player::kPreviewClass) {
    if (!previewNoted_) note("the race loader was asked for mode " + std::to_string(hub[player::kHubMode]) + " class " + std::to_string(hub[player::kHubClass]) + ", not the music player's preview; back to the options menu");
    previewNoted_ = true;
    return 1;
  }
  const std::uint32_t timeOfDay = hub[player::kTimeOfDay];
  switch (preview_->poll(static_cast<std::int32_t>(previewGroup_), static_cast<std::int32_t>(timeOfDay))) {
    case MusicPlayerPreview::Poll::Busy: return 0;
    case MusicPlayerPreview::Poll::Failed:
      if (!previewNoted_) note(preview_->failure() + "; back to the options menu");
      previewNoted_ = true;
      return 1;
    case MusicPlayerPreview::Poll::Ready: break;
  }
  const ui::menu::kit::ext::exe::ExeReader* image = parts_.tables.exe().image;
  if (image != nullptr) ui::menu::music_room::prepareVisit(*state_, static_cast<std::size_t>(roomRow), *image);   // 0x2A4858's reset of the player's words (with no reader the player's step is unported)
  return 1;
}

void MenuFlowScreen::endMusicPlayer() {
  if (preview_) preview_->end();
  previewNoted_ = false;
  services_.reloadMenusAfterEnding();   // the options' state -1 polls `0x24C838` 93 times, as after the ending [observed: k8-w3-c1 4892 to 4990]
}

// A race the menus chose that the host cannot make (`raceStartOfMenus` refused it): the line on the overlay for three seconds and once in the log, and the main menu again (playtest 3: the runner stayed at its race
// state and asked for the same race every tick, so its screen stood still).
void MenuFlowScreen::refuseRace(const std::string& why) {
  ++unportedCount_;
  unportedName_ = "RACE NOT AVAILABLE: " + why;
  unportedTicks_ = 180;
  if (refusedRaces_.insert(why).second) note(unportedName_ + "; back to the main menu");
  reset();
}

void MenuFlowScreen::makeOverlay() {
  overlay_.clear();
  const bool unported = unportedTicks_ > 0;
  if (unportedTicks_ > 0) --unportedTicks_;
  if (!parts_.browse && !unported) {
    picture_.frame = &frame_;
    return;
  }
  shown_ = frame_;
  std::uint16_t index = 0;
  if (parts_.browse) {
    const ui::menu::MenuState& s = *state_;
    const std::uint32_t group = s.block[ui::menu::word::kGroup], screen = s.block[ui::menu::word::kScreen];
    char line[200];
    std::snprintf(line, sizeof line, "%s  g%u s%u st%u  calls %zu  sound %llu  scenes %zu%s", nameOfScreen(group, screen), static_cast<unsigned>(group), static_cast<unsigned>(screen),
                  static_cast<unsigned>(s.block[ui::menu::word::kState]), frame_.calls.size(), static_cast<unsigned long long>(services_.soundsThisTick()), frame_.scenes.size(),
                  browser_ && browser_->paused() ? "  PAUSED" : "");
    overlay_ = line;
    overlayText(shown_, 4, 4, overlay_, index++);
  }
  if (unported) {
    overlay_ += overlay_.empty() ? unportedName_ : "\n" + unportedName_;
    overlayText(shown_, 4, parts_.browse ? 20 : 4, unportedName_, index++);
  }
  picture_.frame = &shown_;
}

}  // namespace kamata::host
