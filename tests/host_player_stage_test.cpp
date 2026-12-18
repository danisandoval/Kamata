// The player's races one after the other over the user's disc (src/host/player_stage.h, race-flow-host.md 3 and 6; register D1045): a choice equal to the race prepared at the start loads nothing; a restart is a fresh load whose
// replay hash over its first M ticks equals the first race's over its own (the check of race-flow-host.md 6); the race that ended is recorded as `f.krpl` and the next as `f.2.krpl`, with `last_race.krpl` the last; the sound of a
// race left is stopped; a load that fails leaves the race in place whole. Skipped, never passed, without KAMATA_DISC_CHD or KAMATA_DISC_FOLDER (exit code 77). No window and no device.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <set>
#include <stdexcept>
#include <string>

#include "check.h"
#include "core/clock.h"
#include "host/default_race.h"
#include "host/file_bytes.h"
#include "host/player_stage.h"
#include "host/prepared_race.h"
#include "host/race_recordings.h"

int g_failures = 0;

using namespace kamata;

namespace {

constexpr std::uint64_t kTicks = 240, kLonger = 400;

// The GPU side with no device: it counts what the stage asks of it.
// It also knows when it is gone: a call on a GPU that has been destroyed (the stage's loader outliving it) is counted in `g_afterDeath`.
std::mutex g_liveMutex;
std::set<const void*> g_live;
std::atomic<int> g_afterDeath{0};

class FakeGpu final : public host::SceneGpu {
 public:
  host::TextureCompressionLoad textureCompression() const override { return {}; }   // (no device)
  FakeGpu() {
    std::lock_guard<std::mutex> lock(g_liveMutex);
    g_live.insert(this);
  }
  ~FakeGpu() {
    std::lock_guard<std::mutex> lock(g_liveMutex);
    g_live.erase(this);
  }
  std::unique_ptr<host::PreparedScene> prepare(const host::FrameBuilder&) override {
    {
      std::lock_guard<std::mutex> lock(g_liveMutex);
      if (g_live.count(this) == 0) ++g_afterDeath;
    }
    ++prepared;
    return std::make_unique<host::PreparedScene>();
  }
  bool upload(host::PreparedScene&, std::uint32_t) override {
    ++uploads;
    return true;
  }
  void commit(host::PreparedScene&) override {
    if (throwCommit) throw std::runtime_error("commit");
    ++committed;
  }
  void retire() override { ++retired; }
  int prepared = 0, uploads = 0, committed = 0, retired = 0;
  bool throwCommit = false;
};

void run(host::RaceStage& stage, std::uint64_t until) {
  while (stage.ticks() < until) {
    const host::TickResult result = stage.tick(std::nullopt, std::nullopt);
    CHECK(result.kind == host::TickKind::Stepped);
    if (result.kind != host::TickKind::Stepped) return;
  }
}

void thePathsOfTheRecordings() {
  CHECK(host::recordingPathOf("f.krpl", 1) == "f.krpl" && host::recordingPathOf("f.krpl", 2) == "f.2.krpl" && host::recordingPathOf("f.krpl", 11) == "f.11.krpl");
  CHECK(host::recordingPathOf("noext", 3) == "noext.3" && host::recordingPathOf("", 3).empty());
  CHECK(std::filesystem::path(host::recordingPathOf("dir/a.b.krpl", 2)).filename() == "a.b.2.krpl");
}

}  // namespace

int main() {
  thePathsOfTheRecordings();
  host::RaceOptions options;
  options.threads = 8;
  options.rumble = false;   // the races prepared here have the vibration off, like the stages' (`Vibration::Off`): the stage keeps a race in place only when its pads' set-up is the one a load would make
  const std::string disc = host::discPath(options);
  if (disc.empty()) {
    std::printf("no disc: skipped\n");
    return g_failures == 0 ? 77 : 1;
  }
  const core::CounterClock clock;
  auto prepared = host::prepareRace(options, disc, clock);
  CHECK(prepared.ok());
  if (!prepared.ok()) return 1;
  const std::filesystem::path work = std::filesystem::temp_directory_path() / "kamata_player_stage_test";
  std::filesystem::remove_all(work);
  std::filesystem::create_directories(work);
  const host::RaceRecordings recordings{(work / "f.krpl").string(), (work / "last_race.krpl").string()};
  FakeGpu gpu;
  host::MusicWord music;   // the run's word (the composition root's): each stage below puts its race in place's track in it
  host::PlayerStage races(std::make_unique<host::RaceStage>(std::move(prepared.value), nullptr, true), music, options, disc, host::Vibration::Off, nullptr, nullptr, recordings, clock, gpu, false);

  // The race prepared at the start is the default choice and has not run: nothing is loaded for it.
  host::RaceStage* const first = &races.stage();
  races.load(host::defaultRaceStart());
  CHECK(races.poll() && races.finish().ok() && &races.stage() == first && gpu.prepared == 0 && gpu.committed == 0 && gpu.retired == 0);   // (kept: its scene stays)

  // It runs; its hash at tick M is the reference. It runs on, is left (the pause menu's quit), and is recorded.
  run(*first, kTicks);
  const std::uint64_t reference = first->replay().value();
  run(*first, kLonger);
  first->close();
  races.ended(flow::ScreenExit::Left);
  CHECK(races.recordedRaces() == 1 && std::filesystem::exists(work / "f.krpl") && std::filesystem::exists(work / "last_race.krpl"));
  const auto firstFile = host::readFileBytes((work / "f.krpl").string());
  CHECK(firstFile.ok());

  // A restart is a fresh load of the same start: not the stage in place, its scene staged and committed, and its first M ticks have the first race's hash (the sound loader's draws, the frame word and the random state are as at
  // a first start).
  // The race in place's scene is retired at the wait's first tick, before the new one is staged (P6: one race scene on the GPU), once.
  CHECK(races.reload().ok());
  while (!races.poll()) {}
  CHECK(gpu.retired == 1);
  CHECK(races.finish().ok());
  host::RaceStage& second = races.stage();
  CHECK(&second != first && second.ticks() == 0 && !second.closed() && gpu.prepared == 1 && gpu.committed == 1 && gpu.retired == 1);
  run(second, kTicks);
  CHECK(second.replay().value() == reference);
  second.close();
  races.ended(flow::ScreenExit::Restart);
  CHECK(races.recordedRaces() == 2 && std::filesystem::exists(work / "f.2.krpl"));
  const auto secondFile = host::readFileBytes((work / "f.2.krpl").string());
  const auto lastFile = host::readFileBytes((work / "last_race.krpl").string());
  CHECK(secondFile.ok() && lastFile.ok() && secondFile.value == lastFile.value && secondFile.value != firstFile.value);   // the last race is the second; the second recorded fewer ticks

  // A scene that cannot be committed fails the swap and leaves the race in place whole.
  CHECK(races.reload().ok());
  races.poll();   // the wait's first tick: the race in place's scene goes (P6)
  CHECK(gpu.retired == 2);
  gpu.throwCommit = true;
  const core::Status failed = races.finish();
  CHECK(!failed.ok() && &races.stage() == &second && races.stage().ticks() == kTicks);
  CHECK(races.poll() && gpu.retired == 2);   // a poll after the failed swap retires nothing more (no load in progress)
  races.close();

  // A Retry starts from the game's music word, not from the track the first start had (round 3 B1): the pause's sound page wrote 7 (`GamePause` writes the word, which `host_game_pause --race` checks), and the
  // set-up `0x213D58` copies the word to the race's track at every start.
  {
    auto first = host::prepareRace(options, disc, clock);
    CHECK(first.ok());
    if (!first.ok()) return 1;
    FakeGpu retryGpu;
    host::MusicWord word;
    host::PlayerStage retry(std::make_unique<host::RaceStage>(std::move(first.value), nullptr, false), word, options, disc, host::Vibration::Off, nullptr, nullptr, host::RaceRecordings{}, clock, retryGpu, false);
    CHECK(retry.stage().session().state().race.trackChoice == 0 && word.get() == 0);   // the race in place was started with the designed race's track, which is the word
    // Issue #29: the career's team name is the signs' name, and a race in place prepared with another name is loaded again (named after none, then none after named), not kept.
    const std::string defaultName = retry.stage().frames().hudArt().signTexts.rival;
    const host::RaceStart sameStart = retry.stage().source().start();
    for (const std::string& name : {std::string("KAMATA RT"), std::string()}) {
      host::RaceStage* const before = &retry.stage();
      retry.useTeamName(name);
      retry.load(sameStart);
      while (!retry.poll()) {}
      CHECK(retry.finish().ok() && &retry.stage() != before && retry.stage().frames().hudArt().signTexts.rival == (name.empty() ? defaultName : name));
    }
    host::RaceStage* const kept = &retry.stage();
    retry.load(sameStart);   // the same name again: kept
    while (!retry.poll()) {}
    CHECK(retry.finish().ok() && &retry.stage() == kept);
    run(retry.stage(), 20);
    word.set(7);
    CHECK(retry.reload().ok());
    while (!retry.poll()) {}
    CHECK(retry.finish().ok());
    CHECK(retry.stage().session().state().race.trackChoice == 7 && retry.stage().source().start().config.trackChoice == 7 && word.get() == 7);
    // S3: the word comes from the pause's data, so a word that is no track of the game fails the restart where it is used (nothing is loaded): the race in place stays.
    for (const std::int32_t bad : {-2, 14, 0x7FFFFFFF}) {
      word.set(bad);
      const core::Status refused = retry.reload();
      CHECK(!refused.ok() && refused.error.find("is no track of the game") != std::string::npos && retry.stage().session().state().race.trackChoice == 7);
    }
    retry.close();
  }

  // A fresh race whose HUD sheets differ from the ones in place (the Grand Prix's next round: another course's map) is taken, not refused (playtest 2 A, where the refusal ended the owner's run): the stage hands
  // the swap to the GPU side, whose commit puts the sheets in place with the scene (`live::RecorderSceneGpu`; not run by a test: `render_hud_pass_gpu` proves the pass's swap of sheets, not the recorder's).
  auto other = host::prepareRace(options, disc, clock);
  CHECK(other.ok());
  if (!other.ok()) return 1;
  assets::HudArt& art = const_cast<assets::HudArt&>(other.value.frames->hudArt());   // this stage's recorder is the one made with the changed sheet
  CHECK(!art.sheets.empty() && !art.sheets[0].rgba.empty());
  art.sheets[0].rgba[0] ^= 0xFF;
  FakeGpu otherGpu;
  const host::RaceRecordings oddRecordings{(work / "odd.krpl").string(), (work / "odd_last.krpl").string()};
  host::PlayerStage odd(std::make_unique<host::RaceStage>(std::move(other.value), nullptr, true), music, options, disc, host::Vibration::Off, nullptr, nullptr, oddRecordings, clock, otherGpu, false);
  host::RaceStage* const inPlace = &odd.stage();
  run(*inPlace, kTicks);
  CHECK(odd.reload().ok());
  while (!odd.poll()) {}
  const core::Status taken = odd.finish();
  CHECK(taken.ok() && &odd.stage() != inPlace && odd.stage().ticks() == 0);
  CHECK(otherGpu.prepared == 1 && otherGpu.committed == 1 && odd.recordedRaces() == 1 && std::filesystem::exists(work / "odd.krpl"));
  odd.close();

  // A run that holds the wait (played by hand) and a load later than the wait (docs/status/k8/memory.md P5): the wait is held until every copy is submitted; while its animation runs the copies go in slices
  // (a copy ring with no room says "not all submitted"), and once the animation is over (the black tick held) the copies go a couple of the ring's rounds a tick (`upload` with 0 slices, which waits for the ring's room).
  {
    struct FullRing final : host::SceneGpu {
      host::TextureCompressionLoad textureCompression() const override { return {}; }
      std::unique_ptr<host::PreparedScene> prepare(const host::FrameBuilder&) override { return std::make_unique<host::PreparedScene>(); }
      bool upload(host::PreparedScene&, std::uint32_t slices) override {
        lastSlices = slices;
        return slices == 0;   // the ring never has room for all in a slice: only the held wait's rounds (here: one) end it
      }
      void commit(host::PreparedScene&) override {}
      void retire() override {}
      std::uint32_t lastSlices = 99;
    } ring;
    host::RaceSwap swap(ring, true);
    swap.launch([&]() -> core::Outcome<std::unique_ptr<host::PreparedRace>> {
      auto made = host::prepareRace(options, disc, clock);
      if (!made.ok()) return core::Outcome<std::unique_ptr<host::PreparedRace>>::failure(made.error);
      return core::Outcome<std::unique_ptr<host::PreparedRace>>::success(std::make_unique<host::PreparedRace>(std::move(made.value)));
    });
    constexpr std::uint32_t kWait = 20;
    std::uint32_t polls = 1;
    while (!swap.poll(kWait) && polls < 1000) {
      CHECK(ring.lastSlices != 0);   // while the copies are not all submitted, none went at once before the animation's end
      ++polls;
      std::this_thread::sleep_for(std::chrono::milliseconds(50));   // a load of about 2 s: longer than the wait's 20 ticks
    }
    CHECK(polls > kWait && ring.lastSlices == 0);   // held past the animation, then the held rounds
    CHECK(swap.finish(640, 448).ok());
  }

  // The run ending during the wait (the window closed): the stage joins its load before the GPU it stages on is destroyed, so the loader never calls a GPU that is gone.
  {
    auto third = host::prepareRace(options, disc, clock);
    CHECK(third.ok());
    if (!third.ok()) return 1;
    FakeGpu shortLived;
    {
      host::PlayerStage waiting(std::make_unique<host::RaceStage>(std::move(third.value), nullptr, false), music, options, disc, host::Vibration::Off, nullptr, nullptr, host::RaceRecordings{}, clock, shortLived, false);
      CHECK(waiting.reload().ok());   // the load is in flight when the stage goes
    }
  }
  CHECK(g_afterDeath == 0);
  std::filesystem::remove_all(work);
  return g_failures == 0 ? 0 : 1;
}
