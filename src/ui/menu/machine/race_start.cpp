#include "ui/menu/machine/race_start.h"

namespace kamata::ui::menu::runner_start {

MenuResult raceStart(MenuKit& kit, const RaceStartWords& words) {
  MenuResult result;
  result.kind = MenuResultKind::RaceStart;
  result.code = kRunnerGroup;
  result.payload[race_start::kCourse] = words.course;
  result.payload[race_start::kTimeOfDay] = words.timeOfDay;
  result.payload[race_start::kClass] = words.classWord;
  result.payload[race_start::kRound] = words.round;
  result.payload[race_start::kLaps] = words.laps;
  result.payload[race_start::kReverse] = words.reverse;
  result.payload[race_start::kCar] = static_cast<std::uint32_t>(static_cast<std::int32_t>(kit.record().selected_car));
  result.payload[race_start::kNumber] = static_cast<std::uint32_t>(static_cast<std::int32_t>(kit.record().team_number));
  result.payload[race_start::kMode] = words.mode;
  result.payload[race_start::kVariant] = words.variant;
  return result;
}

}  // namespace kamata::ui::menu::runner_start
