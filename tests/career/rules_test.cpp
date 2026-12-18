// The career's rules over hand-worked values (K8 C2, src/career/rules). The same functions are run against Fukami's generated ones, fuzzed, by v0_career_rules (tests/v0, -v0 presets only).
#include <cstdint>
#include <cstdio>

#include "career/rules/awards.h"
#include "career/rules/points_to_unlock.h"
#include "career/rules/colour.h"
#include "career/rules/distance.h"
#include "career/rules/history.h"
#include "career/rules/mode_gate.h"
#include "career/rules/options.h"
#include "career/rules/password.h"
#include "check.h"

using namespace kamata::career;

int g_failures = 0;

namespace {

void awards() {
  Record r;
  raise_award(r, 0x34, 1, 2, 3);
  CHECK(r.event_log_count == 1);
  CHECK(r.event_log[1].type == 0x34 && r.event_log[1].a == 1 && r.event_log[1].b == 2 && r.event_log[1].c == 3);  // entry 0 is never used
  CHECK(r.event_log[0].type == 0);

  // Kinds 13 and 14 keep the lower value of the same news.
  Record s;
  raise_award(s, 0x0D, 1, 1, 50);
  raise_award(s, 0x0D, 1, 1, 70);  // higher: refused
  CHECK(s.event_log_count == 1 && s.event_log[1].c == 50);
  raise_award(s, 0x0D, 1, 1, 30);  // lower: replaces
  CHECK(s.event_log_count == 1 && s.event_log[1].c == 30);
  // Kind 21 adds to the entry of the same first argument.
  Record t;
  raise_award(t, 0x15, 5, 1, 2);
  raise_award(t, 0x15, 5, 3, 4);
  CHECK(t.event_log_count == 1 && t.event_log[1].b == 4 && t.event_log[1].c == 6);
  // Kind 47 takes over the entry of kind 46.
  Record u;
  raise_award(u, 0x2E, 7, 0, 0);
  raise_award(u, 0x2F, 9, 0, 0);
  CHECK(u.event_log_count == 1 && u.event_log[1].type == 0x2F && u.event_log[1].a == 9);
  // Kind 16 is refused once an entry of kind 16 is there (tested); a 13 or 14 entry refuses it too (V0).
  Record v;
  raise_award(v, 0x10, 0, 0, 0);
  raise_award(v, 0x10, 0, 0, 0);
  CHECK(v.event_log_count == 1);  // the first call found none and appended; the second found its own entry and was refused
  clear_awards(v);
  CHECK(v.event_log_count == 0 && v.event_log[1].type == 0);
  // A full list keeps taking awards in its last entry.
  Record w;
  w.event_log_count = 28;
  raise_award(w, 0x3A, 1, 0, 0);
  CHECK(w.event_log_count == 28 && w.event_log[29].type == 0x3A);
  // A count outside 0..28 (not reachable by the game's own writes): the oldest entries move out, entry 29 takes the award, the count becomes 28.
  for (const std::uint32_t outside : {29u, 0xFFFFFFFFu}) {
    Record x;
    x.event_log_count = outside;
    x.event_log[2].type = 0x41;
    raise_award(x, 0x3B, 0, 0, 0);
    CHECK(x.event_log_count == 28 && x.event_log[1].type == 0x41 && x.event_log[29].type == 0x3B);
  }
  // Kind 22 keeps the LARGER first argument (and the entry takes the new kind); kind 23 stops it.
  Record y;
  raise_award(y, 0x16, 5, 0, 0);
  raise_award(y, 0x17, 9, 0, 0);  // the entry of kind 22 becomes kind 23 with a = 9
  CHECK(y.event_log_count == 1 && y.event_log[1].type == 0x17 && y.event_log[1].a == 9);
  raise_award(y, 0x17, 4, 0, 0);  // kind 23 is there: nothing
  CHECK(y.event_log_count == 1 && y.event_log[1].a == 9);
  // Kinds outside the merging ones always append, a duplicate too.
  Record z;
  raise_award(z, 0x3A, 1, 1, 1);
  raise_award(z, 0x3A, 1, 1, 1);
  CHECK(z.event_log_count == 2);
}

void distance() {
  Record r;
  add_race_distance(r, 1000, 0);
  CHECK(r.career_distance == 621);
  add_race_distance(r, 1000, kRaceKindNoDistanceA);
  add_race_distance(r, 1000, kRaceKindNoDistanceB);
  CHECK(r.career_distance == 621);
  r.career_distance = 249999;
  r.list_unlock_level = 10;
  add_race_distance(r, 2, 0);  // +1
  CHECK(r.career_distance == 250000 && r.list_unlock_level == 13 && r.event_log[1].type == kAwardDistance250k);
  r.career_distance = 499990;
  add_race_distance(r, 100, 0);  // +62
  CHECK(r.mode_unlocked[5] == 1 && r.mode_unlocked_count == 1 && r.event_log[2].type == kAwardDistance500k);
  r.career_distance = 1499999;
  r.gp_progress = 1;
  add_race_distance(r, 2, 0);
  CHECK(r.mode_unlocked[6] == 0);  // not before Grand Prix class 2 is cleared
  r.gp_progress = 2;
  add_race_distance(r, 0, 0);
  CHECK(r.mode_unlocked[6] == 1 && r.car_state[22] == CarState::Won && r.list_unlock_level == 14 && r.mode_unlocked_count == 2);
}

void history() {
  Record r;
  for (std::size_t i = 0; i < kHistoryLength; ++i) r.history[i].time = 100 + static_cast<std::uint32_t>(i);
  HistoryPush p;
  p.mode_kind = 3;
  p.mode_code = 5;
  p.result = 2;
  p.detail = 777;
  p.car = 9;
  p.course = 4;
  p.direction = 1;
  p.time_word = 4242;
  push_history(r, p);
  CHECK(r.history[0].kind_and_code == 3 + 5 * 16 && r.history[0].car == 9 && r.history[0].course_and_direction == 11 && r.history[0].result == 2);
  CHECK(r.history[0].round_or_best_lap == 777 && r.history[0].time == 4242);
  CHECK(r.history[1].time == 100 && r.history[2].time == 101 && r.history[29].time == 128);  // every older entry keeps its own time
  CHECK(r.race_count == 1);
  r.race_count = 9999;
  push_history(r, p);
  CHECK(r.race_count == 9999);
  CHECK(history_time_word(4, 0, 11, 22) == 11);
  CHECK(history_time_word(5, 3, 11, 22) == 0);
  CHECK(history_time_word(5, 4, 11, 22) == 22);
  CHECK(history_time_word(2, 4, 11, 22) == 22);
}

void team_number() {
  Record r;
  r.team_number = 10;
  const PointsAward left = take_points_to_unlock(r, 3);
  CHECK(left.raised && left.kind == kAwardPointsLeft && left.a == 7);   // the award the game's helper tail-calls
  CHECK(r.team_number == 7 && r.points_unlock_done == 0 && r.event_log[1].type == kAwardPointsLeft && r.event_log[1].a == 7);
  const PointsAward spent = take_points_to_unlock(r, 6);  // 1 would be left: below 2
  CHECK(spent.raised && spent.kind == kAwardPointsSpent && spent.a == 0);
  CHECK(r.team_number == 1 && r.points_unlock_done == 1);
  CHECK(r.event_log_count == 1 && r.event_log[1].type == kAwardPointsSpent && r.event_log[1].a == 0);  // 0x2F takes over the entry of 0x2E
  CHECK(!take_points_to_unlock(r, 1).raised);  // done: nothing
  CHECK(r.team_number == 1 && r.event_log_count == 1);
}

void colour() {
  Record r;
  r.colour_slot = 1;
  r.emblem_index = 5;  // any other value: the index stays
  r.team_colours[1][2] = Rgb{10, 20, 30};
  CHECK(packed_team_colour(r, 2) == 10u + (30u + 30u) * 0x10000u + (20u + 30u) * 0x100u + 0x8000001Eu);
  r.emblem_index = 1;  // above 1 becomes 1
  r.team_colours[1][1] = Rgb{1, 2, 3};
  CHECK(packed_team_colour(r, 3) == 1u + 33u * 0x10000u + 32u * 0x100u + 0x8000001Eu);
  r.emblem_index = 0;  // only 1 stays 1
  CHECK(packed_team_colour(r, 3) == packed_team_colour(r, 0));
  r.colour_slot = 3;
  CHECK(packed_team_colour(r, 0) == 0);
}

void options() {
  Record r;
  std::array<PadConfig, 2> live{};
  live[1][0x2B] = 0x12;
  set_default_options(r, OptionDefaults{1, 2, 0, 12, 11, 10}, live);
  CHECK(r.option_word_a == 1 && r.option_word_b == 2 && r.volume_0 == 12 && r.volume_1 == 11 && r.volume_2 == 10 && r.pad_config[1][0x2B] == 0x12);
  const AppliedOptions a = applied_options(r);
  CHECK(a.level_0 == 13 && a.level_1 == 12 && a.level_2 == 11 && a.stereo == 1 && a.word_a == 1 && a.word_b == 2);
  CHECK(a.pad_words[1][0] == 0x12000000u && a.pad_words[1][1] == 0);  // byte +0x2B is the top byte of the word at +0x28
  r.sound_output_mode = 1;
  CHECK(applied_options(r).stereo == 0);
  r.sound_output_mode = 0xFE;  // the mode is a signed byte: 1 - (-2)
  CHECK(applied_options(r).stereo == 3);
  r.volume_0 = 127;  // an unsigned byte plus one: 128, not -128
  CHECK(applied_options(r).level_0 == 128);
}

void mode_gate() {
  Record r;
  r.mode_unlocked = {1, 0, 1, 0, 1, 0, 0};
  r.mode_unlocked_count = 4;
  CHECK(mode_list_item(r, 0) == 0x28);       // the first unlocked mode
  CHECK(mode_list_item(r, 1) == 0x2A);       // mode 1 is locked: the second row is mode 2
  CHECK(mode_list_item(r, 2) == 0x2C);
  r.car_state[6] = CarState::Won;
  CHECK(car_group_reached(r, CarGroup::First) && !car_group_reached(r, CarGroup::Second));
  CHECK(mode_list_gate(r, 0x2A).gate == ModeGate::Open);
  CHECK(mode_list_gate(r, 0x2D).gate == ModeGate::ShutByGroup1 && mode_list_gate(r, 0x2D).item == 0x31);
  r.car_state[6] = CarState::Available;
  CHECK(mode_list_gate(r, 0x2C).gate == ModeGate::ShutByGroup0 && mode_list_gate(r, 0x2C).item == 0x27);
  CHECK(mode_list_gate(r, 0x30).gate == ModeGate::Open && mode_list_gate(r, 0x30).item == 0x30);
}

void password() {
  PasswordTables t;
  for (std::size_t i = 0; i < 32; ++i) t.alphabet[i] = static_cast<std::uint8_t>(i);
  for (std::size_t i = 0; i < 11; ++i) t.key[i] = static_cast<std::uint8_t>(i);
  // All fields zero, random bits zero: every word is 0x357 (855), the check value is 5 * 855 mod 1024 = 179, the key starts at 179 mod 11 = 3.
  const auto zero = encode_password(PasswordFields{}, t, 0);
  CHECK(zero.ok());
  if (zero.ok()) {
    const Password want = {26, 26, 27, 26, 28, 26, 29, 26, 30, 26, 19, 5};
    CHECK(zero.value == want);
  }
  // The two random bits are in the fifth word; others ignored.
  const auto rnd = encode_password(PasswordFields{}, t, 3);
  const auto rnd2 = encode_password(PasswordFields{}, t, 7);
  CHECK(rnd.ok() && rnd2.ok() && rnd.value == rnd2.value && rnd.value != zero.value);
  // Out of range: refused.
  PasswordFields f;
  f.total_time = 480000;
  CHECK(!encode_password(f, t, 0).ok());
  f = PasswordFields{};
  f.lap_time = 240000;
  CHECK(!encode_password(f, t, 0).ok());
  f = PasswordFields{};
  f.car = 27;
  CHECK(!encode_password(f, t, 0).ok());
  f = PasswordFields{};
  f.course_kind = 14;
  CHECK(!encode_password(f, t, 0).ok());
  f = PasswordFields{};
  f.pad_class = 3;
  CHECK(!encode_password(f, t, 0).ok());
  f = PasswordFields{};
  f.course_kind = 13;
  f.car = 26;
  f.lap_time = 239999;
  f.total_time = 479999;
  f.pad_class = 2;
  CHECK(encode_password(f, t, 0).ok());
}

}  // namespace

int main() {
  awards();
  distance();
  history();
  team_number();
  colour();
  options();
  mode_gate();
  password();
  if (g_failures != 0) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("career rules: all checks passed\n");
  return 0;
}
