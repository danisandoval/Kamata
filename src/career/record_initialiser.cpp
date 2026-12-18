#include "career/record_initialiser.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

#include "career/codec.h"

namespace kamata::career {
namespace {

using core::RecordInitialiserSource;
using core::RecordInitialiserValues;

constexpr std::size_t kClasses = 3, kLaps = 14, kRanks = 5;
constexpr std::size_t kClassStride = 0x96C, kLapStride = 0x50, kRankStride = 0x10;   // inside the Time Attack tables

// A slot being written: every store marks its bytes.
class Writer {
 public:
  Writer(std::array<std::uint8_t, kSlotSize>& slot, std::array<std::uint8_t, kSlotSize>& written) : slot_(slot), written_(written) {}

  std::uint8_t at(std::size_t offset) const { return slot_[offset]; }
  void u8(std::size_t offset, std::int32_t value) { put(offset, static_cast<std::uint32_t>(value), 1); }
  void u16(std::size_t offset, std::uint32_t value) { put(offset, value, 2); }
  void u32(std::size_t offset, std::uint32_t value) { put(offset, value, 4); }
  void zero(std::size_t offset, std::size_t bytes) {
    for (std::size_t i = 0; i < bytes; ++i) put(offset + i, 0, 1);
  }
  // The game's formatted copy with a plain format: the text and its terminator.
  void text(std::size_t offset, std::string_view text) {
    for (const char c : text) put(offset++, static_cast<std::uint8_t>(c), 1);
    put(offset, 0, 1);
  }

 private:
  void put(std::size_t offset, std::uint32_t value, std::size_t bytes) {
    for (std::size_t i = 0; i < bytes; ++i) {
      slot_.at(offset + i) = static_cast<std::uint8_t>(value >> (8 * i));
      written_.at(offset + i) = 1;
    }
  }
  std::array<std::uint8_t, kSlotSize>& slot_;
  std::array<std::uint8_t, kSlotSize>& written_;
};

// The default name `index` of the function's table: its text up to the first zero byte within the nine bytes.
std::string_view nameAt(const RecordInitialiserSource& source, std::size_t index) {
  const char* first = reinterpret_cast<const char*>(source.names.data()) + index * 9;
  std::size_t length = 0;
  while (length < 9 && first[length] != 0) ++length;
  return std::string_view(first, length);
}

// A counter byte: `start` plus the number of the `count` flag bytes from `first` that satisfy `counts`.
template <class Predicate>
void countFlags(Writer& w, std::size_t counter, std::size_t first, std::size_t count, Predicate counts) {
  for (std::size_t i = 0; i < count; ++i)
    if (counts(w.at(first + i))) w.u8(counter, w.at(counter) + 1);
}

// The first part: names, counters and the flags of the modes, courses and cars (0x27A3E8 to 0x27A8A0).
void writeFlags(Writer& w, const RecordInitialiserSource& s, std::int32_t difficulty) {
  const RecordInitialiserValues& v = s.values;
  w.text(0x00, s.empty_text);
  w.text(0x14, s.empty_text);
  w.u8(0x1E, 0);
  w.u32(0x231C, static_cast<std::uint32_t>(v.list_unlock_level));
  w.u8(0x1F, 0);
  w.u16(0x24, 0);
  w.u32(0x20, 0);
  w.zero(0x26, 6);
  w.zero(0x2E, 6);
  w.u16(0x2C, 0);
  w.u16(0x34, 0);
  w.zero(0x36, 10);
  w.u8(0x47, 1);   // the modes: the flags, then the count that starts at 1 and counts the ones
  const std::array<std::uint8_t, 7> modes = {1, 0, 1, 0, 1, 0, 0};
  for (std::size_t i = 0; i < modes.size(); ++i) w.u8(0x40 + i, modes[i]);
  countFlags(w, 0x47, 0x40, 7, [](std::uint8_t b) { return b == 1; });
  const std::array<std::uint8_t, 14> courses = {0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0};   // bytes 0x48 to 0x55
  for (std::size_t i = 0; i < courses.size(); ++i) w.u8(0x48 + i, courses[i]);
  w.u8(0x56, 0);
  countFlags(w, 0x56, 0x48, 14, [](std::uint8_t b) { return b == 1; });
  w.zero(0x58, 6);   // the challenges
  countFlags(w, 0x5D, 0x58, 5, [](std::uint8_t b) { return b >= 2; });
  w.u8(0x60, v.car_state[0]);
  w.u8(0x61, v.car_state[1]);
  w.u8(0x64, v.car_state[2]);
  w.u8(0x65, v.car_state[3]);
  w.u8(0x66, 1);
  w.u8(0x62, 0);
  w.u8(0x63, 1);
  w.u8(0x67, 0);
  for (std::size_t i = 0; i < 5; ++i) w.zero(0xB4 + 12 * i, 12);   // the history's first five entries
  w.zero(0x68, 27);   // the car states, then the ones every third byte
  for (std::size_t i = 0; i < 6; ++i) w.u8(0x77 - 3 * i, 1);
  w.u8(0x83, v.team_number);
  w.u8(0x8B, v.new_car_notice);
  w.u8(0x84, 0);
  w.u8(0x86, 0);
  w.u8(0x87, 0);
  w.u8(0x88, 0);
  for (std::size_t i = 0; i < s.colour_presets.size(); ++i) w.u8(0x90 + i, s.colour_presets[i]);
  w.zero(0x21C8, 8);
  w.zero(0x21D0, 8);
  if (difficulty < 2) w.u8(0x21CD, 0);
}

// The Grand Prix and the mode 1 tables that the difficulty does not select by a switch.
void writeGrandPrix(Writer& w, const RecordInitialiserSource& s) {
  for (std::size_t i = 0; i < 4; ++i) {
    w.u32(0x21C + 8 * i, s.gp_round_a[i]);
    w.u32(0x220 + 8 * i, s.gp_round_b[i]);
  }
  for (std::size_t i = 0; i < 14; ++i) {
    w.u32(0x23C + 8 * i, s.gp_course_a[i % 7]);
    w.u32(0x240 + 8 * i, s.gp_course_b[i % 7]);
  }
}

// The three classes of Time Attack: the rank times of the difficulty, their names, the sector times.
void writeTimeAttack(Writer& w, const RecordInitialiserSource& s, std::size_t difficulty) {
  const RecordInitialiserValues& v = s.values;
  for (std::size_t c = 0; c < kClasses; ++c) {
    for (std::size_t lap = 0; lap < kLaps; ++lap) {
      const std::size_t base = 0x2B0 + c * kClassStride + lap * kLapStride;
      w.u8(0x1EF0 + c * 14 + lap, 0);
      for (std::size_t rank = 0; rank < kRanks; ++rank) {
        const std::size_t cell = base + rank * kRankStride;
        const std::uint32_t lapTime = s.ta_lap[difficulty][c * 14 + lap] + static_cast<std::uint32_t>(rank) * static_cast<std::uint32_t>(v.lap_rank_step);
        const std::uint32_t totalTime = s.ta_total[difficulty][c * 14 + lap] + static_cast<std::uint32_t>(rank) * static_cast<std::uint32_t>(v.total_rank_step);
        w.u32(cell, lapTime);
        w.u32(cell + 0x460, totalTime);
        w.text(cell + 4, nameAt(s, rank));
        w.text(cell + 0x460 + 4, nameAt(s, rank));
        if (c < 2 && rank == 0) {   // the rival's car gets another name on the lap the record names
          for (std::size_t m = 0; m < 4; ++m) {
            if (w.at(0x60 + c + 2 * m) == lap) {
              w.text(base + 4, nameAt(s, 5 + m));
              w.text(base + 0x460 + 4, nameAt(s, 5 + m));
            }
          }
        }
      }
      const std::size_t sector = 0xB70 + c * kClassStride + lap * 12;
      for (std::size_t k = 0; k < 3; ++k) w.u32(sector + 4 * k, s.ta_sectors[difficulty][(c * 14 + lap) * 3 + k]);
    }
  }
}

// The mode 1 and trial tables after the Time Attack's, and the class tags.
void writeLast(Writer& w, const RecordInitialiserSource& s, std::size_t difficulty) {
  const RecordInitialiserValues& v = s.values;
  for (std::size_t i = 0; i < 5; ++i) {
    w.u32(0x1F1C + 8 * i, s.mode1_a[difficulty * 5 + i]);
    w.u32(0x1F20 + 8 * i, s.mode1_b[difficulty * 5 + i]);
  }
  for (std::size_t m = 0; m < 3; ++m) {
    for (std::size_t k = 0; k < 5; ++k) {
      const std::size_t at = m * 0x50 + k * 0x10;
      const std::uint32_t step = static_cast<std::uint32_t>(k) * static_cast<std::uint32_t>(v.mode1_step);
      w.u32(0x1F44 + at, static_cast<std::uint32_t>(v.mode1_lap_start) + step);
      w.u32(0x2034 + at, static_cast<std::uint32_t>(v.mode1_total_start) + step);
      w.text(0x1F48 + at, nameAt(s, k));
      w.text(0x2038 + at, nameAt(s, k));
    }
    for (std::size_t k = 0; k < 3; ++k) w.u32(0x2124 + m * 12 + 4 * k, static_cast<std::uint32_t>(v.aux_sector[k]));
  }
  for (std::size_t k = 0; k < 5; ++k) {
    const std::uint32_t value = static_cast<std::uint32_t>(v.trial_start) + static_cast<std::uint32_t>(k) * static_cast<std::uint32_t>(v.trial_step);
    w.u32(0x2148 + 16 * k, value);
    w.text(0x214C + 16 * k, nameAt(s, k));
    w.u32(0x2198 + 8 * k, static_cast<std::uint32_t>(v.trial_ext_start) + static_cast<std::uint32_t>(k) * static_cast<std::uint32_t>(v.trial_ext_step));
    w.u32(0x219C + 8 * k, value * static_cast<std::uint32_t>(v.trial_ext_multiplier));
  }
  w.u32(0x21C0, static_cast<std::uint32_t>(v.mode5_best_lap));
  w.u32(0x21C4, static_cast<std::uint32_t>(v.mode5_best_total));
  w.text(0x2AC, s.class_tags[0]);
  w.text(0xC18, s.class_tags[1]);
  w.text(0x1584, s.class_tags[2]);
}

bool hasPercent(const RecordInitialiserSource& s) {
  const auto bad = [](std::string_view t) { return t.find('%') != std::string_view::npos; };
  if (bad(s.empty_text) || std::any_of(s.class_tags.begin(), s.class_tags.end(), bad)) return true;
  for (std::size_t i = 0; i < 9; ++i)
    if (bad(nameAt(s, i))) return true;
  return false;
}

// The texts must fit their fields: the hash pins the function, not the tables, so an executable with another table must not write past a field.
constexpr std::size_t kEmptyTextMax = 19, kTagMax = 15, kNameMax = 8;
bool textsFit(const RecordInitialiserSource& s) {
  if (s.empty_text.size() > kEmptyTextMax) return false;
  for (const std::string& tag : s.class_tags)
    if (tag.size() > kTagMax) return false;
  for (std::size_t i = 0; i < 9; ++i)
    if (nameAt(s, i).size() > kNameMax) return false;
  return true;
}

}  // namespace

core::Status initialise_slot(const core::RecordInitialiserSource& source, std::array<std::uint8_t, kSlotSize>& slot, std::array<std::uint8_t, kSlotSize>& written) {
  const std::int32_t difficulty = static_cast<std::int8_t>(slot[0x1D]);
  if (difficulty < 0 || difficulty >= static_cast<std::int32_t>(kDifficultyCount)) return core::failed("the new-record initialiser takes a difficulty from 0 to 2");
  if (hasPercent(source)) return core::failed("a text of the new-record initialiser holds a `%`: the game's formatted copy would read it as a conversion");
  if (!textsFit(source)) return core::failed("a text of the new-record initialiser is longer than its field in the slot");
  written.fill(0);
  Writer w(slot, written);
  writeFlags(w, source, difficulty);
  writeGrandPrix(w, source);
  writeTimeAttack(w, source, static_cast<std::size_t>(difficulty));
  writeLast(w, source, static_cast<std::size_t>(difficulty));
  return core::done();
}

core::Outcome<RecordDefaults> make_record_defaults(const core::RecordInitialiserSource& source) {
  using Result = core::Outcome<RecordDefaults>;
  RecordDefaults defaults;
  for (std::size_t difficulty = 0; difficulty < kDifficultyCount; ++difficulty) {
    std::array<std::uint8_t, kSlotSize> slot{};
    slot[0x1D] = static_cast<std::uint8_t>(difficulty);
    const core::Status run = initialise_slot(source, slot, defaults.written[difficulty]);
    if (!run.ok()) return Result::failure(run.error);
    defaults.templates[difficulty] = decode_record(slot);
  }
  return Result::success(std::move(defaults));
}

}  // namespace kamata::career
