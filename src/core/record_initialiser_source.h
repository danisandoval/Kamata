#pragma once
// The plain data between the reader of the game's executable (`assets::readRecordInitialiserSource`) and the port of the new-record initialiser `0x27A3E8` (`career::initialise_slot`, docs/status/k8/c3.md): the
// tables the function copies from and the value constants of its code. Both sides sit on `core` alone, so this is where the shape lives. Nothing here has a value: the reader fills it from the user's executable.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace kamata::core {

inline constexpr std::size_t kInitialiserDifficulties = 3;
inline constexpr std::size_t kInitialiserNameBytes = 0x51;   // the table of default names the function copies to its stack: nine bytes an entry, nine entries (the last cut at the function's copy)

// The values of the function's code that are not 0 and 1 (every flag, counter step and fill the function writes with those is the port's logic).
struct RecordInitialiserValues {
  std::int32_t list_unlock_level = 0;          // the word at slot offset 0x231C
  std::int32_t team_number = 0;           // the byte at 0x083
  std::int32_t new_car_notice = 0;             // the byte at 0x08B
  std::array<std::int32_t, 4> car_state{};     // the bytes at 0x060, 0x061, 0x064, 0x065
  std::int32_t lap_rank_step = 0;              // the Time Attack lap times: the step from one rank to the next
  std::int32_t total_rank_step = 0;            // ... and the totals'
  std::int32_t mode1_step = 0;                 // the step between the entries of the two tables at 0x1F44 and 0x2034
  std::int32_t mode1_lap_start = 0, mode1_total_start = 0;   // their first entries
  std::array<std::int32_t, 3> aux_sector{};    // the three words of each entry of the table at 0x2124
  std::int32_t trial_start = 0;                // the trial rank table's first value (0x2148)
  std::int32_t trial_step = 0;                 // added to it for each later entry (a negative number)
  std::int32_t trial_ext_start = 0, trial_ext_step = 0, trial_ext_multiplier = 0;   // the extension table (0x2198): first value, step, and the factor its second word is made with
  std::int32_t mode5_best_lap = 0, mode5_best_total = 0;   // the words at 0x21C0 and 0x21C4
};

// The game's tables the function reads.
struct RecordInitialiserSource {
  RecordInitialiserValues values;
  std::array<std::uint8_t, kInitialiserNameBytes> names{};
  std::string empty_text;                                // the string the two names are made empty with
  std::array<std::string, 3> class_tags;                 // the tags of the Time Attack classes (0x2AC, 0xC18, 0x1584)
  std::array<std::uint8_t, 36> colour_presets{};         // the first three presets (the team colours at 0x090)
  std::array<std::uint32_t, 4> gp_round_a{}, gp_round_b{};   // 0x21C and 0x220, each entry an 8-byte stride
  std::array<std::uint32_t, 7> gp_course_a{}, gp_course_b{}; // 0x23C and 0x240, the 14 entries cycle through the 7
  std::array<std::array<std::uint32_t, 42>, kInitialiserDifficulties> ta_lap{}, ta_total{};   // [difficulty][class * 14 + lap]: the rank-0 times
  std::array<std::array<std::uint32_t, 126>, kInitialiserDifficulties> ta_sectors{};           // [difficulty][(class * 14 + lap) * 3 + k]
  std::array<std::uint32_t, 15> mode1_a{}, mode1_b{};    // [difficulty * 5 + entry] (0x1F1C and 0x1F20)
};

}  // namespace kamata::core
