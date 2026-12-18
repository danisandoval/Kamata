// The car page `0x2B4458` (VS05, VS09; docs/behaviour/menus/vs_state_05.md): its steps; the drawing is vs_player_car_draw.cpp.
#include <array>

#include "core/contract.h"
#include "ui/menu/kit/ext/car_scene_load.h"
#include "ui/menu/kit/ext/resource_load.h"
#include "ui/menu/kit/ext/vs_player.h"
#include "ui/menu/kit/ext/vs_player_area.h"
#include "ui/menu/kit/ext/vs_player_car_parts.h"

namespace kamata::ui::menu::kit::ext::vs {

namespace {

using namespace car_page;

// ---- Sites (the jal's address plus 8, from the disassembly of 0x2B4458) -------------------------------------------------------------------------------------------------------------------------------------------
constexpr Site kLayout = 0x2B460C, kSceneEntry = 0x2B4640, kCarNav = 0x2B46D8, kCardBusyQuery = 0x2B4764, kVariantNav = 0x2B47B4, kConfirm = 0x2B4834, kCancelPad0 = 0x2B4890, kCancelPad = 0x2B48A0;

// ---- The game's numbers -----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
// The backdrop's id by car (`0x251230`'s argument once the page is in): immediates 0x2B4458 builds on its stack.
constexpr std::array<std::uint8_t, kCarRows> kBackdropByCar = {0x01, 0x02, 0x00, 0x03, 0x04, 0x00, 0x05, 0x06, 0x00, 0x07, 0x08, 0x00, 0x09, 0x0A,
                                                               0x00, 0x0B, 0x0C, 0x00, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15};
constexpr int kBackdropLoading = 0x42, kStripCar = 10, kStripSpecial = 1;
constexpr int kCounterIn = 0x5A, kCounterEnter = 0x23, kCardBusyTicks = 0x78, kVariants = 3;

// Step 0: the page's set-up from the player's area (the record's points byte shows the player's number while the page runs).
void setUp(MenuKit& kit, Pool& pool, std::uint32_t player) {
  playerWord(pool, player_word::kLoadWait) = 0;
  std::int32_t chosen = checkedCar(pool, player);
  if (!ownsCar(pool, player, chosen)) chosen = nextCar(pool, player, chosen);
  playerWord(pool, player_word::kCar) = static_cast<std::uint32_t>(chosen);
  playerWord(pool, player_word::kPaintRow) = static_cast<std::uint32_t>(static_cast<std::int32_t>(areaByte(pool, player, player_byte::kPaint)));
  playerWord(pool, player_word::kPaintColumn) = static_cast<std::uint32_t>(static_cast<std::int32_t>(areaByte(pool, player, player_byte::kEmblem)));
  playerWord(pool, player_word::kColourGroup) = static_cast<std::uint32_t>(static_cast<std::int32_t>(areaByte(pool, player, player_byte::kColourGroup)));
  career::Record& record = kit.record();
  playerWord(pool, player_word::kSavedPoints) = static_cast<std::uint32_t>(static_cast<std::int32_t>(record.team_number));
  record.team_number = static_cast<std::int8_t>(areaByte(pool, player, player_byte::kNumber));
  // 0x266650, 0x22CB28 and 0x22C298: the library's car slots and light set reset (not logged).
  playerWord(pool, player_word::kModelLoad) = kWaitCard;
  kit.layoutBlock(kLayout, kit.state().outside[outside_word::kLayoutCarSelect]);
  setBlockByte(pool, kStripSet, 0);
  setCounter(pool, 0);
  if (player == 0) setWord(pool, kLoaderAddressWords[0], pointer_word::kLoaderHandle);   // the loader's heap mark 0x335004 kept (the heap is not modelled: the handle stands for it)
  setBlockByte(pool, kStep, 1);
}

// Step 1: player 0 loads the scene's entry (player 1's page finds it in).
void loadScene(MenuKit& kit, Pool& pool, std::uint32_t player) {
  if (player == 0) {
    const int answer = resourceLoad(kit, kSceneEntry, kCarSceneEntry, 1, 2);
    markHeap(pool);   // the load takes its room from the heap
    if (answer != 1) return;
    // 0x22C430: the entry's texture sent (not logged).
    setBlockByte(pool, kStep, 2);
    setWord(pool, kLoaderAddressWords[1], pointer_word::kLoaderHandle);   // the heap mark after the entry's load (the handle stands for it)
    setCounter(pool, 0);
    return;
  }
  setCounter(pool, 0);
  setBlockByte(pool, kStep, 2);
}

// A move of the carousel: the car's new model is loaded once the card's driver is not busy.
void moveCar(MenuKit& kit, Pool& pool, std::uint32_t player) {
  const std::uint32_t at = kit.word(word::kSelH);
  if (at == 0) {
    playerWord(pool, player_word::kCar) = static_cast<std::uint32_t>(previousCar(pool, player, carouselCar(pool)));
    lightArrow(pool, true);
    playerWord(pool, player_word::kPulse) = 0;
  } else if (at == 2) {
    playerWord(pool, player_word::kCar) = static_cast<std::uint32_t>(nextCar(pool, player, carouselCar(pool)));
    lightArrow(pool, false);
    playerWord(pool, player_word::kPulse) = 0;
  }
  // 0x22CB28 and 0x22C298: the shown car's slot released (not logged).
  playerWord(pool, player_word::kModelLoad) = kWaitCard;
  markHeap(pool);   // 0x2B4750: the heap mark back to 0x1E49824's
}

// The colour set's move (Up and Down, the class cars only). True when it moved.
bool moveColourGroup(MenuKit& kit, Pool& pool, std::uint32_t player) {
  std::uint32_t& selection = kit.word(word::kSelV);
  selection = 1;
  if (!kit.listNav(kVariantNav, kVariants, 0, static_cast<int>(player), 0)) return false;
  playerWord(pool, player_word::kPulse) = 0;
  std::int32_t group = signedWord(pool, player_word::kColourGroup);
  if (selection == 0) {
    group = group - 1 < 0 ? kVariants - 1 : group - 1;
    setBlockByte(pool, kArrowTimerUp, 1);
    setBlockByte(pool, kArrowTimerDown, 0);
  } else if (selection == 2) {
    setBlockByte(pool, kArrowTimerDown, 1);
    group = group + 1 >= kVariants ? 0 : group + 1;
    setBlockByte(pool, kArrowTimerUp, 0);
  }
  playerWord(pool, player_word::kColourGroup) = static_cast<std::uint32_t>(group);
  return true;
}

// Leaving the page: the record's points byte back; the decision keeps the car and its colour set in the area.
Handler leave(MenuKit& kit, Pool& pool, std::uint32_t player, bool decided) {
  // 0x22CB28 and 0x22C298: the car's slot released (not logged).
  if (decided) {
    setAreaByte(pool, player, player_byte::kCar, carouselCar(pool));
    setAreaByte(pool, player, player_byte::kColourGroup, signedWord(pool, player_word::kColourGroup));
  }
  markHeap(pool);   // 0x2B486C (decided): the heap mark back to 0x1E49824's; 0x2B48C8 (cancelled): to 0x1E49820's
  kit.record().team_number = static_cast<std::int8_t>(signedWord(pool, player_word::kSavedPoints));
  return decided ? nextState(pool, player, vs_state::kEngine1, vs_state::kEngine2) : nextState(pool, player, vs_state::kProfile1, vs_state::kProfile2);
}

// Step 3: the carousel, the model's load once the card's driver is not busy (`0x297FE0`, `LoaderFn::CardBusy`, 1 busy) or after 0x78 ticks of waiting, the colour set, the decision or the cancel.
std::optional<Handler> choose(MenuKit& kit, Pool& pool, std::uint32_t player) {
  const int pad = static_cast<int>(player);
  kit.word(word::kSelH) = 1;
  if (kit.listNav(kCarNav, 3, 1, pad, 0)) {
    moveCar(kit, pool, player);
    return std::nullopt;
  }
  std::uint32_t& load = playerWord(pool, player_word::kModelLoad);
  if (load == kWaitCard) {
    std::uint32_t& waited = playerWord(pool, player_word::kLoadWait);
    if (kit.loader(kCardBusyQuery, LoaderFn::CardBusy, {}) != 1 || static_cast<std::int32_t>(++waited) > kCardBusyTicks) {
      load = kLoading;
      waited = 0;
    }
  }
  if (classCar(carouselCar(pool)) && moveColourGroup(kit, pool, player)) return std::nullopt;
  if (kit.listConfirm(kConfirm, pad) != 0) return leave(kit, pool, player, true);
  if (kit.listCancel(kCancelPad0, 0) == 0 && kit.listCancel(kCancelPad, pad) == 0) return std::nullopt;
  return leave(kit, pool, player, false);
}

// The backdrop and the strip: the loading picture until the page is in, then the car's.
void setBackdrop(Pool& pool) {
  if (counter(pool) <= kCounterIn) {
    setBlockByte(pool, kStripSet, 0);
    setBlockByte(pool, kBackdrop, kBackdropLoading);
    return;
  }
  const std::int32_t at = carouselCar(pool);
  setBlockByte(pool, kBackdrop, kBackdropByCar[static_cast<std::size_t>(at)]);
  setBlockByte(pool, kStripSet, classCar(at) ? kStripCar : kStripSpecial);
}

// A car the carousel stops on: owned, and not the third car of a class (the oval engine, which the engine page offers).
bool carouselStop(const Pool& pool, std::uint32_t player, std::int32_t row) { return ownsCar(pool, player, row) && (!classCar(row) || row % 3 != 2); }

[[noreturn]] void noCarouselStop() {
  // The game's search (`0x2B4370`, `0x2B43E0`) has no exit: it loops for ever. The profile page offers OK when the profile owns any car, the classes' third cars counted (`countCars`), so a profile that owns
  // only third cars reaches it and hangs the original. Not a state the game leaves: a contract violation here.
  core::contractViolation("the VS car page's profile owns no car the carousel stops on (the original hangs in 0x2B4370)");
}

}  // namespace

namespace car_page {

std::int32_t nextCar(const Pool& pool, std::uint32_t player, std::int32_t car) {
  for (std::uint32_t tries = 0; tries < kCarRows; ++tries) {
    car = car + 1 > static_cast<std::int32_t>(kCarRows) - 1 ? 0 : car + 1;
    if (carouselStop(pool, player, car)) return car;
  }
  noCarouselStop();
}

std::int32_t previousCar(const Pool& pool, std::uint32_t player, std::int32_t car) {
  for (std::uint32_t tries = 0; tries < kCarRows; ++tries) {
    car = car - 1 < 0 ? static_cast<std::int32_t>(kCarRows) - 1 : car - 1;
    if (carouselStop(pool, player, car)) return car;
  }
  noCarouselStop();
}

}  // namespace car_page

Handler carPage(MenuKit& kit, Pool& pool, std::uint32_t player) {
  setBackdrop(pool);
  playerWord(pool, player_word::kPulse) += 1;
  switch (signedByteAt(pool, kStep)) {
    case 0: setUp(kit, pool, player); break;
    case 1: loadScene(kit, pool, player); break;
    case 2:
      if (counter(pool) > kCounterEnter) {
        setBlockByte(pool, kStep, 3);
        markHeap(pool);   // 0x2B46B0: the heap mark back to 0x1E49824's
      }
      break;
    case 3:
      if (const std::optional<Handler> left = choose(kit, pool, player)) return *left;
      break;
    default: break;
  }
  drawPage(kit, pool, player);
  return kStay;
}

}  // namespace kamata::ui::menu::kit::ext::vs
