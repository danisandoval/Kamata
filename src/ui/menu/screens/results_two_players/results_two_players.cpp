#include "ui/menu/screens/results_two_players/results_two_players.h"

#include <array>

#include "ui/menu/kit/ext/draw_primitives.h"
#include "ui/menu/kit/ext/race_helpers.h"
#include "ui/menu/kit/ext/results_exit.h"
#include "ui/menu/kit/ext/u1b_primitives.h"
#include "ui/menu/kit/text_ref.h"
#include "ui/menu/kit/ext/results_pieces.h"

namespace kamata::ui::menu {

namespace u1b = kit::ext::u1b;
namespace race = kit::ext::race;
using kit::ext::results::choiceList;
using kit::ext::results::classBox;
using kit::ext::results::resultsBackdrop;

namespace {

constexpr std::uint32_t kStateFade = 0xB, kStateChoice = 0xC, kStateLeave = 0xE;
constexpr std::uint32_t kRectResults = 0x1D6AC70, kLabels = 0x32CCC8, kLabelStride = 10;
using kit::ext::results::kResultLeave;   // the results' answers (`0x212DA8`'s switch, `kit/ext/results_exit.h`)
using kit::ext::results::kResultReplay;
using kit::ext::results::kResultRetry;

// `(&0x1DC09FC)[player]`: the laps plus one of the player the page speaks of.
std::int32_t playerModeSub(const RaceFacts& race) { return static_cast<std::int32_t>(race.player == 0 ? race.modeSub : race.modeSub2); }

// 0x273840: the page: the class line, the list RETRY, SV MENU, REPLAY and EXIT, the winner's plate or the "no one finished" lines, the backdrop.
void drawPage(MenuKit& kit) {
  const RaceFacts& racef = kit.state().race;
  const bool unfinished = playerModeSub(racef) - 1 < static_cast<std::int32_t>(racef.lapCount);
  std::array<std::int32_t, 4> ids = {0, 1, 2, 3};
  // RETRY, SV MENU, REPLAY, EXIT: the page copies the four labels from the executable (0x32CCC8, ten bytes apart) onto its stack.
  std::array<std::uint32_t, 4> texts = {stackCopyOfExeText(kLabels), stackCopyOfExeText(kLabels + kLabelStride), stackCopyOfExeText(kLabels + 2 * kLabelStride), stackCopyOfExeText(kLabels + 3 * kLabelStride)};
  if (unfinished) {   // nobody finished: REPLAY is not offered, its slot is a space; the slots are named by their stack offset (the list is one frame)
    texts = {stackSlotText(kLabels, 0), stackSlotText(kLabels + kLabelStride, kLabelStride), stackSlotText(kExeTextSpace, 2 * kLabelStride), stackSlotText(kLabels + 3 * kLabelStride, 3 * kLabelStride)};
    ids[2] = -1;
    ids[3] = 2;
  }
  kit.infoLine(0x273958, kit.word(word::kTextId));
  kit.picture();
  classBox(kit, 0x11, 0x273970);
  choiceList(kit, ids, texts);
  {
    const std::uint32_t a = kit.colour(0x273984, 0xF3), b = kit.colour(0x273990, 0xF3);
    gradientLine(kit, 0x2739B4, 200, 0x62, 600, 0x62, a, b, 0xFFFFFF);
  }
  {
    const std::uint32_t a = kit.colour(0x2739BC, 0xF3), b = kit.colour(0x2739C8, 0xF3);
    gradientLine(kit, 0x2739EC, 200, 0x88, 600, 0x88, a, b, 0xFFFFFF);
  }
  kit.sprite(0x273A14, 0x2F, 0xD0, 0x6B, 0xFFFFFF, 1, kit.colour(0x2739F4, 0xFB));
  race::sendCourseName(kit, 0x273A34);
  if (racef.direction == 1) {
    kit.text(0x273A70, 0x11, 0x223, 0x8B, exeText(0x333FD0), kit.colour(0x273A58, 0xFA));
    race::send(kit, 0x273A88, race::kSendPacket0 + 4 * 3);
  }
  if (racef.lapCount == static_cast<std::uint32_t>(playerModeSub(racef) - 1)) {   // the winner
    race::helper(kit, 0x273AD8, 0x252CC0, {0x10C, 0xFA, 0xBE, 0, 0, kit.colour(0x273ABC, 0xFB)});
    race::send(kit, 0x273AEC, race::kSendPacket0);
    const std::uint32_t winner = u1b::bufferText(kit.context().frame, 0x32CCF0, {u1b::FormatArg::number(static_cast<std::int32_t>(racef.player) + 1)});
    const int width = kit.textWidth(0x273B20, 0x14, winner);
    kit.text(0x273B54, 0x14, 400 - width / 2, 0xE2, winner, kit.colour(0x273B3C, 0xFB));
  } else {
    // The colours are fetched in the game's order (the arguments of one call have no order in C++: each in a local).
    const std::uint32_t headColour = kit.colour(0x273B6C, 0xFA), headShadow = kit.colour(0x273B78, 0xF6);
    kit.textShadow(0x273B94, 0xE, 0x130, 0xBB, exeText(0x32CD00), headColour, headShadow);
    race::send(kit, 0x273BA8, race::kSendPacket0 + 4);
    const std::uint32_t lineColour = kit.colour(0x273BC0, 0xFB), lineShadow = kit.colour(0x273BCC, 0xF6);
    kit.textShadow(0x273BE8, 0x14, 0xFF, 0xD7, exeText(0x32CD10), lineColour, lineShadow);
  }
  race::send(kit, 0x273BFC, race::kSendPacket0 + 4 * 3);
  resultsBackdrop(kit, static_cast<std::int32_t>(racef.course));
  if (racef.padsHeld == 1) kit.fill(0x273C6C, kRectResults, 0, 0, 0x280, 0x1C0, 0x80000000u, 0xFFFFFF, 0);
}

}  // namespace

MenuResult stepResultsTwoPlayers(MenuKit& kit, std::size_t row) {
  (void)row;
  const RaceFacts& racef = kit.state().race;
  std::uint32_t& state = kit.word(word::kState);
  std::uint32_t& counter = kit.word(word::kCounter);
  std::uint32_t& sub = kit.word(word::kSubMode);
  std::uint32_t& selH = kit.word(word::kSelH);
  std::uint32_t& selV = kit.word(word::kSelV);
  std::uint32_t& textId = kit.word(word::kTextId);
  int result = 1;

  if (state == kStateFade) {
    if (kit.fadeOutStep(0x273CE8)) {
      state += 1;
      counter = 0;
      sub = 0;
    }
    return MenuResult{};
  }
  if (state != kStateChoice) return MenuResult{};

  const bool finishedByAll = static_cast<std::int32_t>(racef.lapCount) == playerModeSub(racef) - 1;
  const bool unfinished = playerModeSub(racef) - 1 < static_cast<std::int32_t>(racef.lapCount);
  if (sub == 0) {
    const int fade = kit.fadeInStep(0x273D1C);
    if (fade == 1) {
      sub = 1;
    } else if (fade == 2) {
      selH = 0;
      selV = 0;
      textId = 0x27;
      if (finishedByAll) textId = racef.player + 0x25;
    }
  }
  if (sub == 1) {
    if (counter == 0x96) {
      textId = selV + 0x28;
      if (unfinished && selV == 2) textId = 0x2B;
    }
    if (unfinished) {
      if (kit.listNav(0x273E28, 3, 0, 0, 0)) {
        textId = selV + 0x28;
        if (selV == 2) textId = 0x2B;
        counter = 0;
      }
    } else if (kit.listNav(0x273E68, 4, 0, 0, 0)) {
      counter = 0;
      textId = selV + 0x28;
    }
  }
  if (sub == 2 || (sub == 1 && kit.listConfirm(0x273EA4, 0) != 0)) {
    if (!kit.fadeOutStep(0x273EB4)) {
      sub = 2;
    } else if (selV == 1) {
      kit.word(blockIndex(0x1E30870)) = selV;
      state = kStateLeave;
      result = kResultLeave;
      sub = 0;
    } else if (selV == 0) {
      result = kResultRetry;
      state = kStateFade;
      sub = 0;
    } else if (selV == 2 && finishedByAll) {
      result = kResultReplay;
      state = kStateFade;
      sub = 0;
    } else if (selV == 2 || selV == 3) {
      kit.word(blockIndex(0x1E30870)) = 0;
      state = kStateLeave;
      result = kResultLeave;
      selV = 0;
      sub = 0;
    } else {
      sub = 0;
    }
  }
  drawPage(kit);
  MenuResult out;
  out.kind = result == 1 ? MenuResultKind::Stay : MenuResultKind::Exit;
  out.code = static_cast<std::uint32_t>(result);
  return out;
}

}  // namespace kamata::ui::menu
