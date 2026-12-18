#include "host/player_stage.h"

#include <string>
#include <utility>

#include "host/loading_constants.h"
#include "host/prepared_race.h"
#include "sim/pause_choice.h"

namespace kamata::host {

namespace {

// The same race to the last word: the start blocks encode equal.
bool sameRace(const RaceStart& a, const RaceStart& b) { return encodeRaceStart(a) == encodeRaceStart(b); }

// The same pads' set-ups to the last byte (the record block of a replay's controls).
bool samePads(const sim::PadSetups& a, const sim::PadSetups& b) { return sim::padSetupsToRecords(a) == sim::padSetupsToRecords(b); }

}  // namespace

PlayerStage::PlayerStage(std::unique_ptr<RaceStage> first, MusicWord& music, const RaceOptions& options, std::string disc, Vibration vibration, RumbleSink* rumble, AudioRing* ring,
                         RaceRecordings recordings, const core::Clock& clock, SceneGpu& gpu, bool holdLateLoad)
    : current_(std::move(first)), gpu_(gpu), music_(music), options_(options), disc_(std::move(disc)), vibration_(vibration), rumble_(rumble), ring_(ring), recordings_(std::move(recordings)), clock_(clock),
      swap_(gpu, holdLateLoad, options.refusesRayTracingDowngrade()) {
  if (ring_ != nullptr && current_ && current_->sound() != nullptr) current_->sound()->borrowOutput(*ring_);
  if (current_) music_.set(current_->session().state().race.trackChoice);   // (the race in place was chosen elsewhere: its track is the word)
}

std::unique_ptr<RaceStage> PlayerStage::makeStage(PreparedRace race) const {
  if (ring_ != nullptr && race.sound) race.sound->borrowOutput(*ring_);
  return std::make_unique<RaceStage>(std::move(race), rumble_, recordings_.any(), options_.devWinKey);
}

// The load of the race `start` names on another thread: its data, session, frame builder and sound (its scene is staged for the GPU there too).
void PlayerStage::launch(const RaceStart& start) {
  launched_ = true;
  launchedTeamName_ = teamName_;
  swap_.launch([options = options_, disc = disc_, start = withSounds(start), vibration = vibration_, pads = pads_, teamName = teamName_, &clock = clock_]() -> core::Outcome<std::unique_ptr<PreparedRace>> {
    using Result = core::Outcome<std::unique_ptr<PreparedRace>>;
    auto made = prepareRaceOf(start, vibration, options, disc, clock, pads ? &*pads : nullptr, teamName);
    if (!made.ok()) return Result::failure(made.error);
    return Result::success(std::make_unique<PreparedRace>(std::move(made.value)));
  });
}

void PlayerStage::load(const RaceStart& start) {
  music_.set(start.config.trackChoice);   // the menus' card (or the default race) wrote the game's word, and the set-up copies it to the race's track: the word is that track
  if (current_ && !inPlaceRetired_ && current_->ticks() == 0 && !current_->closed() && sameRace(current_->source().start(), withSounds(start)) &&
      samePads(current_->source().setups(), playerPadSetups(vibration_, pads_ ? &*pads_ : nullptr)) && inPlaceTeamName_ == teamName_) {   // the race in place is that race, with these controls, volumes (its start block holds them) and team name, and has not run: nothing to load
    swap_.keepInPlace();
    return;
  }
  launch(start);
}

// The race in place's own start words, with the track the game's word holds now: a restart is the race again, from the load, and the set-up `0x213D58` copies `0x1DC0040` to the race's track at every start
// (a track picked on the pause's sound page is the Retry's).
// The word comes from the pause's data (the sound page), so it is checked where it is used: a word that is no track of the game fails the restart (the sim only checks the track is not negative).
core::Status PlayerStage::reload() {
  if (!sim::isMusicWord(music_.get())) return core::failed("the music word " + std::to_string(music_.get()) + " is no track of the game (-1 none, 0 to 13)");
  RaceStart start(current_->source().start());
  start.config.trackChoice = music_.get();
  launch(start);
  return core::done();
}

bool PlayerStage::poll() {
  if (launched_ && current_ && !inPlaceRetired_) {   // the wait is in front: the race in place is not drawn again (P6), its scene goes before the new one is staged
    gpu_.retire();
    inPlaceRetired_ = true;
  }
  return swap_.poll(kPlayerWaitTicks);
}

core::Status PlayerStage::finish() {
  // (a race whose HUD pictures differ, the next course's map, has them swapped in with its scene by the GPU side: `live::RecorderSceneGpu`, playtest 2 A)
  launched_ = false;
  // (the builder follows the window's size when it next builds, `RaceLoop`; with no race in place the load's size is the run's)
  auto fresh = current_ ? swap_.finish(current_->frames().settings().renderWidth, current_->frames().settings().renderHeight) : swap_.finish(options_.width, options_.height);
  if (!fresh.ok()) return core::failed(fresh.error, fresh.kind);
  if (fresh.value == nullptr) return core::done();   // the race in place was the one chosen
  inPlaceRetired_ = false;   // the new race's scene is in place
  inPlaceTeamName_ = launchedTeamName_;
  if (!current_) {   // the first race of the run
    current_ = makeStage(std::move(*fresh.value));
    written_ = false;
    return core::done();
  }
  write();   // a race that was replaced before its end was announced is still a race recorded
  current_->close();
  std::unique_ptr<RaceStage> old = std::move(current_);
  current_ = makeStage(std::move(*fresh.value));
  ++raceNumber_;
  written_ = false;
  swap_.freeLater(std::move(old));
  return core::done();
}

void PlayerStage::ended(flow::ScreenExit exit) {
  if (!current_) return;
  if (exit != flow::ScreenExit::Finished && exit != flow::ScreenExit::RoundFinished && current_->sound() != nullptr) current_->sound()->stopAll();   // the simulation does not stop the sound of a race left by the menu (D1003)
  write();
}

void PlayerStage::close() {
  if (!current_) return;
  current_->close();
  write();
}

void PlayerStage::write() {
  if (written_ || !current_ || current_->recordedTicks() == 0) return;
  written_ = true;
  const RecordingReport done = writeRecording(recordings_, raceNumber_, current_->recording());
  report_.written.insert(report_.written.end(), done.written.begin(), done.written.end());
  report_.warnings.insert(report_.warnings.end(), done.warnings.begin(), done.warnings.end());
  if (report_.error.empty()) report_.error = done.error;
  ++recorded_;
}

}  // namespace kamata::host
