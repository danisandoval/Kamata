#include "assets/record_initialiser.h"

#include <cstdio>
#include <string>

#include "assets/code_constants.h"
#include "assets/image_string.h"
#include "core/hash.h"

namespace kamata::assets {
namespace {

using core::RecordInitialiserSource;
using core::RecordInitialiserValues;

constexpr std::uint32_t kReturnJump = 0x03E00008;   // `jr $ra`

std::string hex(std::uint32_t v) {
  char buffer[16];
  std::snprintf(buffer, sizeof buffer, "0x%X", v);
  return buffer;
}

template <std::size_t N>
void readWords(ImageReader& reader, std::uint32_t address, std::array<std::uint32_t, N>& out) {
  for (std::size_t i = 0; i < N; ++i) out[i] = reader.u32(address + static_cast<std::uint32_t>(4 * i));
}

}  // namespace

core::Outcome<RecordInitialiserSource> readRecordInitialiserSource(const ExecutableImage& image, const RecordInitialiserRelease& row) {
  using Result = core::Outcome<RecordInitialiserSource>;
  const std::uint32_t bytes = row.instructions * 4;
  const std::span<const std::uint8_t> code = image.bytesAt(row.function, bytes);
  if (row.instructions < 3 || code.empty()) return Result::failure("the new-record initialiser at " + hex(row.function) + " (" + std::to_string(row.instructions) + " instructions) is not in the executable");
  const std::uint64_t hash = core::fnv1a64(code.data(), code.size());
  if (hash != row.hash)
    return Result::failure("the new-record initialiser at " + hex(row.function) + " hashes to " + core::toHex16(hash) + ", not the release row's " + core::toHex16(row.hash) + ": this is not the executable the row describes");
  ImageReader reader(image);
  if (reader.u32(row.function + 4 * (row.instructions - 3)) != kReturnJump) return Result::failure("the new-record initialiser at " + hex(row.function) + " does not return where its length says");

  RecordInitialiserSource s;
  CodeConstants c(reader);   // a value constant that is not what its row says stops the read
  RecordInitialiserValues& v = s.values;
  v.list_unlock_level = c.read(row.listUnlockLevel);
  v.team_number = c.read(row.pointsToUnlock);
  v.new_car_notice = c.read(row.newCarNotice);
  for (std::size_t i = 0; i < v.car_state.size(); ++i) v.car_state[i] = c.read(row.carState[i]);
  v.lap_rank_step = c.read(row.lapRankStep);
  v.total_rank_step = c.read(row.totalRankStep);
  v.mode1_step = c.read(row.mode1Step);
  v.mode1_lap_start = c.read(row.mode1LapStart);
  v.mode1_total_start = c.read(row.mode1TotalStart);
  for (std::size_t i = 0; i < v.aux_sector.size(); ++i) v.aux_sector[i] = c.read(row.auxSector[i]);
  v.trial_start = c.read(row.trialStart);
  v.trial_step = c.read(row.trialStep);
  v.trial_ext_start = c.read(row.trialExtStart);
  v.trial_ext_step = c.read(row.trialExtStep);
  v.trial_ext_multiplier = c.read(row.trialExtMultiplier);
  v.mode5_best_lap = c.read(row.mode5BestLap);
  v.mode5_best_total = c.read(row.mode5BestTotal);
  if (!c.error().empty()) return Result::failure("the new-record initialiser's constants: " + c.error());

  for (std::size_t i = 0; i < s.names.size(); ++i) s.names[i] = reader.u8(row.names + static_cast<std::uint32_t>(i));
  for (std::size_t i = 0; i < s.colour_presets.size(); ++i) s.colour_presets[i] = reader.u8(row.colourPresets + static_cast<std::uint32_t>(i));
  readWords(reader, row.gpRoundA, s.gp_round_a);
  readWords(reader, row.gpRoundB, s.gp_round_b);
  readWords(reader, row.gpCourseA, s.gp_course_a);
  readWords(reader, row.gpCourseB, s.gp_course_b);
  readWords(reader, row.mode1A, s.mode1_a);
  readWords(reader, row.mode1B, s.mode1_b);
  for (std::size_t d = 0; d < core::kInitialiserDifficulties; ++d) {
    readWords(reader, row.taLap[d], s.ta_lap[d]);
    readWords(reader, row.taTotal[d], s.ta_total[d]);
    readWords(reader, row.taSectors[d], s.ta_sectors[d]);
  }
  if (!reader.status().ok()) return Result::failure("the new-record initialiser's tables: " + reader.status().error);

  const auto empty = readImageString(reader, row.emptyText, 64);
  if (!empty.ok()) return Result::failure(empty.error);
  s.empty_text = empty.value;
  for (std::size_t i = 0; i < s.class_tags.size(); ++i) {
    const auto tag = readImageString(reader, row.classTags[i], 64);
    if (!tag.ok()) return Result::failure(tag.error);
    s.class_tags[i] = tag.value;
  }
  return Result::success(std::move(s));
}

}  // namespace kamata::assets
