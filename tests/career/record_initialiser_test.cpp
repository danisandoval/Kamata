// The port of the new-record initialiser `0x27A3E8` (src/career/record_initialiser.h) over made-up tables: every table and value is distinct, so a cell that took another's, an index that slipped or a difficulty
// that picked the wrong table is seen; the refusals; and that the result does not depend on the slot the function ran over except where it stores nothing. The proof against the game's own function is
// tests/career/record_initialiser_disc_test.cpp (needs the disc). No byte of the game is in this file.
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "career/record_initialiser.h"
#include "check.h"

using namespace kamata;
using namespace kamata::career;

int g_failures = 0;

namespace {

using Slot = std::array<std::uint8_t, kSlotSize>;

std::uint32_t word(const Slot& s, std::size_t at) {
  std::uint32_t v;
  std::memcpy(&v, &s[at], 4);
  return v;
}

core::RecordInitialiserSource madeUp() {
  core::RecordInitialiserSource s;
  core::RecordInitialiserValues& v = s.values;
  v.list_unlock_level = 7;
  v.team_number = 61;
  v.new_car_notice = -1;
  v.car_state = {{11, 12, 13, 14}};
  v.lap_rank_step = 100;
  v.total_rank_step = 1000;
  v.mode1_step = 5;
  v.mode1_lap_start = 700;
  v.mode1_total_start = 800;
  v.aux_sector = {{31, 32, 33}};
  v.trial_start = 90;
  v.trial_step = -4;
  v.trial_ext_start = 5000;
  v.trial_ext_step = -50;
  v.trial_ext_multiplier = 3;
  v.mode5_best_lap = 41;
  v.mode5_best_total = 42;
  for (std::size_t i = 0; i < s.names.size(); ++i) s.names[i] = (i % 9) < 4 ? static_cast<std::uint8_t>('A' + i / 9) : 0;   // "AAAA", "BBBB", ...
  s.empty_text = "";
  s.class_tags = {"x1", "x2", "x3"};
  for (std::size_t i = 0; i < s.colour_presets.size(); ++i) s.colour_presets[i] = static_cast<std::uint8_t>(100 + i);
  for (std::uint32_t i = 0; i < 4; ++i) s.gp_round_a[i] = 1000 + i, s.gp_round_b[i] = 2000 + i;
  for (std::uint32_t i = 0; i < 7; ++i) s.gp_course_a[i] = 3000 + i, s.gp_course_b[i] = 4000 + i;
  for (std::uint32_t d = 0; d < 3; ++d) {
    for (std::uint32_t i = 0; i < 42; ++i) s.ta_lap[d][i] = 10000 * (d + 1) + i, s.ta_total[d][i] = 20000 * (d + 1) + i;
    for (std::uint32_t i = 0; i < 126; ++i) s.ta_sectors[d][i] = 50000 * (d + 1) + i;
  }
  for (std::uint32_t i = 0; i < 15; ++i) s.mode1_a[i] = 6000 + i, s.mode1_b[i] = 7000 + i;
  return s;
}

Slot run(const core::RecordInitialiserSource& source, std::uint8_t fill, int difficulty, Slot& written, core::Status& status) {
  Slot slot;
  slot.fill(fill);
  slot[0x1D] = static_cast<std::uint8_t>(difficulty);
  status = initialise_slot(source, slot, written);
  return slot;
}

void placement() {
  const auto source = madeUp();
  Slot written;
  core::Status status;
  const Slot s = run(source, 0, 1, written, status);   // difficulty 1
  CHECK(status.ok());
  CHECK(s[0x83] == 61 && s[0x8B] == 0xFF);
  CHECK(word(s, 0x231C) == 7);
  CHECK(s[0x60] == 11 && s[0x61] == 12 && s[0x64] == 13 && s[0x65] == 14);
  CHECK(s[0x47] == 4 && s[0x56] == 4 && s[0x5D] == 0);   // the counters count the flags the function stored
  CHECK(s[0x90] == 100 && s[0x90 + 35] == 135);
  CHECK(word(s, 0x21C + 16) == 1002 && word(s, 0x220 + 16) == 2002);
  CHECK(word(s, 0x23C + 8 * 9) == 3002 && word(s, 0x240 + 8 * 9) == 4002);   // entry 9 is the 7-cycle's entry 2
  // class 2, lap 5, rank 3 of difficulty 1: the table's time plus three steps, the name of rank 3
  const std::size_t cell = 0x2B0 + 2 * 0x96C + 5 * 0x50 + 3 * 0x10;
  CHECK(word(s, cell) == 20000 + 28 + 5 + 300);
  CHECK(word(s, cell + 0x460) == 40000 + 28 + 5 + 3000);
  CHECK(s[cell + 4] == 'D' && s[cell + 5] == 'D' && s[cell + 8] == 0);
  CHECK(word(s, 0xB70 + 2 * 0x96C + 5 * 12 + 4) == 100000 + (28 + 5) * 3 + 1);
  CHECK(word(s, 0x1F1C + 8 * 2) == 6000 + 5 + 2 && word(s, 0x1F20 + 8 * 2) == 7000 + 5 + 2);   // difficulty 1's five entries start at 5
  CHECK(word(s, 0x1F44 + 0x50 + 0x10 * 2) == 700 + 10 && word(s, 0x2034 + 0x50 + 0x10 * 2) == 800 + 10);
  CHECK(word(s, 0x2124 + 12 * 2 + 8) == 33);
  CHECK(word(s, 0x2148 + 16 * 3) == 90 - 12 && word(s, 0x2198 + 8 * 3) == 5000 - 150 && word(s, 0x219C + 8 * 3) == (90 - 12) * 3);
  CHECK(word(s, 0x21C0) == 41 && word(s, 0x21C4) == 42);
  CHECK(s[0x2AC] == 'x' && s[0x2AD] == '1' && s[0xC18 + 1] == '2' && s[0x1584 + 1] == '3');
  // the other difficulties take their own tables
  Slot written0, written2;
  const Slot s0 = run(source, 0, 0, written0, status);
  const Slot s2 = run(source, 0, 2, written2, status);
  CHECK(word(s0, 0x2B0) == 10000 && word(s2, 0x2B0) == 30000);
  CHECK(written0 == written2);   // the same bytes are stored for every difficulty
}

void independenceOfThePreviousSlot() {
  const auto source = madeUp();
  Slot writtenA, writtenB;
  core::Status status;
  const Slot a = run(source, 0xAA, 2, writtenA, status);
  const Slot b = run(source, 0x55, 2, writtenB, status);
  CHECK(writtenA == writtenB);
  std::size_t stored = 0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (writtenA[i] != 0) {
      ++stored;
      CHECK(a[i] == b[i]);
    } else {
      CHECK(a[i] == (i == 0x1D ? 2 : 0xAA) && b[i] == (i == 0x1D ? 2 : 0x55));   // a byte it does not store is the previous one
    }
  }
  CHECK(stored > 2000);
}

void refusals() {
  auto source = madeUp();
  Slot written;
  core::Status status;
  run(source, 0, 3, written, status);
  CHECK(!status.ok());
  run(source, 0, 0x80, written, status);   // a negative byte
  CHECK(!status.ok());
  source.names[0] = '%';
  run(source, 0, 0, written, status);
  CHECK(!status.ok() && status.error.find('%') != std::string::npos);
  source = madeUp();
  source.class_tags[1] = "a%d";
  run(source, 0, 0, written, status);
  CHECK(!status.ok());
  source = madeUp();
  source.empty_text = std::string(20, 'x');   // longer than its field
  run(source, 0, 0, written, status);
  CHECK(!status.ok());
  source = madeUp();
  source.class_tags[0] = std::string(16, 'x');
  run(source, 0, 0, written, status);
  CHECK(!status.ok());
  source = madeUp();
  for (std::size_t i = 0; i < 9; ++i) source.names[i] = 'N';   // a name with no terminator in its nine bytes
  run(source, 0, 0, written, status);
  CHECK(!status.ok());
}

void defaultsOfTheThreeDifficulties() {
  const auto made = make_record_defaults(madeUp());
  CHECK(made.ok());
  if (!made.ok()) return;
  CHECK(made.value.templates[0].difficulty == 0 && made.value.templates[1].difficulty == 1 && made.value.templates[2].difficulty == 2);
  CHECK(made.value.templates[1].team_number == 61);
  CHECK(made.value.written[0][0x83] == 1 && made.value.written[0][0x21D8] == 0);   // the pad configuration is not the initialiser's
}

}  // namespace

int main() {
  placement();
  independenceOfThePreviousSlot();
  refusals();
  defaultsOfTheThreeDifficulties();
  std::printf("career record initialiser: %d failures\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
