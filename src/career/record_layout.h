#pragma once
// The slot's byte layout, written once (docs/formats/SAVE.md section 4): `walk_slot` visits every member of a Record in file order through an
// `Io` that reads or writes one scalar at a time. The decoder and the encoder are the same walk, so they cannot disagree. An Io offers
// `scalar(T&)` for an integer or an enum of 1, 2 or 4 bytes, and `expect(offset)`, called before each member with the slot offset SAVE.md gives
// it: the reader and the writer ignore it, the compile-time counter in codec.cpp proves that the bytes walked so far equal the offset, so a
// member out of order or of the wrong size fails the build, not a test.
#include <array>
#include <cstddef>
#include <type_traits>

#include "career/record.h"

namespace kamata::career {

template <class Io, class T>
constexpr void visit(Io& io, T& v);

template <class Io>
constexpr void walk(Io& io, Rgb& v) {
  visit(io, v.r);
  visit(io, v.g);
  visit(io, v.b);
}
template <class Io>
constexpr void walk(Io& io, NamedValue& v) {
  visit(io, v.value);
  visit(io, v.name);
}
template <class Io>
constexpr void walk(Io& io, LapAndTotal& v) {
  visit(io, v.best_lap);
  visit(io, v.best_total);
}
template <class Io>
constexpr void walk(Io& io, TimeAndDistance& v) {
  visit(io, v.time);
  visit(io, v.distance);
}
template <class Io>
constexpr void walk(Io& io, HistoryEntry& v) {
  visit(io, v.kind_and_code);
  visit(io, v.car);
  visit(io, v.course_and_direction);
  visit(io, v.result);
  visit(io, v.time);
  visit(io, v.round_or_best_lap);
}
template <class Io>
constexpr void walk(Io& io, EventLogEntry& v) {
  visit(io, v.a);
  visit(io, v.b);
  visit(io, v.c);
  visit(io, v.type);
}
template <class Io>
constexpr void walk(Io& io, TimeAttackClass& v) {
  visit(io, v.class_tag);
  visit(io, v.best_lap);
  visit(io, v.best_total);
  visit(io, v.lap_sectors);
}

template <class T>
struct IsStdArray : std::false_type {};
template <class T, std::size_t N>
struct IsStdArray<std::array<T, N>> : std::true_type {};

// Scalars go to the Io, arrays element by element, every struct through its `walk`.
template <class Io, class T>
constexpr void visit(Io& io, T& v) {
  if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
    static_assert(sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4, "the save holds 1, 2 and 4-byte scalars");
    static_assert(!std::is_same_v<T, bool>, "a bool is not a save field");
    io.scalar(v);
  } else if constexpr (IsStdArray<T>::value) {
    for (auto& e : v) visit(io, e);
  } else {
    walk(io, v);
  }
}

template <class Io, class T>
constexpr void field_at(Io& io, std::size_t offset, T& v) {
  io.expect(offset);
  visit(io, v);
}

// Every member of the slot, in the order of the file (SAVE.md 4.1, then 4.2 by offset), each with its offset.
template <class Io>
constexpr void walk_slot(Io& io, Record& r) {
  field_at(io,0x000, r.name_long);
  field_at(io,0x011, r.reserved.after_long_name);
  field_at(io,0x014, r.name_short);
  field_at(io,0x01D, r.difficulty);
  field_at(io,0x01E, r.gp_progress);
  field_at(io,0x01F, r.gp_milestones);
  field_at(io,0x020, r.career_distance);
  field_at(io,0x024, r.race_count);
  field_at(io,0x026, r.gp_wins);
  field_at(io,0x02C, r.reserved.after_gp_wins);
  field_at(io,0x02E, r.gp_perfect);
  field_at(io,0x034, r.reserved.after_gp_perfect);
  field_at(io,0x036, r.challenge_wins);
  field_at(io,0x03B, r.reserved.after_challenge_wins);
  field_at(io,0x03F, r.special_wins);
  field_at(io,0x040, r.mode_unlocked);
  field_at(io,0x047, r.mode_unlocked_count);
  field_at(io,0x048, r.course_unlocked);
  field_at(io,0x056, r.course_unlocked_count);
  field_at(io,0x057, r.reserved.after_course_unlock_count);
  field_at(io,0x058, r.challenge_state);
  field_at(io,0x05D, r.challenge_open_count);
  field_at(io,0x05E, r.reserved.after_challenge_open);
  field_at(io,0x060, r.rival_course);
  field_at(io,0x068, r.car_state);
  field_at(io,0x083, r.team_number);
  field_at(io,0x084, r.points_unlock_done);
  field_at(io,0x085, r.car_select_choice);
  field_at(io,0x086, r.emblem_unlock_level);
  field_at(io,0x087, r.emblem_index);
  field_at(io,0x088, r.emblem_variant);
  field_at(io,0x089, r.colour_slot);
  field_at(io,0x08A, r.colour_preset);
  field_at(io,0x08B, r.new_car_notice);
  field_at(io,0x08C, r.selected_car);
  field_at(io,0x08E, r.reserved.after_selected_car);
  field_at(io,0x090, r.team_colours);
  field_at(io,0x0B4, r.history);
  field_at(io,0x21C, r.gp_round_best);
  field_at(io,0x23C, r.gp_course_best);
  field_at(io,0x2AC, r.time_attack);
  field_at(io,0x1EF0, r.ta_total_beaten);
  field_at(io,0x1F1A, r.reserved.after_ta_total_beaten);
  field_at(io,0x1F1C, r.mode1_best);
  field_at(io,0x1F44, r.unread_tables.aux_lap_table);
  field_at(io,0x2034, r.unread_tables.aux_total_table);
  field_at(io,0x2124, r.unread_tables.aux_sectors);
  field_at(io,0x2148, r.trial_rank);
  field_at(io,0x2198, r.trial_rank_ext);
  field_at(io,0x21C0, r.mode5_best_lap);
  field_at(io,0x21C4, r.mode5_best_total);
  field_at(io,0x21C8, r.done_flags_a);
  field_at(io,0x21D0, r.done_flags_b);
  field_at(io,0x21D8, r.pad_config);
  field_at(io,0x2290, r.option_word_a);
  field_at(io,0x2294, r.option_word_b);
  field_at(io,0x2298, r.sound_output_mode);
  field_at(io,0x2299, r.volume_2);
  field_at(io,0x229A, r.volume_0);
  field_at(io,0x229B, r.volume_1);
  field_at(io,0x229C, r.reserved.after_sound_bytes);
  field_at(io,0x22A0, r.event_log);
  field_at(io,0x2318, r.event_log_count);
  field_at(io,0x231C, r.list_unlock_level);
  field_at(io,0x2320, r.reserved.tail);
}

}  // namespace kamata::career
