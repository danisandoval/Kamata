// The production new-record initialiser (assets::readRecordInitialiserSource + career::initialise_slot, docs/status/k8/c3.md) against the test module's interpreter of the game's own function `0x27A3E8`, over the
// user's executable: every byte of the slot and every byte of the written mask equal, for the three difficulties and for several contents of the slot the function runs over (zero, a record an earlier run left, bytes
// at random). Needs the executable (KAMATA_MENU_EXE or KAMATA_DISC_FOLDER/SLUS_200.02); without it the test is skipped (exit 77), never passed.
#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "assets/executable_image.h"
#include "assets/record_initialiser.h"
#include "assets/release.h"
#include "career/codec.h"
#include "career/record_initialiser.h"
#include "check.h"
#include "host/file_save_store.h"
#include "menu/exe_image.h"

using namespace kamata;

int g_failures = 0;

namespace {

using Slot = std::array<std::uint8_t, career::kSlotSize>;

// A small deterministic generator for the slot contents (not a game value).
std::uint32_t next(std::uint32_t& state) {
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

int firstDifference(const Slot& a, const Slot& b) {
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i] != b[i]) return static_cast<int>(i);
  return -1;
}

}  // namespace

int main() {
  const std::string path = menutest::ExeImage::pathFromEnvironment();
  std::string error;
  menutest::ExeImage oracle;
  if (path.empty() || !oracle.open(path, error)) {
    std::printf("skipped: no executable (%s)\n", error.c_str());
    return 77;
  }
  std::ifstream file(path, std::ios::binary);
  std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  auto image = assets::ExecutableImage::parse(std::move(bytes));
  CHECK(image.ok());
  if (!image.ok()) return 1;
  const assets::ReleaseInfo& release = assets::knownReleases()[0];
  const auto source = assets::readRecordInitialiserSource(image.value, release.recordInitialiser);
  if (!source.ok()) std::printf("FAIL: the reader: %s\n", source.error.c_str());
  CHECK(source.ok());
  if (!source.ok()) return 1;

  std::vector<Slot> previous;
  previous.push_back(Slot{});   // the slot zeroed
  Slot earlier{}, earlierWritten{};
  CHECK(menutest::runRecordInitialiser(oracle, Slot{}, 2, earlier, earlierWritten, error));
  previous.push_back(earlier);   // a record an earlier New Entry left (the other difficulty)
  std::uint32_t state = 0x2545F491u;
  for (int n = 0; n < 24; ++n) {
    Slot random{};
    for (std::uint8_t& b : random) b = static_cast<std::uint8_t>(next(state));
    previous.push_back(random);
  }

  int runs = 0;
  for (const Slot& before : previous) {
    for (int difficulty = 0; difficulty < 3; ++difficulty) {
      Slot want{}, wantWritten{}, got = before, gotWritten{};
      if (!menutest::runRecordInitialiser(oracle, before, difficulty, want, wantWritten, error)) {
        std::printf("FAIL: the oracle's run: %s\n", error.c_str());
        ++g_failures;
        continue;
      }
      got[0x1D] = static_cast<std::uint8_t>(difficulty);
      const core::Status ran = career::initialise_slot(source.value, got, gotWritten);
      CHECK(ran.ok());
      const int bad = firstDifference(want, got), badMask = firstDifference(wantWritten, gotWritten);
      if (bad >= 0) std::printf("FAIL: difficulty %d, run %d: first slot difference at 0x%X (oracle 0x%02X, port 0x%02X)\n", difficulty, runs, bad, want[static_cast<std::size_t>(bad)], got[static_cast<std::size_t>(bad)]);
      if (badMask >= 0) std::printf("FAIL: difficulty %d, run %d: first mask difference at 0x%X\n", difficulty, runs, badMask);
      CHECK(bad < 0);
      CHECK(badMask < 0);
      CHECK(got[0x83] == 99);   // the header's "no.99"
      ++runs;
    }
  }

  // The defaults of the three difficulties as the host makes them: the difficulty's tables differ, the points are 99.
  const auto defaults = career::make_record_defaults(source.value);
  CHECK(defaults.ok());
  if (defaults.ok()) {
    CHECK(defaults.value.templates[0].team_number == 99);
    CHECK(!(defaults.value.templates[0] == defaults.value.templates[1]));
    CHECK(!(defaults.value.templates[1] == defaults.value.templates[2]));
  }
  // The save path: a record New Entry makes (the defaults over a previous record, the names the player typed) round-trips through the codec and through Kamata's file store.
  if (defaults.ok()) {
    for (std::int8_t difficulty = 0; difficulty < 3; ++difficulty) {
      career::Record made = career::fresh_record(defaults.value, career::Record{}, difficulty);
      made.name_long = {'S', 'O', 'L', 'V', 'A', 'L', 'O', 'U'};
      made.name_short = {'R', 'T', 'S'};
      CHECK(career::decode_record(career::encode_record(made)) == made);
      const std::string saved = "career_record_initialiser_tmp.kcf";
      std::remove(saved.c_str());
      host::FileSaveStore store(saved);
      CHECK(store.save(1, made).ok());
      host::FileSaveStore reopened(saved);
      const auto back = reopened.load(1);
      CHECK(back.ok() && back.value == made);
      std::remove(saved.c_str());
    }
  }
  std::printf("record initialiser: %d runs against the oracle's interpreter, %d failures\n", runs, g_failures);
  return g_failures == 0 ? 0 : 1;
}
