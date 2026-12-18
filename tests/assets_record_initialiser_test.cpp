// The reader of the new-record initialiser's data (src/assets/record_initialiser.h) over a made-up executable: a function of ten words whose bytes the row hashes, tables with a distinct word at every place, and
// the refusals (a wrong hash, a function the image does not hold, a return that is not where the length says, a constant word that is not the instruction the row means, a table past the image, an unterminated string).
// No byte of the game is in it.
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "assets/record_initialiser.h"
#include "check.h"
#include "core/hash.h"
#include "load_test_support.h"

using namespace kamata;
using namespace kamata::assets;

int g_failures = 0;

namespace {

constexpr std::uint32_t kProgram = 0x200000, kFunction = kProgram, kInstructions = 10, kData = kProgram + 0x100;
constexpr std::uint32_t kOriBeef = 0x3408BEEF, kAddiuMinus5 = 0x2402FFFB, kLuiHigh = 0x3C090012, kOriLow = 0x35293456, kJumpReturn = 0x03E00008;

// The function: `addiu`, `ori`, `lui`, `ori`, four nops, `jr $ra`, its delay slot, padding: index 7 is the return, as the length says.
std::vector<std::uint32_t> functionWords() { return {kAddiuMinus5, kOriBeef, kLuiHigh, kOriLow, 0, 0, 0, kJumpReturn, 0, 0}; }

struct Made {
  std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(0x2000, 0);
  RecordInitialiserRelease row;
  std::uint32_t cursor = kData;

  void putWord(std::uint32_t address, std::uint32_t value) { load_test::put(bytes, address - kProgram, value, 4); }
  // A table of `words` words, word i holding `seed + i`; returns its address.
  std::uint32_t table(std::uint32_t words, std::uint32_t seed) {
    const std::uint32_t at = cursor;
    for (std::uint32_t i = 0; i < words; ++i) putWord(at + 4 * i, seed + i);
    cursor += 4 * words;
    return at;
  }
  std::uint32_t text(const std::string& s) {
    const std::uint32_t at = cursor;
    for (std::size_t i = 0; i < s.size(); ++i) bytes[at - kProgram + i] = static_cast<std::uint8_t>(s[i]);
    cursor += static_cast<std::uint32_t>(s.size()) + 1;
    return at;
  }
};

Made make() {
  Made m;
  const std::vector<std::uint32_t> words = functionWords();
  for (std::size_t i = 0; i < words.size(); ++i) m.putWord(kFunction + 4 * static_cast<std::uint32_t>(i), words[i]);
  RecordInitialiserRelease& r = m.row;
  r.function = kFunction;
  r.instructions = kInstructions;
  r.hash = core::fnv1a64(&m.bytes[0], kInstructions * 4);
  for (std::uint32_t i = 0; i < 0x51; ++i) m.bytes[m.cursor - kProgram + i] = static_cast<std::uint8_t>(i + 1);
  r.names = m.cursor, m.cursor += 0x51;
  for (std::uint32_t i = 0; i < 36; ++i) m.bytes[m.cursor - kProgram + i] = static_cast<std::uint8_t>(200 + i);
  r.colourPresets = m.cursor, m.cursor += 36;
  r.emptyText = m.text("");
  r.classTags = {m.text("ab"), m.text("cd"), m.text("ef")};
  r.gpRoundA = m.table(4, 1000), r.gpRoundB = m.table(4, 2000), r.gpCourseA = m.table(7, 3000), r.gpCourseB = m.table(7, 4000);
  r.mode1A = m.table(15, 5000), r.mode1B = m.table(15, 6000);
  for (std::uint32_t d = 0; d < 3; ++d) {
    r.taLap[d] = m.table(42, 10000 * (d + 1)), r.taTotal[d] = m.table(42, 20000 * (d + 1)), r.taSectors[d] = m.table(126, 50000 * (d + 1));
  }
  const CodeConstant beef{kFunction + 4, 0};
  r.listUnlockLevel = {kFunction, 0};
  r.pointsToUnlock = beef, r.newCarNotice = {kFunction + 8, kFunction + 12};
  r.carState = {{beef, beef, beef, beef}};
  r.lapRankStep = r.totalRankStep = r.mode1Step = r.mode1LapStart = beef;
  r.mode1TotalStart = {kFunction + 8, kFunction + 12};
  r.auxSector = {{beef, beef, beef}};
  r.trialStart = r.trialStep = r.trialExtStart = r.trialExtStep = r.trialExtMultiplier = r.mode5BestLap = beef;
  r.trialExtMultiplier = {kFunction + 8, kFunction + 12};
  r.mode5BestTotal = beef;
  return m;
}

core::Outcome<core::RecordInitialiserSource> readOf(const Made& m, std::size_t imageBytes = 0x2000) {
  std::vector<std::uint8_t> bytes(m.bytes.begin(), m.bytes.begin() + static_cast<std::ptrdiff_t>(imageBytes));
  auto image = ExecutableImage::parse(load_test::makeElf({{kProgram, bytes}}));
  CHECK(image.ok());
  return readRecordInitialiserSource(image.value, m.row);
}

bool failsSaying(const core::Outcome<core::RecordInitialiserSource>& r, const char* part) { return !r.ok() && r.error.find(part) != std::string::npos; }

void everyValueIsItsOwn() {
  const Made m = make();
  const auto read = readOf(m);
  CHECK(read.ok());
  if (!read.ok()) {
    std::printf("%s\n", read.error.c_str());
    return;
  }
  const core::RecordInitialiserSource& s = read.value;
  CHECK(s.values.list_unlock_level == -5);       // an `addiu`: sign-extended
  CHECK(s.values.team_number == 0xBEEF);    // an `ori`: zero-extended
  CHECK(s.values.new_car_notice == 0x123456);    // a `lui` and its `ori`
  CHECK(s.values.mode1_total_start == 0x123456 && s.values.trial_ext_multiplier == 0x123456);
  CHECK(s.names[0] == 1 && s.names[0x50] == 0x51);
  CHECK(s.colour_presets[0] == 200 && s.colour_presets[35] == 235);
  CHECK(s.empty_text.empty() && s.class_tags[0] == "ab" && s.class_tags[1] == "cd" && s.class_tags[2] == "ef");
  CHECK(s.gp_round_a[3] == 1003 && s.gp_round_b[0] == 2000 && s.gp_course_a[6] == 3006 && s.gp_course_b[1] == 4001);
  CHECK(s.mode1_a[14] == 5014 && s.mode1_b[7] == 6007);
  CHECK(s.ta_lap[0][41] == 10041 && s.ta_lap[2][0] == 30000 && s.ta_total[1][5] == 40005);
  CHECK(s.ta_sectors[0][0] == 50000 && s.ta_sectors[2][125] == 150125);
}

void refusals() {
  Made m = make();
  m.row.hash ^= 1;
  CHECK(failsSaying(readOf(m), "not the executable the row describes"));
  m = make();
  m.putWord(kFunction + 8, kLuiHigh ^ 0x10000);   // one bit of the code changed: the hash no longer matches
  CHECK(failsSaying(readOf(m), "hashes to"));
  m = make();
  CHECK(failsSaying(readOf(m, 0x20), "is not in the executable"));   // the image ends inside the function
  m = make();
  m.row.instructions = 0;
  CHECK(!readOf(m).ok());
  m = make();
  m.putWord(kFunction + 28, 0);   // no `jr $ra` where the length puts it (the hash is remade over the changed word)
  m.row.hash = core::fnv1a64(&m.bytes[0], kInstructions * 4);
  CHECK(failsSaying(readOf(m), "does not return"));
  m = make();
  m.row.pointsToUnlock = {kFunction + 16, 0};   // a nop is not an `addiu` or an `ori`
  CHECK(failsSaying(readOf(m), "is not an `addiu` or `ori`"));
  m = make();
  m.row.newCarNotice = {kFunction + 8, kFunction + 4};   // a `lui` completed by an `ori` of another register
  CHECK(failsSaying(readOf(m), "is not a `lui` and its `ori`"));
  m = make();
  m.row.gpCourseA = kProgram + 0x1FFC;   // seven words from here leave the image
  CHECK(failsSaying(readOf(m), "tables"));
  m = make();
  m.bytes[0x1FFE] = m.bytes[0x1FFF] = 'a';
  m.row.emptyText = kProgram + 0x1FFE;   // no terminator before the image ends
  CHECK(!readOf(m).ok());
}

}  // namespace

int main() {
  everyValueIsItsOwn();
  refusals();
  std::printf("assets record initialiser: %d failures\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
