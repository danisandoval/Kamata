#include "host/live/live_run.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "core/hash.h"
#include "core/profile.h"
#include "core/status.h"
#include "host/apply_settings.h"
#include "host/control_swallow.h"
#include "host/demo_stage.h"
#include "host/display_change.h"
#include "host/race_load_hooks.h"
#include "host/hold_script.h"
#include "host/live/overlay_pictures.h"
#include "host/menu_script.h"
#include "host/settings_overlay.h"
#include "host/file_bytes.h"
#include "host/flow_track_session.h"
#include "host/kamata_version.h"
#include "host/live/cinematic_pictures.h"
#include "host/live/cinematic_stage.h"
#include "host/live/menu_scene_painter.h"
#include "host/ray_tracing_load.h"
#include "host/live/recorder_scene_gpu.h"
#include "host/flow_lead.h"
#include "host/flow_music.h"
#include "host/focus_watch.h"
#include "host/frame_latency_choice.h"
#include "host/frame_log_sink.h"
#include "host/live_settings.h"
#include "host/live/device_support.h"
#include "host/live/flow_shot_pacer.h"
#include "host/live/problem_dialog.h"
#include "host/live/launch_splash.h"
#include "host/live/precise_clock.h"
#include "host/live/recorder_sink.h"
#include "host/live/sound_device.h"
#include "host/live/window.h"
#include "host/live/wine_detect.h"
#include "host/menu_loader.h"
#include "host/menu_sound.h"
#include "host/pacing_choice.h"
#include "host/player_stage.h"
#include "host/prepared_race.h"
#include "host/race_command.h"
#include "host/race_loop.h"
#include "host/race_recordings.h"
#include "host/race_stage.h"
#include "host/run_races.h"
#include "host/size_follow.h"
#include "host/tick_observers.h"
#include "host/view_adapter.h"
#include "sim/race_mode_rules.h"
#include "render/frame/frame_recorder.h"
#include "render/frame/menu_recorder.h"
#include "render/present/frame_log_collector.h"
#include "render/present/swapchain_presenter.h"
#include "rhi/error.h"
#include "rhi/present/swapchain.h"

namespace kamata::host::live {

namespace {

double seconds(core::Nanoseconds ns) { return static_cast<double>(ns) / 1e9; }

// A picture timed on the display is paced by the display's flips; one timed on the program's clock must not also wait for a flip.
// What the options ask of the pacing, with what the swap chain said of tearing (false before it exists); `pacing_choice.h` decides what that means.
PacingRequest pacingRequestOf(const RaceOptions& options, bool tearingAvailable) {
  return {options.rate, options.vrr, options.fastForward, tearingAvailable, runningUnderWine(), ladderProbesFor(rhi::builtBackend())};
}

// The frame log's rows as the run produces them: the collector holds them until the GPU has finished their frames, the sink writes what it hands out.
class Log final : public FrameLogger {
 public:
  // `finished` (empty: none) is told each row the GPU has finished, in order: the presenter reads the machine's time for a picture from it (`SwapchainPresenter::noteGpuCost`).
  // `shownAt` (empty: none) says when the system showed a picture (`rhi::Swapchain::shownAt`): the rows that go to the file carry it in `actual_display_ns` (and the interval to the last shown picture in
  // `display_interval_ns`), the file's writing waiting for it up to `kHoldRows` pictures (the system says it a refresh or two after the GPU has finished the picture). A swap chain that cannot say
  // (`PictureShown::State::Unsupported`) leaves the column 0 and holds nothing back.
  Log(rhi::Device& device, std::unique_ptr<FrameLogSink> sink, std::function<void(const render::FrameLogRecord&)> finished = {}, std::function<rhi::PictureShown(std::uint64_t)> shownAt = {})
      : device_(device), sink_(std::move(sink)), finished_(std::move(finished)), shownAt_(std::move(shownAt)) {
    if (sink_ != nullptr) sampleVram();   // the first query makes the DXGI factory and adapter: done at the start, not inside the first frame
  }

  void submitted(const render::FrameLogRecord& row, std::uint64_t fence) override {
    render::FrameLogRecord logged = row;
    if (sink_ != nullptr) logged.vramMiB = sampleVram();   // no frame log asked, no query
    collector_.submitted(logged, fence);
    drain(false);
  }

  // The end of a run, after the device is idle: every row goes out and the file is closed. Returns a message when a row or the file could not be written.
  std::string finish() {
    drain(true);
    if (sink_ == nullptr) return error_;
    const core::Status closed = sink_->close();
    if (!closed.ok() && error_.empty()) error_ = closed.error;
    return error_;
  }

 private:
  // The video memory in use (local segment, MiB), asked of the device once in kVramEvery frames and carried between (the frame log's version 2 column; 0 when the device cannot tell).
  std::uint32_t sampleVram() {
    constexpr unsigned kVramEvery = 60;
    if (framesSinceVram_++ % kVramEvery == 0) {
      const rhi::MemoryInfo info = device_.memoryInfo();
      vramMiB_ = info.valid ? static_cast<std::uint32_t>(std::min<std::uint64_t>(info.localUsage >> 20, 0xFFFFFFFFu)) : 0;
    }
    return vramMiB_;
  }

  void drain(bool all) {
    scopes_.clear();
    device_.takeScopeTimes(scopes_);
    for (const rhi::ScopeTime& time : scopes_) collector_.gpuTime(time);
    const std::vector<render::FrameLogRecord> rows = all ? collector_.takeAll() : collector_.takeFinished();
    if (finished_) {
      for (const render::FrameLogRecord& row : rows) finished_(row);
    }
    if (sink_ == nullptr) return;
    awaiting_.insert(awaiting_.end(), rows.begin(), rows.end());
    write(all);
  }

  // Writes the rows whose shown time is known (or told not to exist), oldest first; a row waits for it while fewer than kHoldRows are waiting. At the end of the run the last present may still be on its way: waited for, briefly.
  void write(bool all) {
    constexpr std::size_t kHoldRows = 8;
    constexpr auto kLastWait = std::chrono::milliseconds(200);
    const auto giveUp = std::chrono::steady_clock::now() + kLastWait;
    while (!awaiting_.empty()) {
      render::FrameLogRecord row = awaiting_.front();
      const rhi::PictureShown said = shownAt_ ? shownAt_(row.frame) : rhi::PictureShown{};
      if (said.state == rhi::PictureShown::State::Pending) {
        if (!all && awaiting_.size() <= kHoldRows) return;
        if (all && std::chrono::steady_clock::now() < giveUp) {
          std::this_thread::sleep_for(std::chrono::milliseconds(2));
          continue;
        }
      }
      awaiting_.pop_front();
      if (said.state == rhi::PictureShown::State::Shown && said.ns > 0) {
        row.actualDisplayNs = said.ns;
        row.displayIntervalNs = lastShown_ > 0 && said.ns > lastShown_ ? said.ns - lastShown_ : 0;
        lastShown_ = said.ns;
      }
      const core::Status written = sink_->append(row);
      if (!written.ok() && error_.empty()) error_ = written.error;
    }
  }

  rhi::Device& device_;
  std::unique_ptr<FrameLogSink> sink_;
  std::function<void(const render::FrameLogRecord&)> finished_;
  std::function<rhi::PictureShown(std::uint64_t)> shownAt_;
  std::deque<render::FrameLogRecord> awaiting_;   // finished rows not yet written: their shown time is not in
  std::int64_t lastShown_ = 0;
  render::FrameLogCollector collector_;
  std::vector<rhi::ScopeTime> scopes_;
  unsigned framesSinceVram_ = 0;
  std::uint32_t vramMiB_ = 0;
  std::string error_;
};

// How long a minimised window (no pixels to draw) waits between looks at the events.
constexpr core::Nanoseconds kMinimisedWait = 20'000'000;

// The window as the loop's host: its events and controls, and the swap chain and the recorders' sized parts made again for the window's size when it changes (each waits for the GPU
// first). `resizeAt` is the check of the resize (`--resize-at`): the window is made another size once, after that many pictures.
class WindowHost final : public LoopHost, public RumbleSink, public LiveSettings {
 public:
  // `watchFocus`: the window is shown and played by hand, so a window with no input focus suspends the run (a hidden window never has focus and is never suspended). `sound`, when given, is paused with it.
  // `presenter` and `request` are the run's pacing: a change of the display under the window re-picks it (`presenterSetupFor`, `displayLatency` the options') and re-arms the presenter (`display_change.h`), and so does
  // `setPacing`, which changes the request. `rumbleWired`: the race's pad setup has the vibration on, so the motors can be switched (`setRumble`).
  WindowHost(Window& window, rhi::Swapchain& chain, std::vector<render::FrameRecorder*> recorders, core::WaitingClock& clock, std::optional<ResizeAt> resizeAt, bool watchFocus, SoundDevice* sound,
             render::SwapchainPresenter& presenter, const PacingRequest& request, std::uint32_t displayLatency, bool rumbleWired, std::function<void(std::uint64_t)> perPicture)
      : window_(window), chain_(chain), recorders_(std::move(recorders)), clock_(clock), resize_(resizeAt), watchFocus_(watchFocus), sound_(sound), presenter_(presenter), request_(request),
        displayLatency_(displayLatency), rumbleWired_(rumbleWired), perPicture_(std::move(perPicture)) {}

  bool pump(std::uint64_t pictures, bool escapeQuits) override {
    if (!window_.pump(escapeQuits && (overlay_ == nullptr || !overlay_->open()))) return false;   // Escape is the menu's Back while it is up
    feedOverlay();
    if (const auto resize = resize_.due(pictures)) window_.resize(resize->width, resize->height);
    if (perPicture_) perPicture_(pictures);
    for (const DisplayEvent event : window_.takeDisplayEvents()) display_.note(event, pictures);
    pictures_ = pictures;
    if (holders_) holders_();   // last: whoever holds the run does it before the loop reads the hold (race_loop.h)
    return true;
  }
  // What holds the run (the developer's `--settings-hold` script, the settings menu) runs once a pump, after the window's events and before the loop reads the hold.
  void setHolders(std::function<void()> holders) { holders_ = std::move(holders); }

  // The settings menu (host/settings_overlay.h): the window's presses are its, and a press that closed it is not the game's (`ControlSwallow`). Null: no menu in this run, the keys are dropped.
  // `ready(start)`: whether the menu's pictures are made; with `start` it also starts reading them if that has not begun (they are read lazily). Until they are, a Select press is remembered and the menu opens when they
  // are made (nothing is held meanwhile: the game goes on, and the press is no game's input).
  void setOverlay(SettingsOverlay* overlay, std::function<bool(bool start)> ready) {
    overlay_ = overlay;
    overlayReady_ = std::move(ready);
  }
  LiveSettings& liveSettings() { return *this; }

  // A device failure while resizing throws `rhi::Error`, which `runLive` reports and which ends the run; the outcome is for what is checked here.
  core::Outcome<SizeFollow> follow() override {
    using Result = core::Outcome<SizeFollow>;
    const SizeFollow decision = decideSizeFollow(window_.width(), window_.height(), recorders_.front()->width(), recorders_.front()->height());
    if (decision.kind == SizeKind::Resized) {
      KAMATA_ZONE("resize");
      chain_.resize(decision.width, decision.height);
      if (const core::Status followed = checkChainFollowed(chain_.width(), chain_.height(), decision.width, decision.height); !followed.ok()) return Result::failure(followed.error);
      for (render::FrameRecorder* recorder : recorders_) recorder->resize(decision.width, decision.height);
    }
    if (decision.kind != SizeKind::Minimised) {   // after the size: a change of scale moves the pixels first, and the compositor's timing is read for the window as it is now
      if (const core::Status rearmed = rearmForDisplay(); !rearmed.ok()) return Result::failure(rearmed.error);
    }
    return Result::success(decision);
  }

  // A change of the display under the window that has settled (`settleDisplayChange`): the compositor's timing is read again and the presenter re-armed with the pacing chosen from it. Events that arrive while the window
  // is minimised or the run suspended wait: the settling counts pictures, and none are made then.
  core::Status rearmForDisplay() {
    if (!display_.pending()) return core::done();
    const rhi::DisplayTiming timing = chain_.displayTiming();
    PacingRequest request = request_;
    request.tearingAvailable = chain_.tearingAvailable();
    const DisplayRearm change = settleDisplayChange(display_, pictures_, request, {timing.valid, timing.refreshPeriodNs, window_.displayModePeriod()}, displayLatency_);
    if (change.kind == DisplayRearm::Kind::None) return core::done();
    std::printf("%s\n", change.report.c_str());
    if (change.kind == DisplayRearm::Kind::Apply) {
      try {
        presenter_.rearm(change.setup.config);
      } catch (const std::invalid_argument& refused) {   // (`presenterSetupFor` gives a pacing with a period: a defect, not a device failure)
        return core::failed(std::string("the presenter refused the new display's pacing: ") + refused.what());
      }
    }
    return core::done();
  }

  void idle() override { clock_.sleepUntil(clock_.now() + kMinimisedWait); }
  bool suspended() override {
    const bool suspended = suspendedForFocus(watchFocus_, window_.hasFocus(), everFocused_);
    if (suspended != suspended_) {   // the controller goes quiet (the window's focus handling, `Window::rumble`) and the device stops while the run waits, and starts again with it
      suspended_ = suspended;
      if (sound_ != nullptr) sound_->pause(suspended);
    }
    return suspended;
  }
  // The run is held (`RunHold`, the settings menu's): the game's sound stops at once (the device plays the hold's lane, which the menu's own cues will use, instead of the game's ring) and the controller goes quiet; no tick
  // runs while it is held, so nothing sends the motors levels again. On release the ring is the device's again and the first race tick after it sets the motors as the race wants them.
  void hold(bool held) override {
    if (sound_ != nullptr) sound_->hold(held);
    if (held) window_.rumble(RumbleLevels{});
  }
  ControlState controls() override { return swallow_.filter(window_.controls()); }
  void set(const RumbleLevels& levels) override { window_.rumble(rumbleOn_ ? levels : RumbleLevels{}); }

  // The settings menu's changes while the run goes (`LiveSettings`, settings plan S1b).
  core::Status setPacing(RateChoice rate, bool variableRefresh) override {
    PacingRequest wanted = request_;
    wanted.rate = rate;
    wanted.variableRefresh = variableRefresh && tearingRowsOffered(rhi::builtBackend(), chain_.tearingAvailable());   // the Mac: VRR without tearing is the display's pacing, as at the start
    if (wantsTearing(wanted) && !chain_.tearingAvailable()) return core::failed("this pacing needs tearing presents, and the swap chain was made without them (they are asked for when it is made): it takes a restart");
    // The same choice the later settle makes (`rearmForDisplay`), made now: a request the settle would refuse is refused here, with its reason, and stored nowhere.
    PacingRequest checked = wanted;
    checked.tearingAvailable = chain_.tearingAvailable();
    const rhi::DisplayTiming timing = chain_.displayTiming();
    if (const auto setup = presenterSetupFor(checked, {timing.valid, timing.refreshPeriodNs, window_.displayModePeriod()}, displayLatency_); !setup.ok()) return core::failed(setup.error);
    request_ = wanted;
    display_.note(DisplayEvent::PacingChanged, pictures_);   // settles and is applied by `follow`, as a change of the display is
    return core::done();
  }
  core::Status setFullScreen(bool on) override {
    window_.setFullScreen(on);
    return core::done();
  }
  core::Status setWindowSize(std::uint32_t width, std::uint32_t height) override {
    window_.setWindowedSize(width, height);
    return core::done();
  }
  core::Status setPadLayout(PadLayout layout) override {
    window_.setPadLayout(layout);
    return core::done();
  }
  std::string setFullScreenMode(FullScreenMode mode) override { return window_.setFullScreenMode(mode); }
  core::Status setRumble(bool on) override {
    if (on && !rumbleWired_) return core::failed("the race's pad setup was made with the vibration off (the game's switch is set when the race is made): it takes a restart");
    rumbleOn_ = on;
    if (!on) window_.rumble(RumbleLevels{});
    return core::done();
  }
  core::Status setExtraChaseCamera(bool on) override {
    if (!extraChaseCamera_ || !extraChaseCamera_(on)) return core::failed("this run loads no races of the player's: it takes a restart");
    return core::done();
  }
  core::Status setGraphicsChoice(GraphicsChoice which, bool on) override {
    if (!graphicsChoice_ || !graphicsChoice_(which, on)) return core::failed("this run loads no races of the player's: it takes a restart");
    return core::done();
  }
  void onGraphicsChoice(std::function<bool(GraphicsChoice, bool)> use) { graphicsChoice_ = std::move(use); }   // (as `onExtraChaseCamera`)
  // Where `setExtraChaseCamera` goes: the player's races, once the run has them (`LiveRun::makeStages`; the callback reaches the run's `RunRaces`, which the
  // `LiveRun` that owns this host keeps for as long as the host pumps). It answers false when there are no player's races.
  void onExtraChaseCamera(std::function<bool(bool)> use) { extraChaseCamera_ = std::move(use); }

 private:
  void feedOverlay() {
    const std::vector<OverlayKey> keys = window_.takeOverlayKeys();
    if (overlay_ == nullptr) return;
    if (!overlay_->open() && overlayReady_) {
      const bool wanted = openWanted_ || std::find(keys.begin(), keys.end(), OverlayKey::Select) != keys.end();
      if (!overlayReady_(wanted)) {   // starts the read on the first press
        openWanted_ = wanted;
        return;
      }
      if (openWanted_) {   // the pictures came after the press: the menu opens now
        openWanted_ = false;
        overlay_->openNow();
      }
    }
    for (const OverlayKey key : keys) overlay_->press(key);
    if (overlay_->takeClosed()) swallow_.arm(window_.controls());   // the mask is taken now, with the buttons as they are at the close, not at the next tick's sample; the presses the menu's buttons left
                                                                     // in the window's latch (no tick runs while it is open) are taken with it and masked, so none reaches the game
  }

  Window& window_;
  SettingsOverlay* overlay_ = nullptr;
  std::function<bool(bool)> overlayReady_;
  bool openWanted_ = false;   // Select was pressed while the menu's pictures were being read
  ControlSwallow swallow_;
  rhi::Swapchain& chain_;
  std::vector<render::FrameRecorder*> recorders_;   // one for each scene on the GPU: all are the window's size
  core::WaitingClock& clock_;
  ScheduledResize resize_;
  bool watchFocus_;
  SoundDevice* sound_;
  bool suspended_ = false;
  render::SwapchainPresenter& presenter_;
  PacingRequest request_;
  std::uint32_t displayLatency_;
  bool rumbleWired_;       // the race's pad setup has the vibration on (`setRumble`)
  bool rumbleOn_ = true;   // the player's switch: off holds the motors quiet whatever the race asks
  std::function<void(std::uint64_t)> perPicture_;   // called with the picture count at every pump (empty: nothing): the developer's `--remove-device-at`, made by the run
  std::function<void()> holders_;                   // called at the end of every pump (`setHolders`)
  std::function<bool(GraphicsChoice, bool)> graphicsChoice_;   // the player's races' graphics choices (`onGraphicsChoice`; empty: the run has none)
  std::function<bool(bool)> extraChaseCamera_;      // the player's races' extra chase camera (`onExtraChaseCamera`; empty: the run has none)
  DisplayChangeWatch display_;
  std::uint64_t pictures_ = 0;   // the picture the last `pump` was for
  bool everFocused_ = false;   // the window has had the input focus once (`suspendedForFocus`)
};

// The mode in front at the end of a flow run, by name.
const char* modeName(flow::Mode mode) {
  switch (mode) {
    case flow::Mode::Logo: return "the logo";
    case flow::Mode::Title: return "the title";
    case flow::Mode::Loading: return "the loading wait";
    case flow::Mode::Demo: return "the demo";
    case flow::Mode::Cinematic: return "the cinematic";
    case flow::Mode::Results: return "the results";
    case flow::Mode::Race: return "the race";
    case flow::Mode::Replay: return "the replay";
    case flow::Mode::Menus: return "the menus";
    case flow::Mode::Ending: return "the ending";
    case flow::Mode::MusicPlayer: return "the music player";
  }
  return "?";
}

// `raceTicks` and `replayHash` are what the run's race ran: the loop's own ticks and chain, or (a flow run, whose races are the player stage's) the last race's.
void printSummary(const LoopTotals& t, std::uint64_t raceTicks, std::uint64_t replayHash, const render::SwapchainPresenter& presenter, rhi::Device& device) {
  const double perPicture = t.pictures == 0 ? 0.0 : seconds(t.cpuNs) * 1e3 / static_cast<double>(t.pictures);
  std::printf("windowed run: %llu pictures drawn (%llu with no camera), %llu ticks, %llu pictures dropped, %llu resizes; replay hash %s\n", static_cast<unsigned long long>(t.pictures),
              static_cast<unsigned long long>(t.blank), static_cast<unsigned long long>(raceTicks), static_cast<unsigned long long>(t.dropped), static_cast<unsigned long long>(t.resizes),
              core::toHex16(replayHash).c_str());
  std::printf("presenter: %llu latency waits timed out, %llu presents occluded, %llu pictures timed on the program's own clock; CPU %.3f ms a picture\n",
              static_cast<unsigned long long>(presenter.latencyTimeouts()), static_cast<unsigned long long>(presenter.occludedPresents()),
              static_cast<unsigned long long>(presenter.syntheticPictures()), perPicture);
  if (presenter.rejectedPeriod() != 0) {
    std::printf("presenter: the compositor's period of %lld ns was not believed (the pictures were shown every %lld ns)\n", static_cast<long long>(presenter.rejectedPeriod()),
                static_cast<long long>(presenter.measuredPeriod()));
  }
  const rhi::RetireStats retire = device.retireStats();
  std::printf("retire queue: %llu waiting, %llu parked, %llu parked released (%llu in waits, %llu forced)\n", static_cast<unsigned long long>(retire.waiting),
              static_cast<unsigned long long>(retire.parked), static_cast<unsigned long long>(retire.parkedReleased), static_cast<unsigned long long>(retire.parkedInWaits),
              static_cast<unsigned long long>(retire.parkedFallbacks));
}

// Where the run's races are recorded: where `--record` says (an explicit file, which must be writable before the run starts) and, in a run played by hand, the "last race" file of the user's data folder (a courtesy: a failure to
// find or write it is a warning, never an error exit). A flow run records each race it runs (`race_recordings.h`); `--race` records its one race to the explicit file, else to the last-race file.
core::Outcome<RaceRecordings> planRecordings(const RaceOptions& options) {
  RaceRecordings files;
  if (const core::Status refused = checkDebugOptions(options); !refused.ok()) return core::Outcome<RaceRecordings>::failure(refused.error);   // (the entry point refused it already)
  files.explicitPath = options.record;
  if (!options.record.empty()) {
    if (const core::Status writable = checkWritable(options.record); !writable.ok()) return core::Outcome<RaceRecordings>::failure("--record: " + writable.error);
  }
  if (!options.padsReproduceRace()) {   // no recording of any kind: a race with the camera cycle or the autopilot would not reproduce without it (`checkDebugOptions` refused --record already)
    if (options.playedByHand()) std::printf("the race is not recorded (not even to the last-race file): its pads do not reproduce it (the debug camera cycle)\n");
    return core::Outcome<RaceRecordings>::success(std::move(files));
  }
  if (options.playedByHand() && (options.flow || options.record.empty())) {
    files.lastRace = options.lastRaceFile;
    if (files.lastRace.empty()) std::fprintf(stderr, "warning: no folder for the player's files: the race is not recorded\n");
  }
  return core::Outcome<RaceRecordings>::success(std::move(files));
}

// Says what the recordings did, and returns the explicit file's error, else empty (a failure of it is an error exit). `ticks` is the one race's tick count (`--race`), or 0 for a run of several races.
std::string reportRecordings(const RecordingReport& report, std::uint64_t ticks) {
  for (const std::string& path : report.written) {
    if (ticks > 0) std::printf("recorded %llu ticks to %s\n", static_cast<unsigned long long>(ticks), path.c_str());
    else std::printf("recorded a race to %s\n", path.c_str());
  }
  for (const std::string& warning : report.warnings) std::fprintf(stderr, "warning: %s\n", warning.c_str());
  return report.error.empty() ? std::string() : "the recording: " + report.error;
}

// The controller's motors, which the race stage is made with before the window's host exists: it forwards to the host once there is one.
class RumbleRelay final : public RumbleSink {
 public:
  void follow(RumbleSink* target) { target_ = target; }
  void set(const RumbleLevels& levels) override {
    if (target_ != nullptr) target_->set(levels);
  }

 private:
  RumbleSink* target_ = nullptr;
};

// The run's sound output: the ring every race's sound and the screens' music write to, and the device that reads it. The ring is declared first and so goes last: the device is released before it, and the flow's music
// (owned by the flow's run, which is declared before this) only borrows the ring and writes nothing when it goes.
struct SoundOutput {
  std::optional<AudioRing> ring;
  std::unique_ptr<SoundDevice> device;
  FlowMusic* music = nullptr;   // the screens' music, played into the same ring while the screens run, when the device is there (D886)
  MenuSound* menuSound = nullptr;   // the game's menus' sound (K8 A1), lent the ring; it stops writing before the ring is released (`~SoundOutput`)
  ~SoundOutput() {
    if (menuSound != nullptr) menuSound->dropOutput();   // the sound outlives this object (the menus' setup owns it): it must not keep a pointer into a ring that is gone
  }
};

// Opens the device in a run that is heard: not hidden, no hash expected (the same rule as the hand-played controls) and not `--no-sound`. The sound itself is made in every run (the simulation reads its report).
void openSound(SoundOutput& out, const RaceOptions& options, bool raceHasSound, FlowRun* flowRun, MenuSound* menuSound) {
  if (!raceHasSound || !options.sound || !options.playedByHand() || options.fastForward) return;   // fast-forward is silent: a ring no device drains would block the run
  out.ring.emplace(kRingFrames, kRingPrimeFrames);
  auto opened = SoundDevice::open(*out.ring);
  if (!opened.ok()) {
    out.ring.reset();
    std::printf("sound: no audio device, the race runs silent (%s)\n", opened.error.c_str());   // a machine with no sound card still plays
    return;
  }
  out.device = std::move(opened.value);
  if (flowRun != nullptr && flowRun->music) {
    out.music = flowRun->music.get();
    out.music->borrowOutput(*out.ring);
  }
  if (menuSound != nullptr) {   // the menus' sound writes the same ring from the menus' ticks (K8 A1); the race's sound writes it from its own, and never in the same tick
    out.menuSound = menuSound;
    menuSound->borrowOutput(*out.ring);
  }
}

// The windowed run, made in phases that are each a step of the set-up (the window, the races, the device, the screens, the presentation, the stages and the flow) and then played. **The members are declared in the order they are
// made and so are released in reverse**: the races (`races_`) are declared last and go first, joining any load in flight (the player stage's `RaceSwap` uses the scene GPU, the device and the clock) and freeing the race while the
// sound's ring (`sound_`), the recorders and the device are alive, on every way out of the run; then the stages and the flow, the presentation, the GPU idle (`flush_`) before the recorders, the chain and the device are released,
// and the window last. `races_` is made early (the device wants the first race's scene) and only its place here is late.
class LiveRun {
 public:
  explicit LiveRun(const RaceOptions& options) : options_(options), sized_(options) {}
  ~LiveRun() {
    if (menuLoader_) menuLoader_->stop();   // first: the menus' worker stops building while the rest is released (a run left during the menus' entry does not wait for it)
  }

  int run() {
    if (const core::Status settled = settleFlowTrack(); !settled.ok()) return reportError(settled.error);
    if (options_.playedByHand()) splash_ = LaunchSplash::open();   // something on the screen while the races, the demo and the device load (closed when the window is shown)
    const core::Nanoseconds begin = clock_.now();
    if (const core::Status prepared = prepare(); !prepared.ok()) {
      splash_.reset();   // not behind the error's dialog
      return reportError(prepared.error);
    }
    std::printf("set-up: %.3f s before the first picture\n", seconds(clock_.now() - begin));   // the boot's wait (docs/status/k8/memory.md section 9)
    std::fflush(stdout);   // (a run that is stopped from outside still has the line)
    return play();
  }

 private:
  // `--record-flow`: what a replay needs of the start, taken before anything can change it (the career file the menus load, which the run then saves to; the extra chase camera, which the races are made with). `--play-flow`:
  // the recording read and refused if it says it cannot be reproduced; its career put in a scratch folder as the career file the menus load and save (the player's own is never touched), and its extra chase camera applied.
  // Without either, the career is the options'.
  core::Status settleFlowTrack() {
    auto opened = FlowTrackSession::open(options_);
    if (!opened.ok()) return core::failed(opened.error);
    flowTrack_ = std::move(opened.value);
    if (const FlowTrack* played = flowTrack_->played(); played != nullptr && played->version != KAMATA_VERSION_STRING) {
      std::printf("--play-flow: recorded by version %s, this is %s (the checkpoints say whether the flow still goes the same)\n", played->version.c_str(), KAMATA_VERSION_STRING);
    }
    sized_.extraChaseCamera = flowTrack_->extraChaseCamera();
    return core::done();
  }

  // The recording's end (a replay's too: it must have met every checkpoint). A run that cannot be reproduced still writes its file, which says why.
  std::string endFlowTrack() {
    if (!lead_ || !flowTrack_) return {};
    if (flowTrack_->playing()) {
      if (lead_->lead.ticks() >= flowTrack_->played()->endTick) return lead_->lead.replayUnfinished();   // (a replay stopped at its last picture has not run to the end)
      return {};
    }
    if (!flowTrack_->recording()) return {};
    if (problems_.told() > 0) flowTrack_->refuse("a race was given up for want of memory and the flow went back to the menus");
    if (const core::Status written = flowTrack_->write(lead_->lead.ticks()); !written.ok()) return written.error;
    std::printf("%s\n", flowTrack_->summary().c_str());
    return {};
  }

  // The launch window's bar over the set-up, by the steps' times on the owner's PC: the screens' data about 1 s, the device 1.3 s, the rest some tenths (the cinematic's city loads behind the logo now, not in the set-up).
  static constexpr float kRacesFrom = 0.01f, kRacesTo = 0.40f, kAfterDevice = 0.97f, kAfterScreens = 0.99f;
  LoadProgress launchProgress(float from, float to) {
    if (!splash_) return {};
    return progressPart([splash = splash_.get()](float done) { splash->setProgress(done); }, from, to);
  }
  void reachLaunch(float done) {
    if (splash_) splash_->setProgress(done);
  }

  core::Status prepare() {
    core::Status step = openWindow();
    if (step.ok()) step = startMenus();
    if (step.ok()) reachLaunch(kRacesFrom);
    if (step.ok()) step = loadRaces();
    if (step.ok()) step = openDevice();
    if (step.ok()) reachLaunch(kAfterDevice);
    if (step.ok()) step = openScreens();
    if (step.ok()) reachLaunch(kAfterScreens);
    if (step.ok()) step = openPresentation();
    if (step.ok()) step = makeStages();
    return step;
  }

  core::Status openWindow() {
    const auto recordings = planRecordings(options_);
    if (!recordings.ok()) return core::failed(recordings.error);
    recordings_ = recordings.value;
    if (!clock_.highResolution()) std::printf("clock: this system has no high-resolution timer, so the waits are coarse (up to 15 ms late)\n");
    auto window = Window::create("Kamata", options_.width, options_.height, options_.fullScreen, options_.fullScreenMode);
    if (!window.ok()) return core::failed(window.error);
    window_ = std::move(window.value);
    if (!window_->fullScreenModeReport().empty()) std::printf("display: %s\n", window_->fullScreenModeReport().c_str());
    window_->setPadLayout(options_.padLayout);
    window_->setBrowserOwnsF1(options_.browse);   // the screen browser's F1 stays its own; the menu is opened by the pad's Select there
    if (options_.textureFiltering || options_.textureCompression || options_.rayShadows || options_.rayReflections || options_.lighting == render::Lighting::Rt || options_.antiAliasing != render::AntiAliasing::Taa) {
      std::printf("graphics: texture_filtering %s, texture_compression %s, ray_shadows %s, ray_reflections %s, lighting %s, anti_aliasing %s\n", options_.textureFiltering ? "on" : "off", options_.textureCompression ? "on" : "off", options_.rayShadows ? "on" : "off", options_.rayReflections ? "on" : "off", lightingName(options_.lighting), antiAliasingName(options_.antiAliasing));
    }
    if (window_->nativeHandle() == nullptr) return core::failed("the window has no native handle to make a swap chain on");
    sized_.width = window_->width();   // the picture is the window's size in pixels
    sized_.height = window_->height();
    if (options_.flow) sizeBackgroundLoads();   // the opening cinematic leads to the title in a menus run too (K8: the owner's play-through starts with the logo, the cinematic and the attract demo)
    return core::done();
  }

  // The game's menus (K8 H0; the flow's own since fast boot C): their sound now, so that the logo and the title are heard, and their pictures, tables and career on a worker (`MenuLoader`), which the menus'
  // entry starts with its first tick (owner 2026-11-24: load when the original game does it) and asks for when it needs them; their GPU parts are made then (`makeMenuGpuParts`).
  core::Status startMenus() {
    if (!options_.flow) return core::done();
    const core::Nanoseconds begin = clock_.now();
    auto sound = makeMenuSound(discPath(options_));
    if (!sound.ok()) return core::failed(sound.error);
    screenSound_ = std::move(sound.value);
    std::printf("menus' sound: the banks and the music from the disc in %.3f s\n", seconds(clock_.now() - begin));
    if (!screenSound_->playerRefused().empty()) std::printf("menus' sound: without the music player's sounds (%s)\n", screenSound_->playerRefused().c_str());
    menuLoader_ = std::make_unique<MenuLoader>(options_, discPath(options_), flowTrack_->careerPath(), screenSound_.get(), [this](MenuSetup& setup) { return makeMenuGpuParts(setup); });
    return core::done();
  }

  // The menus' GPU parts, when they arrive (on the tick's thread, at the window's size of that tick): the recorder of their pictures, drawn by the screens' HUD pass, and the painter of their 3D scenes under their
  // 2D (K8 R1). In a run played by hand the painter builds its car sets in the background and is the garage's car gate (K8 G2: the car view waits for its set behind NOW LOADING, D1869). Any other run has no
  // gate and its pictures wait for their sets, as the deterministic `--menus --shot` does: its ticks never wait on a build, so they do not depend on how fast the PC builds them (D1959).
  core::Outcome<const MenuCarGate*> makeMenuGpuParts(MenuSetup& setup) {
    using Result = core::Outcome<const MenuCarGate*>;
    std::printf("menus: %zu sprites, %zu fonts and the tables from the disc in %.3f s (the worker's own load, started at the menus' entry; the entry waited %.3f s for it); the career is %s\n",
                setup.data->art.sprites.size(), setup.data->art.fonts.size(), menuLoader_->loadSeconds(), menuLoader_->entryWaitSeconds(), setup.loaded.c_str());
    if (screens_ == nullptr) return Result::success(nullptr);
    menuArtRecorder_.emplace(*device_, setup.data->art.sheets, 1);
    screens_->useMenuArt(*menuArtRecorder_, setup.data->band.get(), setup.data->endingPictures.get());
    const bool byHand = options_.holdsLateLoads();   // (a recorded run has no gate either: its ticks are the replay's)
    auto painter = MenuScenePainter::make(*device_, *setup.data, *menuArtRecorder_, clock_, std::max(1u, options_.threads / 2), chosenAntiAliasing(), /*waitForSets=*/!byHand, chain_->width(), chain_->height());
    if (!painter.ok()) return Result::failure(painter.error);
    menuPainter_ = std::move(painter.value);
    menuPainter_->setTextureFiltering(options_.textureFiltering);   // (the player's ini by hand, off in a run nobody plays unless the switch says on)
    menuPainter_->setTextureCompression(options_.textureCompression, textureEncoder_.get());   // (the same rule)
    menuPainter_->setSceneParts(sceneParts(), options_.sceneMinWeight);   // the menus' 3D scenes in the race's parts (K10 deck pacing; one list on the Mac)
    menuPainter_->shareTargets(targetPool_);
    screens_->useMenuScenes(*menuPainter_);
    return Result::success(byHand ? menuPainter_.get() : nullptr);
  }

  // The anti-aliasing the player chose (Taa in every run not played by hand, `carryGraphicsChoices`).
  render::AntiAliasing chosenAntiAliasing() const {
    return carriedAntiAliasing(options_);
  }

  // What the loads behind the screens are made for: the cinematic's city and the demos load on half the threads (`sized_`, the demo stage's options; the cinematic stage's loader), so that the logo's fade, the cinematic's
  // opening and the waits' animations keep a core to draw on (owner 2026-11-24, the Deck's lag).
  void sizeBackgroundLoads() {
    sized_.threads = std::max(1u, options_.threads / 2);
    cinematicSettings_.renderWidth = sized_.width;
    cinematicSettings_.renderHeight = sized_.height;
    cinematicSettings_.temporal = options_.temporal;
    carryGraphicsChoices(options_, cinematicSettings_);
  }

  // The race prepared at the start (the loop's own), or the flow's screens' data and demo race: a flow loads no player's race here (docs/status/k8/memory.md P2: the game loads none at boot; its menus'
  // choice is loaded behind the wait, the default race too).
  core::Status loadRaces() {
    std::unique_ptr<RaceStage> first;
    if (options_.flow) {
      auto made = prepareFlowRun(sized_, discPath(options_), clock_, launchProgress(kRacesFrom, kRacesTo));
      if (!made.ok()) return core::failed(made.error);
      flowRun_.emplace(std::move(made.value));
      std::printf("flow: the screens' data and the default race's HUD art in %.3f s (no race, no demo and no menus' data at the start: each loads behind its own wait, as the game's does)\n", seconds(flowRun_->screensTime));
    } else {
      auto made = prepareRace(sized_, discPath(options_), clock_, launchProgress(kRacesFrom, kRacesTo));
      if (!made.ok()) return core::failed(made.error);
      std::printf("%s\n", describeLoad(made.value, options_.threads).c_str());
      first = std::make_unique<RaceStage>(std::move(made.value), rumbleSink(), recordings_.any(), options_.devWinKey);
    }
    races_.emplace(std::move(first), recordings_);
    return core::done();
  }

  // How many command lists a picture's scene pass is cut into: --scene-parts, else the backend's default (the Deck's 3 on Direct3D 12, one list on Metal).
  unsigned sceneParts() const { return options_.sceneParts.value_or(defaultSceneParts(rhi::builtBackend(), render::kDefaultSceneParts)); }

  // The device, the swap chain and the recorders of the race's scene and the demo's.
  core::Status openDevice() {
    const core::Nanoseconds deviceBegin = clock_.now();
    auto device = makeDevice(options_);
    if (!device.ok()) return core::failed(device.error);
    device_ = std::move(device.value);
    rhi::SwapchainDesc desc;
    desc.nativeWindow = window_->nativeHandle();
    desc.width = sized_.width;
    desc.height = sized_.height;
    const FrameLatencyChoice latency = frameLatencyFor(options_.frameLatency, runningUnderWine(), rhi::builtBackend());   // 2 under Wine or Proton and on the Mac, 1 on Windows, unless kamata.ini or --frame-latency says
    desc.maxLatency = latency.pictures;
    std::printf("%s\n", latency.description.c_str());
    desc.allowTearing = wantsTearing(pacingRequestOf(options_, false));
    chain_ = rhi::Swapchain::create(*device_, desc);
    std::printf("%s; swap chain %ux%u\n", window_->geometryReport().c_str(), chain_->width(), chain_->height());
    if (chain_->width() != sized_.width || chain_->height() != sized_.height) {
      return core::failed("the swap chain is " + std::to_string(chain_->width()) + "x" + std::to_string(chain_->height()) + " and the frames are built for " + std::to_string(sized_.width) + "x" +
                          std::to_string(sized_.height));
    }
    if (options_.vrr && !chain_->tearingAvailable() && !options_.fastForward && vrrDegradesWithoutTearing()) {   // the Mac has no tearing presents: --vrr and the ini's vrr are the display's own pacing, not a refusal
      std::printf("--vrr: this system allows no tearing presents (variable refresh is not available on macOS), so the display's own pacing is used\n");
      vrrOff_ = true;
    }
    if (const std::string refused = tearingRefusal(requestOf(chain_->tearingAvailable())); !refused.empty()) return core::failed(refused);
    render::setAntiAliasingFallbackSink([](const std::string& note) { std::printf("anti-aliasing: a recorder fell back to the own TAA during the run (%s)\n", note.c_str()); std::fflush(stdout); });
    if (flowRun_) {   // no race yet: a scene of nothing until the first race's is put in place, and the default race's HUD sheets (a first race whose differ swaps them in, playtest 2 A)
      recorder_.emplace(*device_, render::sceneOfNothing(), flowRun_->hudArt.sheets, chain_->width(), chain_->height(), clock_, chosenAntiAliasing(), 2u, targetPool_);   // (a flow's recorders share their output-sized parts: D)
      recorder_->setSceneParts(sceneParts(), options_.sceneMinWeight);   // the race's recorder (K10 deck pacing); the menus' and the cinematic's recorders draw in parts too
    } else {
      FrameBuilder& frames = races_->inPlace()->frames();
      const auto decided = decideSceneLoadFor(frames, device_->caps().rayQuery, options_.refusesRayTracingDowngrade(), textureCompressionOn(*device_, textureEncoder_.get()));   // K9: decided before the scene is uploaded (the reflections' mip levels are made by the decision and must be in the upload)
      if (!decided.ok()) return core::failed(decided.error);
      const render::RtOptions rayTracing = decided.value;
      recorder_.emplace(*device_, frames.scene(), frames.hudArt().sheets, chain_->width(), chain_->height(), clock_, chosenAntiAliasing());
      if (rayTracing.enabled) recorder_->enableRayTracing(frames.scene(), rayTracing, frames.rayTracingTable());   // K9: only with --ray-shadows or --ray-reflections
      recorder_->setSceneParts(sceneParts(), options_.sceneMinWeight);
      std::array<render::PictureRect, view::kMaxViews> views{};   // a split race's pictures and the vendor contexts' warm-up, before the first picture (the flow's races get the same from `RaceSwap::finish`)
      const std::size_t viewCount = splitViewRects(sim::raceModeOf(races_->inPlace()->session().state().race), chain_->width(), chain_->height(), views);
      recorder_->prepareViews(std::span<const render::PictureRect>(views.data(), viewCount));   // (none for one view: only the vendor context of the whole picture is made now)
      checkSceneMipsUploaded(*recorder_, frames, rayTracing);
      frames.releaseTexels();   // the recorder has uploaded them (docs/status/k8/memory.md)
    }
    if (flowRun_) {   // the demos' recorder: a scene of nothing until the first demo's is put in place (P3); no demo draws the HUD (mode 8), its sheets are the default race's
      demoRecorder_ = std::make_unique<render::FrameRecorder>(*device_, render::sceneOfNothing(), flowRun_->hudArt.sheets, chain_->width(), chain_->height(), clock_, chosenAntiAliasing(), 2u, targetPool_);
      demoRecorder_->setSceneParts(sceneParts(), options_.sceneMinWeight);   // the demos' scene in the race's parts (K10 demo race: it drew in one list)
    }
    std::printf("device: %s, %ux%u, %zu pipelines; device, swap chain and scene on the GPU %.3f s\n", device_->adapterName().c_str(), chain_->width(), chain_->height(), recorder_->pipelineCount(),
                seconds(clock_.now() - deviceBegin));
    std::printf("%s\n", stencilReferenceReport(device_->caps().shaderStencilRef, recorder_->stencilFromShader()).c_str());
    if (const render::AntiAliasing want = chosenAntiAliasing(); want != render::AntiAliasing::Taa) {   // said once, at window open: what the player asked for and what the picture is made with
      if (recorder_->antiAliasing() == want) std::printf("anti-aliasing: %s\n", antiAliasingName(want));
      else std::printf("anti-aliasing: %s was asked for and is not available (%s): the own TAA is used\n", antiAliasingName(want), recorder_->antiAliasingNote().c_str());
    }
    return core::done();
  }

  // The pictures of the screens before the race, the guard that idles the GPU before any of it is released, and the opening cinematic's scene.
  core::Status openScreens() {
    if (flowRun_) {
      auto made = ScreenPictures::make(*device_, flowRun_->screens);
      if (!made.ok()) return core::failed(made.error);
      screens_ = std::move(made.value);
    }
    flush_.emplace(*device_, options_.debugReport);   // after the recorders: the GPU is idle before they and the chain are released, on every way out
    if (flowRun_) {   // after the guard: released with the GPU idle
      // The cinematic's plan and its first city's load, which runs during the logo and is put in place at its end (`LogoFlowScreen`: the game's background load runs there; docs/status/k8/memory.md 8.9).
      auto made = startCinematic(*device_, discPath(options_), flowRun_->hudArt.sheets, cinematicSettings_, sized_.threads, chain_->width(), chain_->height(), clock_, options_.holdsLateLoads(), options_.characterSkin, chosenAntiAliasing(), textureEncoder_.get());
      if (!made.ok()) return core::failed(made.error);
      cinematic_.emplace(std::move(made.value));
      cinematic_->pictures->setSceneParts(sceneParts(), options_.sceneMinWeight);   // the cinematic's scene in the race's and the menus' parts (K10 cinematic parts)
      cinematic_->pictures->recorder().shareTargets(targetPool_);
      screens_->useCinematic(cinematic_->pictures.get());
    }
    return core::done();
  }

  // The pacing and the presenter, the sound output, the window shown, the frame log, the sink the loop draws through and the window as the loop's host.
  core::Status openPresentation() {
    const rhi::DisplayTiming timing = chain_->displayTiming();
    const PacingRequest request = requestOf(chain_->tearingAvailable());
    const auto setup = presenterSetupFor(request, {timing.valid, timing.refreshPeriodNs, window_->displayModePeriod()}, options_.displayLatency);
    if (!setup.ok()) return core::failed(setup.error);
    const PacingChoice& choice = setup.value.choice;
    std::printf("pacing: %s, %s, a period of %lld ns\n", choice.description.c_str(), describePictures(choice.pacing).c_str(), static_cast<long long>(choice.pacing.framePeriod));
    const render::SwapchainPresenterConfig& config = setup.value.config;
    presenter_.emplace(*chain_, clock_, config);
    openSound(sound_, options_, flowRun_ || races_->inPlace()->sound() != nullptr, flowRun_ ? &*flowRun_ : nullptr, screenSound_.get());   // (every race of a flow has its sound)
    if (!options_.hidden) window_->show();
    splash_.reset();   // after the window is shown, so that the focus passes from one to the other
    std::unique_ptr<FrameLogSink> frameLog;
    if (!options_.frameLog.empty()) {
      auto opened = FrameLogSink::open(options_.frameLog);
      if (!opened.ok()) return core::failed(opened.error);
      frameLog = std::move(opened.value);
    }
    log_.emplace(*device_, std::move(frameLog), [presenter = &*presenter_](const render::FrameLogRecord& row) {
      if (row.gpuEndFromStartNs > 0) presenter->noteGpuCost(row.gpuEndFromStartNs);   // the machine's time for the picture, for the refresh check and the rate ladder
    }, [chain = chain_.get()](std::uint64_t picture) { return chain->shownAt(picture); });   // (a swap chain that cannot say, the Direct3D 12 one, answers Unsupported: the log is written as before)
    pictures_.emplace(*recorder_, *presenter_, rhi::UsePresent, screens_.get(), demoRecorder_.get());
    std::vector<render::FrameRecorder*> recorders{&*recorder_};
    if (demoRecorder_) recorders.push_back(demoRecorder_.get());
    if (cinematic_) recorders.push_back(&cinematic_->pictures->recorder());
    std::function<void(std::uint64_t)> perPicture;
    if (options_.removeDeviceAt) {   // `--remove-device-at`: the device is lost for real, once; the next call that reaches it fails as a lost device
      perPicture = [device = device_.get(), at = *options_.removeDeviceAt, done = false](std::uint64_t pictures) mutable {
        if (done || pictures < at) return;
        done = true;
        device->removeDevice();
      };
    }
    if (options_.liveRateAt) {   // `--live-rate`: the rate is changed once while the run goes, through the settings menu's call (`LiveSettings::setPacing`)
      perPicture = [this, at = *options_.liveRateAt, done = false](std::uint64_t pictures) mutable {
        if (done || pictures < at.pictures) return;
        done = true;
        const core::Status changed = host_->setPacing(at.rate, options_.vrr && !vrrOff_);
        std::printf("live rate: %s\n", changed.ok() ? "asked for" : changed.error.c_str());
      };
    }
    if (flowTrack_->recording()) {   // a long drive survives a crash: the recording is written again every couple of minutes (atomically: the old file or the new one, whole)
      perPicture = [this, inner = std::move(perPicture), warned = false](std::uint64_t pictures) mutable {
        if (inner) inner(pictures);
        if (!lead_) return;
        if (const core::Status written = flowTrack_->writeIfDue(clock_.now(), lead_->lead.ticks()); !written.ok() && !warned) {
          warned = true;
          std::fprintf(stderr, "warning: %s\n", written.error.c_str());
        }
      };
    }
    host_.emplace(*window_, *chain_, std::move(recorders), clock_, options_.resizeAt, options_.watchFocus(), sound_.device.get(), *presenter_, request, options_.displayLatency,
                  options_.vibration() == Vibration::On, std::move(perPicture));
    rumble_.follow(&*host_);
    makeSettingsOverlay();
    return core::done();
  }

  // The settings menu (S3/S4): in a run played by hand (the entry point enables it from kamata.ini) or when `--settings-menu-at` asks. Its pictures are read from the disc on a worker from here on.
  void makeSettingsOverlay() {
    const RaceOptions::SettingsMenuSetup& setup = options_.settingsMenu;
    if (!setup.enabled && !options_.settingsMenuAt) return;
    SettingsOverlayInit init;
    init.menu.rayQueries = device_->caps().rayQuery;
    init.menu.supplied = {window_->fullScreenSizes(), rhi::Device::adapters(), vendorUpscalersBuilt(), tearingRowsOffered(rhi::builtBackend(), chain_->tearingAvailable())};   // the Resolution and graphics card rows' values (without them each offered only Desktop / Automatic). The last: the tearing rows (VRR On, Uncapped) are offered where the backend can tear; D3D12 makes the chain with the flag only for --vrr or uncapped, so tearingAvailable() alone would hide them in a default Windows run
    init.menu.written = setup.written.empty() ? defaultWrittenValues() : setup.written;
    init.menu.byCommandLine = setup.byCommandLine;
    init.hold = &hold_;
    init.live = &host_->liveSettings();
    init.iniFile = setup.iniFile;
    init.pacing = {options_.rate, options_.vrr && !vrrOff_};
    init.firstStart = setup.firstStart && options_.playedByHand();
    settingsOverlay_ = std::make_unique<SettingsOverlay>(std::move(init));
    overlayPictures_ = std::make_unique<OverlayPictures>(discPath(options_), settingsOverlay_->firstStartPending() ? 1u : std::max(1u, options_.threads / 2), *settingsOverlay_);   // the art is the same for any thread count: at boot (the first start's menu) one thread, so the logo's fade keeps the cores the background loads leave it (`sizeBackgroundLoads`); read at a press, half of them
    host_->setOverlay(settingsOverlay_.get(), [this](bool start) {
      if (start) overlayPictures_->start();
      return overlayPictures_->poll(*device_);
    });
    if (settingsOverlay_->firstStartPending()) overlayPictures_->start();   // read at boot only for the first start's menu; any other run reads the art at the first Select or F1 (the script's, at the loop's start)
    if (options_.settingsMenuAt) menuScript_.emplace(*options_.settingsMenuAt);
  }

  // Once a pump, after the window's events (`WindowHost::setHolders`): the developer's scripts and the menu's first-start opening. `ticks` are the ticks as `--press` counts them.
  void holdersStep() {
    const std::uint64_t ticks = lead_ ? lead_->lead.ticks() : races_->loopRace() != nullptr ? races_->loopRace()->ticks() : 0;
    if (holdScript_) holdScript_->advance(ticks);
    if (!settingsOverlay_) return;
    if (menuScript_) {
      if (const std::optional<OverlayKey> key = menuScript_->advance(ticks)) settingsOverlay_->press(*key);
    }
    const bool inLoad = lead_ && lead_->lead.mode() == flow::Mode::Loading;   // the first start's menu waits for the first load to end
    if (settingsOverlay_->firstStartPending() && !inLoad && overlayPictures_->poll(*device_)) settingsOverlay_->openNow();
  }

  // The demos one after the other (D813): the stage owns the demo in place and loads the next, its scene is put in the demo recorder's place at the wait's end; the player's races (ours, D1045) or the loop's own race; the
  // limit of the loop; and the flow's screens over them.
  core::Status makeStages() {
    AudioRing* const ring = sound_.ring ? &*sound_.ring : nullptr;
    if (flowRun_) {
      demoGpu_.emplace(*device_, *demoRecorder_, nullptr, textureEncoder_.get());
      stage_.emplace(flowRun_->firstPlan, *flowRun_->planner, sized_, discPath(options_), ring, clock_, *demoGpu_, options_.holdsLateLoads());   // played by hand: a late load holds the wait
    }
    if (!flowRun_) {
      races_->stepOwn(ring);
      return core::done();
    }
    const std::uint32_t libraryRandom = flowRun_->libraryRandom;
    // The menus' choice and the pause menu's retire load a race on another thread, and its scene is put in the race recorder's place at the wait's end.
    playerGpu_.emplace(*device_, *recorder_, &flowRun_->hudArt, textureEncoder_.get());   // the HUD art the recorder was made with (`openDevice`): a race with other sheets swaps them in (playtest 2 A)
    RaceOptions loadOptions = sized_;
    loadOptions.threads = options_.threads;   // the cinematic's load is long done by the time a race is asked for: the races take every thread
    PlayerRaces& players = races_->handToPlayers(loadOptions, discPath(options_), options_.vibration(), rumbleSink(), ring, clock_, *playerGpu_, options_.holdsLateLoads());   // played by hand: a late load holds the wait
    // The game's race loader loads over the menus' data: the menus' car sets go at the first tick of each race's wait (memory audit 2026-12-10, A); the menus build them again when they next name cars.
    // A race draws none of the screens' pictures (the logo's, the title's, the loading screen's and the menus' layers, trail and silhouette): they go when it begins (C); the screens make them again
    // (the pause menu's overlay, drawn through the menus' recorder, makes its HUD target and layer again while it is open).
    PlayerRaces& races = raceHooks_.emplace(players, RaceLoadMoments{.waitBegins = [this]() { return menuPainter_ ? menuPainter_->dropSets() : core::done(); },
                                                                       .raceBegins = [this]() {
                                                                         if (screens_) screens_->releasePictures();
                                                                       }});
    if (host_) host_->onGraphicsChoice([this](GraphicsChoice which, bool on) {
      if (which == GraphicsChoice::TextureFiltering && menuPainter_) menuPainter_->setTextureFiltering(on);   // the menus' 3D scenes too, from their next build
      if (which == GraphicsChoice::TextureCompression && menuPainter_) menuPainter_->setTextureCompression(on, textureEncoder_.get());
      return races_->useGraphicsChoice(which, on);
    });   // the settings menu's texture filtering, ray tracing and lighting: the races loaded from now on
    if (host_) host_->onExtraChaseCamera([this](bool on) {
      if (flowTrack_) flowTrack_->refuse("the settings menu changed the extra chase camera at flow tick " + std::to_string(lead_ ? lead_->lead.ticks() : 0) + ": the races it loads are not those of the recording's start");
      return races_->useExtraChaseCamera(on);
    });   // the settings menu's change: the races loaded from now on
    const FlowParts parts{.logoData = flowRun_->screens.logo,
                          .titleWords = flowRun_->screens.title.words,
                          .libraryRandom = libraryRandom,
                          .startAtTick = options_.browse && !options_.pressStartAt ? std::optional<std::uint64_t>(0) : options_.pressStartAt,   // the browser has no one at the title: Start is pressed from the first tick
                          .loadingWords = &flowRun_->screens.loading.words,
                          .demoSource = &*stage_,
                          .cinematicPlan = cinematic_ ? &cinematic_->plan : nullptr,
                          .cinematicStream = sound_.music != nullptr ? flowRun_->cinematicMusic.get() : nullptr,
                          .cinematicSource = cinematic_ ? cinematic_->stage.get() : nullptr,
                          .races = &races,
                          .music = &races_->musicWord(),
                          .script = options_.script,
                          .play = flowTrack_->played(),
                          .record = flowTrack_->writer(),
                          .menuArrival = menuLoader_.get(),   // the menus' entry asks for them (fast boot C)
                          .holdLateMenus = options_.holdsLateLoads(),  // played by hand: late menus hold the entry; otherwise it waits for them, so the ticks never depend on the load
                          .screenSound = screenSound_.get(),
                          .problems = &problems_};
    auto lead = FlowLead::make(parts);
    if (!lead.ok()) return core::failed(lead.error);
    lead_ = std::move(lead.value);
    return core::done();
  }

  // A race alone ends at its source's ticks; a flow run has no end of its own (its races are the player's: one ends in a finish, another is left) and stops after `--ticks` race ticks, all its races together, or when the window is closed.
  std::uint64_t limit() { return options_.flow ? options_.maxTicks : std::min(races_->inPlace()->source().ticks(), options_.maxTicks); }

  // A replayed flow ends at the last tick the recording has controls for, or at the last picture asked for if that is sooner.
  std::optional<std::uint64_t> flowLimit() const { return flowTrack_->limit(options_.flowShots); }

  int play() {
    if (options_.settingsHold) holdScript_.emplace(hold_, *options_.settingsHold);   // the developer's hold: advanced from the host's pump, by the ticks as `--press` counts them (the flow's, else the loop's own race's)
    if (menuScript_) {   // a developer's menu opens at a tick that must be the same in every run: its pictures are waited for
      if (const core::Status made = overlayPictures_->waitAndMake(*device_); !made.ok()) return reportError(made.error);
    }
    if (holdScript_ || settingsOverlay_) host_->setHolders([this] { holdersStep(); });
    std::optional<FlowShotPacer> shots;   // `--flow-shots`: the pictures of listed flow ticks, read before they are shown
    if (!options_.flowShots.empty()) shots.emplace(*presenter_, *device_, options_.flowShots, options_.out, [this] { return lead_ ? lead_->lead.ticks() : 0; });
    render::FramePacer& pacer = shots ? static_cast<render::FramePacer&>(*shots) : static_cast<render::FramePacer&>(*presenter_);
    const RaceLoop loop{.race = races_->loopRace(),
                        .pacer = pacer,
                        .sink = *pictures_,
                        .host = *host_,
                        .log = *log_,
                        .clock = clock_,
                        .limit = limit(),
                        .playedByHand = options_.playedByHand(),
                        .lead = lead_ ? &lead_->lead : nullptr,
                        .flowMusic = sound_.music,
                        .hold = &hold_,
                        .overlay = overlayPictures_.get(),
                        .flowLimit = flowLimit()};
    auto totals = runRaceLoop(loop);
    if (settingsOverlay_) settingsOverlay_->closeIfOpen();   // a window closed with the menu up: what the player changed is written all the same
    device_->flush();   // the GPU is done: the last frames' times are in
    const std::string logProblem = log_->finish();
    const int code = finish(totals, logProblem);
    if (code != 0 || !shots) return code;
    if (!shots->error().empty()) return reportError(shots->error());
    if (!shots->left().empty()) return reportError("--flow-shots: the run ended before the flow's tick " + std::to_string(*shots->left().begin()));
    return 0;
  }

  // The end of a run: the races are closed (the controller stops vibrating) and recorded, what the run did is said, and the exit code is made. A failure of the loop, of the explicit recording or of the frame log is an error.
  int finish(const core::Outcome<LoopTotals>& totals, const std::string& logProblem) {
    const RacesEnd ended = races_->finish();
    const std::string flowProblem = endFlowTrack();   // (written however the run ended: a file that says it cannot be played is an answer too)
    if (!totals.ok()) return reportError(totals.error);
    if (!flowProblem.empty()) return reportError(flowProblem);
    if (const std::string problem = reportRecordings(ended.recorded, lead_ ? 0 : ended.ticks); !problem.empty()) return reportError(problem);
    if (sound_.music != nullptr) std::printf("%s\n", sound_.music->summary().c_str());
    if (lead_) {
      std::printf("the player's race in place: %llu ticks, replay hash %s; %u races recorded; the flow ended in %s\n", static_cast<unsigned long long>(ended.ticks), core::toHex16(ended.replayHash).c_str(),
                  ended.recordedRaces, modeName(lead_->lead.mode()));
    }
    if (RaceStage* race = races_->inPlace(); race != nullptr && race->sound() != nullptr) std::printf("%s\n", race->sound()->summary().c_str());
    if (lead_) std::printf("flow: %llu ticks, %llu of them the race's\n", static_cast<unsigned long long>(lead_->lead.ticks()), static_cast<unsigned long long>(lead_->lead.raceTicks()));
    if (screens_ != nullptr) {
      if (const ModeBandPictures::Stats* band = screens_->modeBandStats(); band != nullptr && band->writes != 0) {
        std::printf("menus: %s\n", band->summary().c_str());
      }
    }
    printSummary(totals.value, ended.ticks, ended.replayHash, *presenter_, *device_);
    if (!logProblem.empty()) return reportError("the frame log: " + logProblem);
    return raceExitCode(totals.value.verdict, options_.expect);
  }

  // The controller's motors, which the first race is made with before the window's host exists (`rumble_` forwards to it once there is one); none when the vibration is off.
  RumbleSink* rumbleSink() { return options_.vibration() == Vibration::On ? &rumble_ : nullptr; }

  const RaceOptions& options_;
  std::unique_ptr<FlowTrackSession> flowTrack_;   // `--record-flow` and `--play-flow` (flow_track_session.h): declared first so that a replay's scratch career goes last
  bool vrrOff_ = false;   // --vrr or the ini's vrr on a system without tearing presents (the Mac): the display's own pacing (`vrrDegradesWithoutTearing`)
  PacingRequest requestOf(bool tearingAvailable) const { PacingRequest r = pacingRequestOf(options_, tearingAvailable); r.variableRefresh = r.variableRefresh && !vrrOff_; return r; }
  DialogProblemSink problems_{options_.playedByHand()};   // a race given up for want of memory is told here (a dialog in a run someone plays), and the flow goes back to the menus
  RaceOptions sized_;   // the options with the picture's size and the threads the races take
  // The run's store of compressed textures (null: none), before every load that uses it; a run played by hand has it even with compression off, since the settings menu can turn it on.
  std::unique_ptr<render::DeviceTextureEncoder> textureEncoder_ = textureEncoderFor(options_.textureCompression || options_.playedByHand(), options_.adapter);
  RaceRecordings recordings_;
  PreciseClock clock_;
  std::unique_ptr<LaunchSplash> splash_;   // the launch window, from the start of `run` until the window is shown
  std::unique_ptr<Window> window_;
  std::optional<FlowRun> flowRun_;   // the flow's run: the screens' data, the demo selector's first plan, the default race's start word and HUD art (no race: P2, P3)
  std::unique_ptr<MenuSound> screenSound_;   // the logo's, the title's and the menus' sound (made at the start); before the sound output, which lends it the ring and takes it back when it goes
  RumbleRelay rumble_;
  std::unique_ptr<rhi::Device> device_;
  std::unique_ptr<rhi::Swapchain> chain_;
  // The output-sized parts the window's recorders share (the race's, the demos', the menus' scenes' and the cinematic's; memory audit 2026-12-10, D): one draws at a time. The pool holds no part itself.
  std::shared_ptr<render::FrameTargetPool> targetPool_ = render::makeFrameTargetPool();
  std::optional<render::FrameRecorder> recorder_;
  std::unique_ptr<render::FrameRecorder> demoRecorder_;
  std::unique_ptr<MenuLoader> menuLoader_;   // the game's menus, from the worker: their data, career and parts; before the recorder that draws their pictures (which only reads the sheets the setup holds)
  // Made when the menus arrive (`arrive`), declared here, before the guard, so that they are released with the GPU idle.
  std::optional<render::MenuRecorder> menuArtRecorder_;   // the game's menus' pictures
  std::unique_ptr<MenuScenePainter> menuPainter_;          // their 3D scenes (after the recorder it draws the 2D with: released before it)
  std::unique_ptr<ScreenPictures> screens_;
  std::unique_ptr<SettingsOverlay> settingsOverlay_;      // the settings menu's state (made with the presentation); its pictures read it
  std::unique_ptr<OverlayPictures> overlayPictures_;      // its pictures and the recorder they draw with: released with the GPU idle, before the menu's state
  std::optional<FlushOnExit> flush_;
  std::optional<CinematicLive> cinematic_;   // the opening cinematic's plan, pictures and stage (its scene is dropped and loaded again, P4; the stage is released before the pictures it draws through)
  render::Settings cinematicSettings_;             // what the city is loaded for
  std::optional<render::SwapchainPresenter> presenter_;
  SoundOutput sound_;   // after the flow's run, so that the ring and the device go before the music that borrows the ring; before the races, whose sound writes to the ring
  std::optional<Log> log_;
  std::optional<RecorderSink> pictures_;
  std::optional<WindowHost> host_;
  std::optional<RecorderSceneGpu> demoGpu_;
  std::optional<DemoStage> stage_;
  std::optional<RecorderSceneGpu> playerGpu_;
  std::unique_ptr<FlowLead> lead_;
  RunHold hold_;                           // the run's hold (host/run_hold.h): what the settings overlay will switch; the developer's `--settings-hold` does it by its script now
  std::optional<HoldScript> holdScript_;   // `--settings-hold`
  std::optional<MenuScript> menuScript_;   // `--settings-menu-at`
  std::optional<RunRaces> races_;   // last: released first (see the comment of the class)
  std::optional<RaceLoadHooks> raceHooks_;   // the player's races of `races_` with the menus' sets dropped at each wait and the screens' pictures at each race's start (after it: released before them)
};

int run(const RaceOptions& options) { return LiveRun(options).run(); }

}  // namespace

int runLive(const RaceOptions& options, FailureSlot& failures) { return guarded(run, options, failures); }

}  // namespace kamata::host::live
