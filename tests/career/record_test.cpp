// A fresh record from a defaults struct, and the recording fake of the SaveStore contract (K1).
#include <cstdint>
#include <cstdio>
#include <string_view>

#include "career/codec.h"
#include "career/new_record.h"
#include "career/recording_save_store.h"
#include "check.h"

using namespace kamata::career;

int g_failures = 0;

namespace {

// Made-up defaults: distinguishable values, none of the game's.
RecordDefaults made_up_defaults() {
  RecordDefaults d;
  for (std::size_t i = 0; i < kDifficultyCount; ++i) {
    Record& r = d.templates[i];
    r.team_number = 11;
    r.mode_unlocked[2] = 1;
    r.team_colours[1][2] = Rgb{1, 2, 3};
    r.time_attack[1].best_lap[0][0].value = 1000 + static_cast<std::uint32_t>(i);
    r.gp_round_best[0].best_lap = 2000 + static_cast<std::uint32_t>(i);
    r.name_long[5] = 'x';  // a template's own names are replaced
  }
  return d;
}

void new_record() {
  const RecordDefaults defaults = made_up_defaults();
  auto r = make_new_record(defaults, NewEntry{"ABCDEFGHIJKLMNOP", "ABCDEFGH", 2});
  CHECK(r.ok());
  if (!r.ok()) return;
  CHECK(r.value.name_long[15] == 'P' && r.value.name_long[16] == 0);
  CHECK(r.value.name_short[7] == 'H' && r.value.name_short[8] == 0);
  CHECK(r.value.difficulty == 2);
  CHECK(r.value.time_attack[1].best_lap[0][0].value == 1002);  // the difficulty's template
  CHECK(r.value.gp_round_best[0].best_lap == 2002);
  CHECK(r.value.team_number == 11 && r.value.mode_unlocked[2] == 1);
  CHECK((r.value.team_colours[1][2] == Rgb{1, 2, 3}));

  auto short_one = make_new_record(defaults, NewEntry{"X", "", 0});
  CHECK(short_one.ok());
  CHECK(short_one.value.name_short[0] == 0);
  CHECK(short_one.value.name_long[1] == 0 && short_one.value.name_long[5] == 0);  // the bytes after the terminator are zero

  // A fresh record survives the codec as a used slot, equal to itself.
  SaveFile f;
  f.slots[1].record = r.value;
  auto bytes = encode(f);
  CHECK(bytes.ok());
  auto back = decode(bytes.value);
  CHECK(back.ok());
  if (back.ok()) {
    CHECK(!back.value.slots[0].record && !back.value.slots[2].record);
    CHECK(back.value.slots[1].record && *back.value.slots[1].record == r.value);
  }
}

// The record the difficulty screen's exit leaves: bytes the initialiser writes come from the template, the others (the options) stay as the record held them, the award list is emptied.
void fresh_record_over_previous() {
  RecordDefaults d = made_up_defaults();
  Record previous;
  previous.option_word_a = 0x1234;
  previous.team_number = 50;
  previous.event_log_count = 3;
  previous.event_log[1].a = 9;
  const std::array<std::uint8_t, kSlotSize> template_bytes = encode_record(d.templates[1]);
  const std::array<std::uint8_t, kSlotSize> previous_bytes = encode_record(previous);
  for (std::size_t i = 0; i < kSlotSize; ++i) d.written[1][i] = template_bytes[i] != previous_bytes[i] && i < 0x2290 ? 1 : 0;   // everything the made-up template sets below the options
  d.written[1][0x83] = 1;   // team_number

  const Record r = fresh_record(d, previous, 1);
  CHECK(r.difficulty == 1);
  CHECK(r.team_number == 11);                  // written by the initialiser: the template's
  CHECK(r.option_word_a == 0x1234);                 // not written: the previous record's
  CHECK(r.time_attack[1].best_lap[0][0].value == 1001);
  CHECK(r.event_log_count == 0 && r.event_log[1].a == 0);   // the award list is cleared

  // No mask known (all zero): the whole template, with the difficulty and an empty award list.
  RecordDefaults unknown = made_up_defaults();
  const Record whole = fresh_record(unknown, previous, 2);
  CHECK(whole.option_word_a == 0 && whole.team_number == 11 && whole.difficulty == 2);
  // A difficulty outside 0..2 is clamped.
  CHECK(fresh_record(unknown, previous, 7).difficulty == 2 && fresh_record(unknown, previous, -3).difficulty == 0);
}

void new_record_refusals() {
  const RecordDefaults d = made_up_defaults();
  CHECK(!make_new_record(d, NewEntry{"", "A", 0}).ok());
  CHECK(!make_new_record(d, NewEntry{"ABCDEFGHIJKLMNOPQ", "A", 0}).ok());
  CHECK(!make_new_record(d, NewEntry{"A", "ABCDEFGHI", 0}).ok());
  CHECK(!make_new_record(d, NewEntry{"A", "A", 3}).ok());
  CHECK(!make_new_record(d, NewEntry{"A", "A", -1}).ok());
  CHECK(!make_new_record(d, NewEntry{std::string_view("\0A", 2), "A", 0}).ok());
}

void recording_store() {
  RecordingSaveStore store;
  SaveStore& s = store;  // the contract's interface
  CHECK(s.state(0) == SlotState::Empty);
  CHECK(!s.load(0).ok());
  Record r;
  r.name_long[0] = 'Z';
  CHECK(s.save(1, r).ok());
  CHECK(s.state(1) == SlotState::Used);
  auto back = s.load(1);
  CHECK(back.ok() && back.value == r);
  CHECK(s.state(3) == SlotState::Empty);
  CHECK(!s.save(3, r).ok());
  CHECK(!s.save(0, Record{}).ok());  // no first name byte: refused as the contract says
  CHECK(s.state(0) == SlotState::Empty);
  store.fail_saves(true);
  CHECK(!s.save(0, r).ok());
  CHECK(s.state(0) == SlotState::Empty);
  store.set_unreadable(2, true);
  CHECK(s.state(2) == SlotState::Unreadable);
  CHECK(!s.load(2).ok());
  store.fail_loads(true);
  CHECK(!s.load(1).ok());

  const auto& calls = store.calls();
  CHECK(calls.size() == 14);
  CHECK((calls[0] == RecordingSaveStore::Entry{RecordingSaveStore::Call::State, 0}));
  CHECK((calls[1] == RecordingSaveStore::Entry{RecordingSaveStore::Call::Load, 0}));
  CHECK((calls[2] == RecordingSaveStore::Entry{RecordingSaveStore::Call::Save, 1}));
  store.clear_calls();
  CHECK(store.calls().empty());
  store.put(0, r);  // set-up is not logged
  CHECK(store.calls().empty());
  CHECK(s.state(0) == SlotState::Used);
}

}  // namespace

int main() {
  new_record();
  new_record_refusals();
  fresh_record_over_previous();
  recording_store();
  if (g_failures != 0) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("career record: all checks passed\n");
  return 0;
}
