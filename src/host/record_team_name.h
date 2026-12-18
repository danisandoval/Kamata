#pragma once
// The career's team name as the race's lap and gain signs draw it (issue #29): the record's `name_long`, the buffer at 0x1E2D160 the game's signs read, up to its terminator.
#include <cstdint>
#include <string>

#include "career/record.h"

namespace kamata::host {

// Empty for a slot with no name (its first byte 0): the race then shows the executable's default (`hudTeamName`).
inline std::string teamNameOf(const career::Record& record) {
  std::string name;
  for (const std::uint8_t c : record.name_long) {
    if (c == 0) break;
    name.push_back(static_cast<char>(c));
  }
  return name;
}

}  // namespace kamata::host
