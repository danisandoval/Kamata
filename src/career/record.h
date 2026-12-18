#pragma once
// The career record: one entry slot of the game's save as named fields (docs/formats/SAVE.md section 4). Plain data, no behaviour but the
// accessors that name a nibble. Every byte of the slot is a member, so the codec's round trip is byte-exact. A field whose meaning SAVE.md
// cannot give keeps its bytes under a name that says its purpose (controller configuration, reserved bytes, the tables no code reads).
// Where SAVE.md says "[assumed]" the member says so here.
#include <array>
#include <cstddef>
#include <cstdint>

namespace kamata::career {

inline constexpr std::size_t kSlotSize = 0x2340;
inline constexpr std::size_t kNameBytes = 12;      // a record table's name: at most 8 characters, a NUL, and whatever the RAM held after it
inline constexpr std::size_t kHistoryLength = 30;
inline constexpr std::size_t kCourseKinds = 14;    // course + 7 * direction
inline constexpr std::size_t kTimeRanks = 5;
inline constexpr std::size_t kClassCount = 3;      // the three Time Attack classes
inline constexpr std::size_t kCarCount = 27;
inline constexpr std::size_t kSlotCount = 3;       // entry slots in the save; the slot a screen works on is 0 to 2
inline constexpr std::size_t kLongNameMax = 16;    // name_long holds this many characters and a terminator
inline constexpr std::size_t kShortNameMax = 8;

// A name field kept verbatim: the bytes after the terminator are never cleared by the game, so they are part of the record.
using NameBytes = std::array<std::uint8_t, kNameBytes>;

struct Rgb {
  std::uint8_t r = 0, g = 0, b = 0;
  bool operator==(const Rgb&) const = default;
};

// A time (milliseconds, assumed) or a lap count with the 12-byte name of whoever set it.
struct NamedValue {
  std::uint32_t value = 0;
  NameBytes name{};
  bool operator==(const NamedValue&) const = default;
};

struct LapAndTotal {
  std::uint32_t best_lap = 0;
  std::uint32_t best_total = 0;
  bool operator==(const LapAndTotal&) const = default;
};

struct TimeAndDistance {
  std::uint32_t time = 0;
  std::uint32_t distance = 0;
  bool operator==(const TimeAndDistance&) const = default;
};

// Values are the game's own bytes; an unnamed value is kept, never refused.
enum class CarState : std::uint8_t { Locked = 0, Available = 1, Won = 2 };
enum class ChallengeState : std::uint8_t { NoRivalBeaten = 0, OneRivalBeaten = 1, Available = 2, Won = 3 };

// One of the 30 history entries, newest first (SAVE.md 4.1, 0x0B4).
struct HistoryEntry {
  std::uint8_t kind_and_code = 0;  // low nibble: mode kind; high nibble: code (Grand Prix: difficulty * 5 + class, challenge: the opponent)
  std::uint8_t car = 0;            // car id from the game's table
  std::uint8_t course_and_direction = 0;  // course + 7 * direction
  std::uint8_t result = 0;         // Grand Prix: position, 0 is first
  std::uint32_t time = 0;          // milliseconds [assumed]
  std::uint32_t round_or_best_lap = 0;  // Grand Prix: the round; otherwise the best lap

  std::uint8_t mode_kind() const { return kind_and_code & 0x0F; }
  std::uint8_t mode_code() const { return kind_and_code >> 4; }
  bool operator==(const HistoryEntry&) const = default;
};

struct EventLogEntry {
  std::uint8_t a = 0, b = 0, c = 0, type = 0;  // an award (career/rules/awards.h): its two arguments, its value and its kind
  bool operator==(const EventLogEntry&) const = default;
};

// One Time Attack class block (stride 0x96C).
struct TimeAttackClass {
  std::array<std::uint8_t, 4> class_tag{};  // three characters and a NUL
  std::array<std::array<NamedValue, kTimeRanks>, kCourseKinds> best_lap{};    // [course kind][rank], ascending
  std::array<std::array<NamedValue, kTimeRanks>, kCourseKinds> best_total{};
  std::array<std::array<std::uint32_t, 3>, kCourseKinds> lap_sectors{};       // the last finished run's three sector times
  bool operator==(const TimeAttackClass&) const = default;
};

// A slice of the record the game does not read, or whose bytes it never writes, kept so the file round-trips (SAVE.md 4.1 and 4.2).
struct ReservedBytes {
  std::array<std::uint8_t, 3> after_long_name{};         // 0x011
  std::array<std::uint8_t, 2> after_gp_wins{};           // 0x02C, cleared by init only
  std::array<std::uint8_t, 2> after_gp_perfect{};        // 0x034
  std::array<std::uint8_t, 4> after_challenge_wins{};    // 0x03B
  std::uint8_t after_course_unlock_count = 0;            // 0x057
  std::array<std::uint8_t, 2> after_challenge_open{};    // 0x05E
  std::array<std::uint8_t, 2> after_selected_car{};      // 0x08E
  std::array<std::uint8_t, 2> after_ta_total_beaten{};   // 0x1F1A
  std::array<std::uint8_t, 4> after_sound_bytes{};       // 0x229C
  std::array<std::uint8_t, 0x20> tail{};                 // 0x2320
  bool operator==(const ReservedBytes&) const = default;
};

// The tables the game initialises and no code reads (SAVE.md 4.2): kept by purpose, not interpreted.
struct UnreadTables {
  std::array<std::array<NamedValue, 5>, 3> aux_lap_table{};    // 0x1F44
  std::array<std::array<NamedValue, 5>, 3> aux_total_table{};  // 0x2034
  std::array<std::array<std::uint32_t, 3>, 3> aux_sectors{};   // 0x2124
  bool operator==(const UnreadTables&) const = default;
};

// The controller configuration of one pad (0x5C bytes). Only +0x28..+0x3B (five u32 handed to the game's pad set-up) have a known purpose.
using PadConfig = std::array<std::uint8_t, 0x5C>;

struct Record {
  // 4.1 identity and progress
  std::array<std::uint8_t, kLongNameMax + 1> name_long{};   // up to 16 characters, NUL-terminated; a used slot's first byte is not zero
  std::array<std::uint8_t, kShortNameMax + 1> name_short{};  // up to 8 characters; the name every record table carries
  std::int8_t difficulty = 0;                 // 0 to 2
  std::int8_t gp_progress = 0;                // highest Grand Prix class cleared; picks the icon set
  std::int8_t gp_milestones = 0;
  std::uint32_t career_distance = 0;          // odometer
  std::uint16_t race_count = 0;
  std::array<std::uint8_t, 6> gp_wins{};
  std::array<std::uint8_t, 6> gp_perfect{};
  std::array<std::uint8_t, 5> challenge_wins{};
  std::uint8_t special_wins = 0;
  std::array<std::uint8_t, 7> mode_unlocked{};
  std::uint8_t mode_unlocked_count = 0;
  std::array<std::uint8_t, 14> course_unlocked{};  // [course + 7 * direction]
  std::uint8_t course_unlocked_count = 0;
  std::array<ChallengeState, 5> challenge_state{};
  std::uint8_t challenge_open_count = 0;
  std::array<std::uint8_t, 8> rival_course{};      // [class c][i] at c + 2 * i; 0xFF when beaten
  std::array<CarState, kCarCount> car_state{};
  std::int8_t team_number = 0;                     // the team's car number (two digits on the player's car: the race starts copy it to the hub's +0xDC); the points-to-unlock countdown counts it down
                                                   // (`take_points_to_unlock`, the game's 0x273FA8: the number falls as the team wins), the factory's number editor sets it (issue #29: named `points_to_unlock` until then)
  std::uint8_t points_unlock_done = 0;
  std::int8_t car_select_choice = 0;               // the car select's gearbox choice (`select_car.cpp` case 9: 0 automatic, 1 manual), the race's hub +0xC8
  std::int8_t emblem_unlock_level = 0;
  std::int8_t emblem_index = 0;
  std::int8_t emblem_variant = 0;
  std::int8_t colour_slot = 0;
  std::int8_t colour_preset = 0;
  std::int8_t new_car_notice = 0;
  std::int16_t selected_car = 0;
  std::array<std::array<Rgb, 4>, 3> team_colours{};  // [slot][4] RGB
  std::array<HistoryEntry, kHistoryLength> history{};

  // 4.2 records and settings
  std::array<LapAndTotal, 4> gp_round_best{};          // Grand Prix class 0, by round
  std::array<LapAndTotal, kCourseKinds> gp_course_best{};  // the other classes, by course kind
  std::array<TimeAttackClass, kClassCount> time_attack{};
  std::array<std::array<std::uint8_t, kCourseKinds>, kClassCount> ta_total_beaten{};
  std::array<LapAndTotal, 5> mode1_best{};             // the five-event mode
  UnreadTables unread_tables{};
  std::array<NamedValue, 5> trial_rank{};              // endurance trial: laps and name
  std::array<TimeAndDistance, 5> trial_rank_ext{};
  std::uint32_t mode5_best_lap = 0;
  std::uint32_t mode5_best_total = 0;
  std::array<std::uint8_t, 8> done_flags_a{};          // Grand Prix class done [0..5], trial 100 laps [6], mode 5 [7]
  std::array<std::uint8_t, 8> done_flags_b{};          // [3 + e]: five-event mode event e done
  std::array<PadConfig, 2> pad_config{};
  std::uint32_t option_word_a = 0;
  std::uint32_t option_word_b = 0;
  std::uint8_t sound_output_mode = 0;
  std::uint8_t volume_2 = 0;
  std::uint8_t volume_0 = 0;
  std::uint8_t volume_1 = 0;
  std::array<EventLogEntry, 30> event_log{};
  std::uint32_t event_log_count = 0;                   // 0 to 28
  std::uint32_t list_unlock_level = 0;

  ReservedBytes reserved{};

  bool operator==(const Record&) const = default;
};

}  // namespace kamata::career
