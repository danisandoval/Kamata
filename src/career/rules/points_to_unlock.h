#pragma once
// The points-to-unlock countdown (rule RL04; the game's `0x273FA8`; SAVE.md 0x083 and 0x084, the ledger calls it the chances rule). After a race the
// argument is taken off the countdown: when fewer than 2 would be left the countdown becomes 1, the done flag is set and award 0x2F is raised; otherwise the
// new count is stored and award 0x2E carries it. Does nothing once the done flag is set.
#include <cstdint>
// (The ledger calls this the chances rule; its link to the pause menu's chances-left line is [assumed]. The countdown is the record's `team_number`, the number on the player's car: the same byte 0x083.)

#include "career/record.h"

namespace kamata::career {

// The award the call raised (the game's `0x273FA8` tail-calls `0x251240` with it, which a trace logs as a call of its own): its kind and first argument; `raised` is false once the done flag was set.
struct PointsAward {
  bool raised = false;
  std::int32_t kind = 0;
  std::int32_t a = 0;
};

PointsAward take_points_to_unlock(Record& record, std::int32_t taken);

}  // namespace kamata::career
