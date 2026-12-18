#include "career/rules/points_to_unlock.h"

#include "career/rules/awards.h"

namespace kamata::career {

PointsAward take_points_to_unlock(Record& r, std::int32_t taken) {
  if (r.points_unlock_done != 0) return {};
  // 32-bit wrapping subtraction, as the game's: the countdown is a signed byte, `taken` any int.
  const std::int32_t left = static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::int32_t>(r.team_number)) - static_cast<std::uint32_t>(taken));
  if (left < 2) {
    r.team_number = 1;
    r.points_unlock_done = 1;
    raise_award(r, kAwardPointsSpent, 0, 0, 0);
    return {true, kAwardPointsSpent, 0};
  }
  r.team_number = static_cast<std::int8_t>(left);
  // The award carries the new count as the game's shift-and-sign-extend of its low byte makes it.
  const std::int32_t count = static_cast<std::int8_t>(left);
  raise_award(r, kAwardPointsLeft, count, 0, 0);
  return {true, kAwardPointsLeft, count};
}

}  // namespace kamata::career
