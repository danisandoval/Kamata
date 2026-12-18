// V0 for the career's rules (K8 C2, src/career/rules; docs/status/k8/ledger-rules.md part 1): Fukami's generated functions compiled in place and run under Kamata's execution layer
// (tests/v0/ee) against the ports, on the same fuzzed input. The record lives in the guest's memory exactly as the slot (0x1E2D160, 0x2340 bytes), so the port runs on `decode_record` of those
// bytes and its result is compared as `encode_record` with the bytes the generated function left: every field of the record, not only the ones the rule is meant to write (a stray write fails).
// Cases: RL01 0x24D008, RL02 0x251240 and 0x251620, RL03 0x28B990, RL04 0x273FA8, RL05 0x27A1A8 and 0x24D6B8, RL06 0x274B08, RL11 0x290750 (the password). Built only with -DKAMATA_FUKAMI_DIR.
// Callees the rules call that are not rules are stubs that log their arguments (the sound and pad set-up, the text line, the random number); the tables the generated functions read from the
// executable (the car table, the password's alphabet and key) are made-up bytes in the test's memory and handed to the port the same way.
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "ps2_runtime_macros.h"  // Kamata's layer, tests/v0/ee

#include "career/codec.h"
#include "career/rules/awards.h"
#include "career/rules/points_to_unlock.h"
#include "career/rules/colour.h"
#include "career/rules/distance.h"
#include "career/rules/history.h"
#include "career/rules/options.h"
#include "career/rules/password.h"
#include "v0.h"

void sub_0024D008_0x24d008(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void sub_00251240_0x251240(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void sub_00251620_0x251620(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void sub_0028B990_0x28b990(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void sub_00273FA8_0x273fa8(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void sub_00274B08_0x274b08(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void sub_0027A1A8_0x27a1a8(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void sub_0024D6B8_0x24d6b8(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void sub_00290750_0x290750(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);

namespace {

using namespace kamata;
using namespace kamata::v0;
using GenFn = void (*)(uint8_t*, R5900Context*, PS2Runtime*);

PS2Runtime g_rt;
std::uint64_t g_checks = 0;
std::uint64_t g_failures = 0;

constexpr std::uint32_t kRecord = 0x01E2D160u;
constexpr std::uint32_t kRaceKind = 0x01DBFCE0u;
constexpr std::uint32_t kDirectionWord = 0x01DBFCF0u;
constexpr std::uint32_t kCourseWord = 0x01DBFCF8u;
constexpr std::uint32_t kKind5Sub = 0x01DC09FCu;
constexpr std::uint32_t kSharedWord = 0x01DC098Cu;
constexpr std::uint32_t kCarTable = 0x00304A48u;   // a u16 per car at car * 12
constexpr std::uint32_t kModeTable = 0x0032AE60u;  // RL01's per-kind routine table: every entry is the function's own epilogue
constexpr std::uint32_t kEpilogue = 0x0024D1BCu;
constexpr std::uint32_t kLivePads = 0x01DBFAF0u;   // the two controller blocks, 0x5C each, back to back
constexpr std::uint32_t kGp = 0x00400000u;               // the context's global pointer: the generated code reaches the game's option variables as gp - 0x58B0 and gp - 0x5864
constexpr std::uint32_t kOptionWordB = kGp - 0x58B0u;
constexpr std::uint32_t kOptionWordA = kGp - 0x5864u;
constexpr std::uint32_t kAlphabet = 0x0030C1B0u;
constexpr std::uint32_t kKey = 0x0030C1D8u;
constexpr std::uint32_t kPwFields = 0x00300000u;
constexpr std::uint32_t kPwOut = 0x01D6AC60u;
constexpr std::uint32_t kMask = 0x01FFFFFFu;

struct Call {
  std::uint32_t id, a0, a1, a2;
  bool operator==(const Call&) const = default;
};
std::vector<Call> g_calls;
std::uint32_t g_kind4Value = 0;
std::uint32_t g_random = 0;
std::uint32_t g_randomDraws = 0;

}  // namespace

// The callees that are not rules, with the generated functions' names and signature.
void sub_002D5ED0_0x2d5ed0(uint8_t*, R5900Context*, PS2Runtime*) {}  // the distance's text line: the screen's
void sub_0027FC88_0x27fc88(uint8_t*, R5900Context* ctx, PS2Runtime*) { SET_GPR_U32(ctx, 2, g_kind4Value); }
void sub_0020EBF8_0x20ebf8(uint8_t*, R5900Context* ctx, PS2Runtime*) { g_calls.push_back({1, GPR_U32(ctx, 4), GPR_U32(ctx, 5), GPR_U32(ctx, 6)}); }
void sub_002993E0_0x2993e0(uint8_t*, R5900Context* ctx, PS2Runtime*) { g_calls.push_back({2, GPR_U32(ctx, 4), GPR_U32(ctx, 5), 0}); }
void sub_002993C8_0x2993c8(uint8_t*, R5900Context* ctx, PS2Runtime*) { g_calls.push_back({3, GPR_U32(ctx, 4), 0, 0}); }
void sub_002D5F40_0x2d5f40(uint8_t*, R5900Context* ctx, PS2Runtime*) {
  ++g_randomDraws;
  SET_GPR_U32(ctx, 2, g_random);
}
void sub_002D6730_0x2d6730(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {  // strcpy
  std::uint8_t* d = rdram + (GPR_U32(ctx, 4) & kMask);
  const std::uint8_t* s = rdram + (GPR_U32(ctx, 5) & kMask);
  while ((*d++ = *s++) != 0) {
  }
}

namespace {

// Runs a generated function with up to four arguments (signed 32-bit values, sign-extended as the game passes them) on a fresh context; returns v0.
std::uint32_t invoke(GuestMem& mem, GenFn fn, std::int32_t a0 = 0, std::int32_t a1 = 0, std::int32_t a2 = 0, std::int32_t a3 = 0) {
  R5900Context ctx;
  SET_GPR_U32(&ctx, 28, 0x00400000u);
  SET_GPR_U32(&ctx, 29, 0x00280000u);
  SET_GPR_U32(&ctx, 31, 0x21DFBCu);
  SET_GPR_S32(&ctx, 4, a0);
  SET_GPR_S32(&ctx, 5, a1);
  SET_GPR_S32(&ctx, 6, a2);
  SET_GPR_S32(&ctx, 7, a3);
  fn(mem.base(), &ctx, &g_rt);
  return GPR_U32(&ctx, 2);
}

void fail(const char* rule, std::uint64_t i, const std::string& what) {
  ++g_failures;
  static std::map<std::string, int> perRule;
  if (++perRule[rule] <= 3) std::printf("FAIL %s iteration %llu: %s\n", rule, static_cast<unsigned long long>(i), what.c_str());
}

// A record whose bytes are random, then bent into the ranges the rules are about: an input that every field of can hold the thresholds, the kinds and the counts the rules branch on.
career::Record random_record(Rng& rng) {
  std::array<std::uint8_t, career::kSlotSize> b;
  for (auto& x : b) x = static_cast<std::uint8_t>(rng.u32() >> 24);
  career::Record r = career::decode_record(b);
  static constexpr std::uint8_t kTypes[] = {0x00, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x10, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x2E, 0x2F, 0x34, 0x37, 0x38};
  for (auto& e : r.event_log) {
    e.type = rng.below(4) == 0 ? static_cast<std::uint8_t>(rng.u32() >> 24) : kTypes[rng.below(sizeof kTypes)];
    e.a = static_cast<std::uint8_t>(rng.below(4) == 0 ? rng.u32() >> 24 : rng.below(3));
    e.b = static_cast<std::uint8_t>(rng.below(4) == 0 ? rng.u32() >> 24 : rng.below(3));
  }
  r.event_log_count = rng.below(6) == 0 ? 28 : rng.below(29);
  static constexpr std::uint32_t kEdges[] = {0, 249999, 250000, 499999, 500000, 1499999, 1500000, 0xFFFFFF00u, 0x7FFFFFFFu};
  r.career_distance = rng.below(3) == 0 ? static_cast<std::uint32_t>(rng.u32()) : kEdges[rng.below(9)] + rng.below(3) - 1;
  r.mode_unlocked[5] = static_cast<std::uint8_t>(rng.below(2));
  r.mode_unlocked[6] = static_cast<std::uint8_t>(rng.below(2));
  r.mode_unlocked_count = static_cast<std::uint8_t>(rng.below(9));
  static constexpr std::uint32_t kLevels[] = {10, 13, 14, 0, 11, 0xFFFFFFFFu};
  r.list_unlock_level = rng.below(3) == 0 ? rng.u32() % 20 : kLevels[rng.below(6)];
  r.gp_progress = static_cast<std::int8_t>(static_cast<int>(rng.below(10)) - 3);
  r.team_number = static_cast<std::int8_t>(rng.below(4) == 0 ? rng.u32() >> 24 : rng.below(30));
  r.points_unlock_done = static_cast<std::uint8_t>(rng.below(4) == 0 ? 1 : (rng.below(8) == 0 ? rng.u32() >> 24 : 0));
  r.race_count = static_cast<std::uint16_t>(rng.below(3) == 0 ? 9998 + rng.below(3) : rng.u32() >> 16);
  r.emblem_index = static_cast<std::int8_t>(rng.below(5) == 0 ? static_cast<int>(rng.u32() >> 24) : static_cast<int>(rng.below(3)));
  r.colour_slot = static_cast<std::int8_t>(rng.below(3));
  r.selected_car = static_cast<std::int16_t>(rng.below(27));
  return r;
}

void put_record(GuestMem& mem, const career::Record& r) {
  const auto b = career::encode_record(r);
  std::memcpy(mem.base() + kRecord, b.data(), b.size());
}

// The memory's record against the port's, field by field through the codec: the first differing byte is reported by its slot offset.
bool same_record(const GuestMem& mem, const career::Record& port, std::string& why) {
  ++g_checks;
  const auto want = career::encode_record(port);
  for (std::size_t i = 0; i < want.size(); ++i) {
    if (mem.base()[kRecord + i] != want[i]) {
      char buf[96];
      std::snprintf(buf, sizeof buf, "slot byte 0x%zX: generated %02X, port %02X", i, mem.base()[kRecord + i], want[i]);
      why = buf;
      return false;
    }
  }
  return true;
}

struct Cover {
  std::uint64_t hits[12] = {};
};

// ---- RL01 --------------------------------------------------------------------------------------------------------------------------------------------------------------------------
void rl01(std::uint64_t n) {
  Rng rng(0xC2000001u);
  Cover c;
  for (std::uint64_t i = 0; i < n; ++i) {
    GuestMem mem;
    career::Record r = random_record(rng);
    put_record(mem, r);
    const std::uint32_t kind = rng.below(10);
    mem.write32(kRaceKind, kind);
    for (std::uint32_t k = 0; k < 7; ++k) mem.write32(kModeTable + 4 * k, kEpilogue);
    const std::int32_t distance = static_cast<std::int32_t>(rng.below(4) == 0 ? rng.u32() : rng.below(400000)) - (rng.below(20) == 0 ? 1000 : 0);
    const career::Record before = r;
    invoke(mem, sub_0024D008_0x24d008, distance);
    career::add_race_distance(r, distance, kind);
    std::string why;
    if (!same_record(mem, r, why)) fail("RL01 0x24D008", i, why + " (kind " + std::to_string(kind) + ", distance " + std::to_string(distance) + ")");
    c.hits[0] += r.career_distance != before.career_distance;
    c.hits[1] += r.mode_unlocked[5] != before.mode_unlocked[5];
    c.hits[2] += r.mode_unlocked[6] != before.mode_unlocked[6];
    c.hits[3] += r.list_unlock_level != before.list_unlock_level;
  }
  std::printf("RL01 0x24D008: %llu runs; the distance moved %llu, flag 5 set %llu, flag 6 set %llu, the list level moved %llu\n", static_cast<unsigned long long>(n), static_cast<unsigned long long>(c.hits[0]),
              static_cast<unsigned long long>(c.hits[1]), static_cast<unsigned long long>(c.hits[2]), static_cast<unsigned long long>(c.hits[3]));
}

// ---- RL02 --------------------------------------------------------------------------------------------------------------------------------------------------------------------------
void rl02(std::uint64_t n) {
  Rng rng(0xC2000002u);
  static constexpr std::int32_t kKinds[] = {0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x10, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x2E, 0x2F, 0x34, 0x37, 0x38, 0x00, 0x01, 0x3A};
  std::uint64_t grew = 0, merged = 0;
  for (std::uint64_t i = 0; i < n; ++i) {
    GuestMem mem;
    career::Record r = random_record(rng);
    put_record(mem, r);
    // A run of awards on the same list, so merges and the full list are reached.
    const unsigned awards = 1 + rng.below(4);
    for (unsigned k = 0; k < awards; ++k) {
      std::int32_t kind = rng.below(10) == 0 ? static_cast<std::int32_t>(rng.below(0x40)) : kKinds[rng.below(sizeof kKinds / sizeof kKinds[0])];
      if (rng.below(40) == 0) kind = static_cast<std::int32_t>(rng.u32());  // outside every kind: negative and above 255 too
      std::int32_t a = static_cast<std::int32_t>(rng.below(8) == 0 ? rng.below(300) : rng.below(3));
      std::int32_t b = static_cast<std::int32_t>(rng.below(8) == 0 ? rng.below(300) : rng.below(3));
      if (rng.below(30) == 0) a = -static_cast<std::int32_t>(rng.below(300));  // a negative argument matches no stored byte
      if (rng.below(30) == 0) b = -static_cast<std::int32_t>(rng.below(300));
      const std::int32_t value = static_cast<std::int32_t>(rng.below(300)) - (rng.below(6) == 0 ? 40 : 0);
      const std::uint32_t countBefore = r.event_log_count;
      invoke(mem, sub_00251240_0x251240, kind, a, b, value);
      career::raise_award(r, kind, a, b, value);
      std::string why;
      if (!same_record(mem, r, why)) {
        fail("RL02 0x251240", i, why + " (kind " + std::to_string(kind) + ", a " + std::to_string(a) + ", b " + std::to_string(b) + ", value " + std::to_string(value) + ", count " + std::to_string(countBefore) + ")");
        break;
      }
      (r.event_log_count > countBefore ? grew : merged) += 1;
    }
  }
  std::printf("RL02 0x251240: %llu lists; %llu awards grew the list, %llu merged or were refused\n", static_cast<unsigned long long>(n), static_cast<unsigned long long>(grew), static_cast<unsigned long long>(merged));
}

void rl02_clear(std::uint64_t n) {
  Rng rng(0xC2000003u);
  for (std::uint64_t i = 0; i < n; ++i) {
    GuestMem mem;
    career::Record r = random_record(rng);
    put_record(mem, r);
    invoke(mem, sub_00251620_0x251620);
    career::clear_awards(r);
    std::string why;
    if (!same_record(mem, r, why)) fail("RL02 0x251620", i, why);
  }
  std::printf("RL02 0x251620: %llu runs\n", static_cast<unsigned long long>(n));
}

// ---- RL03 --------------------------------------------------------------------------------------------------------------------------------------------------------------------------
void rl03(std::uint64_t n) {
  Rng rng(0xC2000004u);
  std::uint64_t kinds[10] = {};
  for (std::uint64_t i = 0; i < n; ++i) {
    GuestMem mem;
    career::Record r = random_record(rng);
    put_record(mem, r);
    const std::uint32_t kind = rng.below(10);
    const std::uint32_t sub = rng.below(2) ? 4u : rng.below(8);
    g_kind4Value = rng.u32();
    const std::uint32_t shared = rng.u32();
    const std::uint32_t direction = rng.below(2), course = rng.below(7);
    mem.write32(kRaceKind, kind);
    mem.write32(kKind5Sub, sub);
    mem.write32(kSharedWord, shared);
    mem.write32(kDirectionWord, direction);
    mem.write32(kCourseWord, course);
    for (std::uint32_t k = 0; k < 28; ++k) mem.write32(kCarTable + 12 * k, rng.u32() & 0xFFFFu);  // a u16 per car at its stride (the rest of the entry is the noise of neighbours)
    const std::uint8_t pk = static_cast<std::uint8_t>(rng.u32() >> 24), pc = static_cast<std::uint8_t>(rng.u32() >> 24), pr = static_cast<std::uint8_t>(rng.u32() >> 24);
    const std::uint32_t detail = rng.u32();
    career::HistoryPush p;
    p.mode_kind = pk;
    p.mode_code = pc;
    p.result = pr;
    p.detail = detail;
    p.car = static_cast<std::uint8_t>(mem.read32(kCarTable + 12 * static_cast<std::uint32_t>(r.selected_car)));
    p.course = static_cast<std::uint8_t>(course);
    p.direction = static_cast<std::uint8_t>(direction);
    p.time_word = career::history_time_word(kind, sub, g_kind4Value, shared);
    invoke(mem, sub_0028B990_0x28b990, static_cast<std::int8_t>(pk), static_cast<std::int8_t>(pc), static_cast<std::int8_t>(pr), static_cast<std::int32_t>(detail));
    career::push_history(r, p);
    std::string why;
    if (!same_record(mem, r, why)) fail("RL03 0x28B990", i, why + " (race kind " + std::to_string(kind) + ")");
    ++kinds[kind];
  }
  std::printf("RL03 0x28B990: %llu runs; race kinds 4 and 5: %llu and %llu\n", static_cast<unsigned long long>(n), static_cast<unsigned long long>(kinds[4]), static_cast<unsigned long long>(kinds[5]));
}

// ---- RL04 --------------------------------------------------------------------------------------------------------------------------------------------------------------------------
void rl04(std::uint64_t n) {
  Rng rng(0xC2000005u);
  std::uint64_t spent = 0, left = 0;
  for (std::uint64_t i = 0; i < n; ++i) {
    GuestMem mem;
    career::Record r = random_record(rng);
    put_record(mem, r);
    const std::int32_t taken = static_cast<std::int32_t>(rng.below(40)) - (rng.below(8) == 0 ? 20 : 0);
    const std::uint8_t doneBefore = r.points_unlock_done;
    invoke(mem, sub_00273FA8_0x273fa8, taken);
    career::take_points_to_unlock(r, taken);
    std::string why;
    if (!same_record(mem, r, why)) fail("RL04 0x273FA8", i, why + " (taken " + std::to_string(taken) + ")");
    if (doneBefore == 0) (r.points_unlock_done ? spent : left) += 1;
  }
  std::printf("RL04 0x273FA8: %llu runs; %llu ran the points out, %llu left some\n", static_cast<unsigned long long>(n), static_cast<unsigned long long>(spent), static_cast<unsigned long long>(left));
}

// ---- RL06 --------------------------------------------------------------------------------------------------------------------------------------------------------------------------
void rl06(std::uint64_t n) {
  Rng rng(0xC2000006u);
  for (std::uint64_t i = 0; i < n; ++i) {
    GuestMem mem;
    career::Record r = random_record(rng);
    put_record(mem, r);
    const std::int32_t index = static_cast<std::int32_t>(rng.below(4));
    // The remapped index must stay inside the table the port keeps (the game reads on past it: see colour.h); emblem 1 and 0 map into 0..1, any other value keeps the index.
    const std::uint32_t got = invoke(mem, sub_00274B08_0x274b08, index);
    const std::uint32_t port = career::packed_team_colour(r, static_cast<std::uint32_t>(index));
    ++g_checks;
    if (got != port) fail("RL06 0x274B08", i, "generated " + std::to_string(got) + ", port " + std::to_string(port) + " (emblem " + std::to_string(r.emblem_index) + ", index " + std::to_string(index) + ")");
  }
  std::printf("RL06 0x274B08: %llu runs\n", static_cast<unsigned long long>(n));
}

// ---- RL05 --------------------------------------------------------------------------------------------------------------------------------------------------------------------------
// The defaults' values are the game's (the test may hold them: the source does not): both words 0, output mode 0, the three levels 12.
void rl05_defaults(std::uint64_t n) {
  Rng rng(0xC2000007u);
  const career::OptionDefaults defaults{0, 0, 0, 12, 12, 12};
  for (std::uint64_t i = 0; i < n; ++i) {
    GuestMem mem;
    career::Record r = random_record(rng);
    put_record(mem, r);
    mem.fill_noise(kLivePads, 2 * 0x5C, rng);
    std::array<career::PadConfig, 2> live;
    for (std::size_t p = 0; p < 2; ++p) std::memcpy(live[p].data(), mem.base() + kLivePads + p * 0x5C, 0x5C);
    g_calls.clear();
    invoke(mem, sub_0027A1A8_0x27a1a8);
    career::set_default_options(r, defaults, live);
    std::string why;
    if (!same_record(mem, r, why)) fail("RL05 0x27A1A8", i, why);
    // The levels and the stereo choice the function hands to the sound set-up, as the port says the record then applies them.
    const career::AppliedOptions a = career::applied_options(r);
    const std::vector<Call> want = {{2, 0, static_cast<std::uint8_t>(a.level_0), 0}, {2, 1, static_cast<std::uint8_t>(a.level_1), 0}, {2, 2, static_cast<std::uint8_t>(a.level_2), 0},
                                    {3, static_cast<std::uint32_t>(a.stereo), 0, 0}};
    ++g_checks;
    bool same = g_calls.size() == want.size();
    for (std::size_t k = 0; same && k < want.size(); ++k) same = g_calls[k].id == want[k].id && g_calls[k].a0 == want[k].a0 && (want[k].id != 2 || g_calls[k].a1 == want[k].a1);
    if (!same) fail("RL05 0x27A1A8 calls", i, "the sound set-up calls differ");
  }
  std::printf("RL05 0x27A1A8: %llu runs\n", static_cast<unsigned long long>(n));
}

void rl05_apply(std::uint64_t n) {
  Rng rng(0xC2000008u);
  for (std::uint64_t i = 0; i < n; ++i) {
    GuestMem mem;
    career::Record r = random_record(rng);
    for (auto& blk : r.pad_config)
      for (auto& x : blk) x = static_cast<std::uint8_t>(rng.u32() >> 24);
    r.volume_0 = static_cast<std::uint8_t>(rng.u32() >> 24);
    r.volume_1 = static_cast<std::uint8_t>(rng.u32() >> 24);
    r.volume_2 = static_cast<std::uint8_t>(rng.u32() >> 24);
    r.sound_output_mode = static_cast<std::uint8_t>(rng.below(3) == 0 ? rng.u32() >> 24 : rng.below(2));
    put_record(mem, r);
    mem.fill_noise(kLivePads, 2 * 0x5C, rng);
    g_calls.clear();
    invoke(mem, sub_0024D6B8_0x24d6b8);
    const career::AppliedOptions a = career::applied_options(r);
    ++g_checks;
    bool ok = true;
    for (std::size_t p = 0; p < 2; ++p) ok = ok && std::memcmp(mem.base() + kLivePads + p * 0x5C, a.pad_configs[p].data(), 0x5C) == 0;
    ok = ok && mem.read32(kOptionWordA) == a.word_a && mem.read32(kOptionWordB) == a.word_b;
    std::vector<Call> want;
    for (std::uint32_t p = 0; p < 2; ++p)
      for (std::uint32_t k : {2u, 1u, 0u, 3u, 4u}) want.push_back({1, p, k, a.pad_words[p][k]});
    want.push_back({2, 0, static_cast<std::uint8_t>(a.level_0), 0});
    want.push_back({2, 1, static_cast<std::uint8_t>(a.level_1), 0});
    want.push_back({2, 2, static_cast<std::uint8_t>(a.level_2), 0});
    want.push_back({3, static_cast<std::uint32_t>(a.stereo), 0, 0});
    ok = ok && g_calls.size() == want.size();
    for (std::size_t k = 0; ok && k < want.size(); ++k) {
      const Call& g = g_calls[k];
      ok = g.id == want[k].id && g.a0 == want[k].a0 && (want[k].id == 3 || (want[k].id == 2 ? g.a1 == want[k].a1 : (g.a1 == want[k].a1 && g.a2 == want[k].a2)));
    }
    if (!ok) {
      bool padsOk = true;
      for (std::size_t p = 0; p < 2; ++p) padsOk = padsOk && std::memcmp(mem.base() + kLivePads + p * 0x5C, a.pad_configs[p].data(), 0x5C) == 0;
      std::string what = std::string(padsOk ? "pads equal" : "pads differ") + (mem.read32(kOptionWordA) == a.word_a ? ", word a equal" : ", word a differs") +
                         (mem.read32(kOptionWordB) == a.word_b ? ", word b equal; " : ", word b differs; ") + "the pad blocks, the option words or the set-up calls differ: " + std::to_string(g_calls.size()) + " calls, expected " + std::to_string(want.size());
      for (std::size_t k = 0; k < g_calls.size() && k < want.size(); ++k)
        if (!(g_calls[k].id == want[k].id && g_calls[k].a0 == want[k].a0)) {
          what += "; call " + std::to_string(k) + " is " + std::to_string(g_calls[k].id) + "(" + std::to_string(g_calls[k].a0) + "," + std::to_string(g_calls[k].a1) + "," + std::to_string(g_calls[k].a2) + ")";
          break;
        }
      for (std::size_t k = 0; k < g_calls.size() && k < want.size(); ++k)
        if (g_calls[k].id == want[k].id && (g_calls[k].a1 != want[k].a1 || g_calls[k].a2 != want[k].a2)) {
          what += "; call " + std::to_string(k) + " args (" + std::to_string(g_calls[k].a1) + "," + std::to_string(g_calls[k].a2) + ") want (" + std::to_string(want[k].a1) + "," + std::to_string(want[k].a2) + ")";
          break;
        }
      fail("RL05 0x24D6B8", i, what);
    }
    std::string why;
    career::Record unchanged = r;
    if (!same_record(mem, unchanged, why)) fail("RL05 0x24D6B8 record", i, why);  // applying writes nothing in the record
  }
  std::printf("RL05 0x24D6B8: %llu runs\n", static_cast<unsigned long long>(n));
}

// ---- RL11 --------------------------------------------------------------------------------------------------------------------------------------------------------------------------
void rl11(std::uint64_t n) {
  Rng rng(0xC2000009u);
  std::uint64_t made = 0, refused = 0;
  for (std::uint64_t i = 0; i < n; ++i) {
    GuestMem mem;
    career::PasswordTables t;
    for (auto& x : t.alphabet) x = static_cast<std::uint8_t>(1 + rng.below(255));
    for (auto& x : t.key) x = static_cast<std::uint8_t>(1 + rng.below(255));
    std::memcpy(mem.base() + kAlphabet, t.alphabet.data(), 32);
    std::memcpy(mem.base() + kKey, t.key.data(), 11);
    // Fields mostly in range, sometimes one just outside.
    career::PasswordFields f;
    f.course_kind = rng.below(14);
    f.car = rng.below(27);
    f.lap_time = rng.below(240000);
    f.total_time = rng.below(480000);
    f.pad_class = rng.below(3);
    switch (rng.below(12)) {
      case 0: f.course_kind = 14 + rng.below(3); break;
      case 1: f.car = 27 + rng.below(3); break;
      case 2: f.lap_time = 240000 + rng.below(3); break;
      case 3: f.total_time = 480000 + rng.below(3); break;
      case 4: f.pad_class = 3 + rng.below(3); break;
      case 5: f.lap_time = 239999; f.total_time = 479999; break;
      default: break;
    }
    g_random = rng.u32();
    const std::uint32_t words[5] = {f.course_kind, f.car, f.lap_time, f.total_time, f.pad_class};
    for (std::uint32_t k = 0; k < 5; ++k) mem.write32(kPwFields + 4 * k, words[k]);
    std::memset(mem.base() + kPwOut, 0xAA, 16);
    g_randomDraws = 0;
    const std::uint32_t answer = invoke(mem, sub_00290750_0x290750, static_cast<std::int32_t>(kPwFields), static_cast<std::int32_t>(kPwOut));
    const auto port = career::encode_password(f, t, g_random);
    ++g_checks;
    // The game answers exactly 1 when it refuses and 0 when it makes a code; a refusal draws no random number and leaves the output alone.
    if (answer != (port.ok() ? 0u : 1u)) {
      fail("RL11 0x290750", i, "the answer differs: generated " + std::to_string(answer) + ", port " + (port.ok() ? "makes a code" : "refuses"));
      continue;
    }
    if (!port.ok()) {
      ++refused;
      bool untouched = g_randomDraws == 0;
      for (int k = 0; k < 16; ++k) untouched = untouched && mem.base()[kPwOut + k] == 0xAA;
      if (!untouched) fail("RL11 0x290750", i, "a refusal drew a random number or wrote the output");
      continue;
    }
    if (g_randomDraws != 1) fail("RL11 0x290750", i, "a code drew " + std::to_string(g_randomDraws) + " random numbers, not one");
    ++made;
    const bool same = std::memcmp(mem.base() + kPwOut, port.value.data(), 12) == 0 && mem.base()[kPwOut + 12] == 0;
    if (!same) fail("RL11 0x290750", i, "the twelve characters differ");
  }
  std::printf("RL11 0x290750: %llu runs; %llu codes made, %llu refused\n", static_cast<unsigned long long>(n), static_cast<unsigned long long>(made), static_cast<unsigned long long>(refused));
}

}  // namespace

int main() {
  const std::uint64_t n = 20000;
  rl01(n);
  rl02(n);
  rl02_clear(2000);
  rl03(n);
  rl04(n);
  rl06(n);
  rl05_defaults(5000);
  rl05_apply(5000);
  rl11(n);
  std::printf("v0_career_rules: %llu comparisons, %llu failed; violations of the layer: %u\n", static_cast<unsigned long long>(g_checks), static_cast<unsigned long long>(g_failures), g_rt.violations.count);
  return g_failures == 0 && g_rt.violations.count == 0 ? 0 : 1;
}
