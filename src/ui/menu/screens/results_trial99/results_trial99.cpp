#include "ui/menu/screens/results_trial99/results_trial99.h"

#include <algorithm>
#include <array>

#include "career/rules/trial_rank.h"
#include "core/convert.h"
#include "ui/menu/kit/ext/award_scene.h"
#include "ui/menu/kit/ext/draw_primitives.h"
#include "ui/menu/kit/ext/word_cast.h"
#include "ui/menu/kit/ext/race_helpers.h"
#include "ui/menu/kit/ext/results_exit.h"
#include "ui/menu/kit/ext/resource_load.h"
#include "ui/menu/kit/ext/results_bank.h"
#include "ui/menu/kit/ext/results_history.h"
#include "ui/menu/kit/ext/results_name_entry.h"
#include "ui/menu/kit/ext/u1b_primitives.h"
#include "ui/menu/kit/text_ref.h"
#include "ui/menu/screens/results_free_run/results_free_run.h"
#include "ui/menu/kit/ext/results_pieces.h"
#include "ui/menu/screens/results_trial99/trial99_table.h"

namespace kamata::ui::menu {

namespace u1b = kit::ext::u1b;
namespace race = kit::ext::race;
namespace table = trial99_table;
namespace award = kit::ext::award;
using kit::ext::results::choiceList;
using kit::ext::results::classBox;
using kit::ext::results::confirmBox;
using kit::ext::results::resultsBackdrop;

namespace {

constexpr std::uint32_t kStateList = 0xB, kStateLoad = 0xC, kStateScene = 0xD, kStateName = 0xE, kStateTable = 0xF, kStateConfirm = 0x10, kStateLeave = 0x11;
constexpr std::uint32_t kRectResults = 0x1D6AC70;
constexpr std::uint32_t kPlaceWord = 0x1E30854, kTableFlagWord = 0x1E3086C;   // this run's place in the table (-1: none); 1 when the table follows the scene (its only choice is NEXT)
constexpr std::size_t kDoneFlagHundredLaps = 6;   // `done_flags_a[6]` (0x1E2F32E): set when a run of a hundred laps is decided
using kit::ext::results::kResultLeave;   // the results' answers (`0x212DA8`'s switch, `kit/ext/results_exit.h`)
using kit::ext::results::kResultReplay;
using kit::ext::results::kResultRetry;
using kit::ext::results::kResultStay;
constexpr std::int32_t kResultsTrack = 0x15;   // the results' music
// The scene: the award model 8 (resource entry 0x290 and its chain), the awards' environment map 0x2EC, the table of six floats at gp - 0x6FBC (the camera's distance, one degree, the rate, pi, two pi, the scale).
constexpr std::int32_t kTrophyModel = 8, kAwardModelFirst = 0x280, kAwardsMap = 0x2EC;
constexpr std::uint32_t kSceneTable = 0x3336B4;
constexpr std::uint32_t kTextRetry = 0x333F60, kTextExit = 0x32C8D6;
constexpr std::int32_t kHundredLaps = 100, kLapsOfFullTrial = 99;

using kit::ext::cast::asInt;

// 0x270C78, state 0xB: the run's summary (laps, time, average speed, best lap).
void drawRunSummary(MenuKit& kit) {
  const RaceFacts& racef = kit.state().race;
  kit.text(0x270FAC, 0x12, 0x101, 0xA4, exeText(0x333F70), kit.colour(0x270F94, 0xFB));
  const std::int32_t runs = racef.padsHeld == 0 ? asInt(racef.modeSub) - 1 : asInt(racef.altRecordCount) - 1;
  kit.text(0x27104C, 0x14, 0x15E, 0xBE, u1b::bufferText(kit.context().frame, 0x334048, {u1b::FormatArg::number(std::max(runs, 0))}), kit.colour(0x27102C, 0xFB));
  kit.text(0x271074, 0x12, 0x106, 0xE8, exeText(0x32CAF0), kit.colour(0x27105C, 0xFB));
  const std::int32_t time = asInt(racef.raceTime);
  if (time == 0) {
    kit.text(0x2710B0, 0x12, 300, 0xF7, u1b::bufferText(kit.context().frame, 0x32CB00), kit.colour(0x271098, 0xFB));
    kit.text(0x2710D8, 0x12, 0x1BB, 0xF7, exeText(0x32CB18), kit.colour(0x2710C0, 0xFB));
  } else {
    kit.text(0x271158, 0x12, 300, 0xF7, table::clockText(kit, time), kit.colour(0x271140, 0xFB));
    const float speed = core::consoleQuotient(static_cast<float>(asInt(racef.distance) / 100) * 3600.0f, static_cast<float>(time)) / kit.exeReal(0x3336B0);
    kit.text(0x2711E4, 0x12, 0x1BB, 0xF7, u1b::bufferText(kit.context().frame, 0x32CB48, {u1b::FormatArg::real(speed)}), kit.colour(0x2711CC, 0xFB));
  }
  kit.text(0x271210, 0x12, 0x106, 0x109, exeText(0x32CB58), kit.colour(0x2711F8, 0xFB));
  const std::int32_t best = race::bestLapCall(kit, 0x271218);
  timeFormat(kit, 0x271220, best);
  const std::int32_t bestSeconds = best / 1000;
  kit.text(0x271240, 0x12, 300, 0x118, u1b::bufferText(kit.context().frame, 0x32D920, {u1b::FormatArg::number(bestSeconds / 0x3C), u1b::FormatArg::number(bestSeconds % 0x3C), u1b::FormatArg::number(best % 1000)}), kit.colour(0x271228, 0xFB));
  race::send(kit, 0x27125C, race::kSendPacket0 + 4 * 3);
}

// The page's choice list (`0x26AAC0`): states 0xB and 0xF. The game's stack holds RETRY, an empty slot, another and EXIT by default; each state rewrites some of them.
void drawChoices(MenuKit& kit, std::uint32_t state) {
  const RaceFacts& racef = kit.state().race;
  std::array<std::int32_t, 4> ids = {0, 1, -1, -1};
  std::array<std::uint32_t, 4> texts = {stackSlotText(0x334040, 0), stackSlotText(0x333FC0, 10), stackSlotText(kExeTextEmpty, 20), stackSlotText(kExeTextSpace, 30)};   // NEXT, REPLAY, empty, a space
  if (state == kStateTable || state == kStateScene) {
    if (state == kStateScene || kit.word(blockIndex(kTableFlagWord)) == 1) {   // the scene's page and the table after it: NEXT only
      ids = {0, -1, -1, -1};
      texts = {stackSlotText(0x334040, 0), stackSlotText(kExeTextEmpty, 10), stackSlotText(kExeTextEmpty, 20), stackSlotText(kExeTextSpace, 30)};
    } else {
      ids = {0, -1, -1, 1};
      // RETRY and EXIT: the page builds them on its stack from immediates (`0x270C78`'s first lines); the executable holds the same words at these addresses.
      texts = {stackSlotText(kTextRetry, 0), stackSlotText(kExeTextEmpty, 10), stackSlotText(kExeTextEmpty, 20), stackSlotText(kTextExit, 30)};
    }
  } else if (racef.modeSub < kHundredLaps) {
    texts[1] = stackSlotText(kExeTextSpace, 10);
    ids[1] = -1;
  }
  choiceList(kit, ids, texts);
}

void drawBackdropAndDim(MenuKit& kit) {
  const RaceFacts& racef = kit.state().race;
  resultsBackdrop(kit, asInt(racef.course));
  if (racef.padsHeld == 1) kit.fill(0x271BA8, kRectResults, 0, 0, 0x280, 0x1C0, 0x80000000u, 0xFFFFFF, 0);
}

// The two gradient rules, the sprite and the upload under the list, the name entry and the table (the page's common part for states 0xB, 0xE and 0xF).
void drawRules(MenuKit& kit) {
  {
    const std::uint32_t a = kit.colour(0x270E88, 0xF3), b = kit.colour(0x270E94, 0xF3);
    gradientLine(kit, 0x270EB8, 200, 0x62, 600, 0x62, a, b, 0xFFFFFF);
  }
  {
    const std::uint32_t a = kit.colour(0x270EC0, 0xF3), b = kit.colour(0x270ECC, 0xF3);
    gradientLine(kit, 0x270EF0, 200, 0x88, 600, 0x88, a, b, 0xFFFFFF);
  }
  kit.sprite(0x270F18, 0x2F, 0xD0, 0x6B, 0xFFFFFF, 1, kit.colour(0x270EF8, 0xFB));
  race::sendCourseName(kit, 0x270F38);
}

// State 0xD's picture after the list (`0x270C78` case 0xD): the fade from black over the first 90 ticks of the scene's counter (`0x1E30818`), the box through a fading colour, then the trophy turning ((t + 91)
// degrees over its rate) under a camera that rises over the first 120 ticks; the counter steps here, as the game's page does.
void drawScene(MenuKit& kit) {
  std::uint32_t& timer = kit.word(word::kTimer18);
  const int t = static_cast<int>(timer);
  award::drawFade(kit, 0x2712C0, t);
  // The box's gauge from t - 210, the camera's rise 0x96, the turn t + 91 (`award::drawPageTail`).
  constexpr award::PageTailSites kSites{0x2712CC, 0x2712F0, 0x271320, 0x271328, 0x271344, 0x271350, 0x271370, 0x2713C0, 0x27148C, 0x271500};
  const award::SceneLook look{kSceneTable, kTrophyModel, 0.0f};
  award::drawPageTail(kit, look, kSites, {0xD2, 0x96, 0x5B}, t);
  timer += 1;
}

// 0x270C78: the page. The list (state 0xB), the scene (0xD), the name entry (0xE), the table of the best runs (0xF) and the confirm (0x10).
void drawPage(MenuKit& kit) {
  const RaceFacts& racef = kit.state().race;
  const std::uint32_t state = kit.word(word::kState);

  classBox(kit, 0xF, 0x270E2C);
  if (state == kStateList || state == kStateScene || state == kStateTable) drawChoices(kit, state);
  if (state == kStateList || state == kStateName || state == kStateTable) drawRules(kit);
  kit.infoLine(0x270F4C, kit.word(word::kTextId));
  kit.picture();
  if (state == kStateConfirm) {
    confirmBox(kit, 0x271B58);
    if (racef.padsHeld == 1) kit.fill(0x271BA8, kRectResults, 0, 0, 0x280, 0x1C0, 0x80000000u, 0xFFFFFF, 0);
    return;
  }
  if (state == kStateScene) {   // no backdrop: the scene's own black
    drawScene(kit);
    if (racef.padsHeld == 1) kit.fill(0x271BA8, kRectResults, 0, 0, 0x280, 0x1C0, 0x80000000u, 0xFFFFFF, 0);
    return;
  }
  if (state == kStateList) drawRunSummary(kit);
  else if (state == kStateName) table::drawNameEntry(kit, asInt(racef.modeSub) - 1, asInt(kit.word(blockIndex(kPlaceWord))));
  else if (state == kStateTable) table::drawTable(kit);
  else return;   // [other states draw nothing in the original's switch]
  drawBackdropAndDim(kit);
}

// State 0xB's decision (past the second choice, which asks for the next page): the run's place in the table, the next state and the awards and history the run pushes.
void decideRun(MenuKit& kit) {
  const RaceFacts& racef = kit.state().race;
  std::uint32_t& state = kit.word(word::kState);
  std::uint32_t& selV = kit.word(word::kSelV);
  const std::int32_t laps = asInt(racef.modeSub) - 1;
  const int place = career::trialPlaceOf(kit.record(), laps, asInt(racef.raceTime));
  kit.word(blockIndex(kPlaceWord)) = static_cast<std::uint32_t>(place);
  if (racef.modeSub == kHundredLaps) {
    kit.record().done_flags_a[kDoneFlagHundredLaps] = 1;
    state = kStateLoad;
    race::takePoints(kit, 0x271E1C, 0x14);   // the chances helper, which may raise its own award (walked by W44)
  } else {
    state = kStateName;
    if (place == career::kNoTrialPlace) {
      state = kStateTable;
      selV = 0;
    }
  }
  kit.word(word::kSubMode) = 0;
  kit.word(blockIndex(kTableFlagWord)) = 0;
  // The award for the laps run (`0x251240(0x17)` for the hundred, else `0x16` with the laps) and the history entry (`0x28B990(4, 0, place, laps)`).
  const auto award = [&](Site site, std::int32_t kind, std::int32_t value) { race::raiseAward(kit, site, kind, value, 0, 0); };
  const auto history = [&](Site site, std::int32_t detail) { race::pushHistory(kit, site, race::kHistoryKindTrial99, 0, static_cast<std::uint32_t>(place), static_cast<std::uint32_t>(detail)); };
  if (laps == kLapsOfFullTrial) {
    award(0x271E78, 0x17, 0);
    history(0x271F28, laps);
  } else if (racef.padsHeld == 0) {
    if (racef.modeSub == 0) {
      award(0x271EE0, 0x16, 0);
      history(0x271EF4, 0);
    } else {
      award(0x271EAC, 0x16, laps);
      history(0x271F28, laps);
    }
  } else if (racef.altRecordCount == 0) {
    award(0x271EE0, 0x16, 0);
    history(0x271EF4, 0);
  } else {
    award(0x271F0C, 0x16, asInt(racef.altRecordCount) - 1);
    history(0x271F28, asInt(racef.altRecordCount) - 1);
  }
}

// State 0xB: the list. The fade in, the choice of a hundred-lap run (NEXT or REPLAY), and the decision.
int stepList(MenuKit& kit) {
  const RaceFacts& racef = kit.state().race;
  std::uint32_t& counter = kit.word(word::kCounter);
  std::uint32_t& sub = kit.word(word::kSubMode);
  std::uint32_t& selH = kit.word(word::kSelH);
  std::uint32_t& selV = kit.word(word::kSelV);
  std::uint32_t& textId = kit.word(word::kTextId);
  if (sub == 0) {
    const int fade = kit.fadeInStep(0x271C6C);
    if (fade == 1) {
      sub = 1;
    } else if (fade == 2) {
      selV = 0;
      textId = 10;
      selH = 0;
    }
  }
  if (sub == 1 && racef.modeSub == kHundredLaps && kit.listNav(0x271CE0, 2, 0, 0, 0)) {
    counter = 0;
    textId = selV + 10;
  }
  if (sub == 2 || (sub == 1 && kit.listConfirm(0x271D1C, 0) != 0)) {
    if (racef.modeSub == kHundredLaps && selV == 1) {
      if (!kit.fadeOutStep(0x271D54)) {
        sub = 2;
        return kResultStay;
      }
      sub = 0;
      return kResultReplay;
    }
    decideRun(kit);
  }
  return kResultStay;
}

// State 0xC (a run of a hundred laps): the scene's loads, one step a tick over the step word gp - 0x6618, on black: the trophy (award model 8, entry 0x290, and its chain; the loader's two addresses, the relocation
// `0x2224E8` are host values and library calls), the awards' environment map 0x2EC (its registration `0x22C440` a library call; the table that follows will offer NEXT only, `0x1E3086C` 1) and the results' voice
// bank; then the scene (state 0xD) with the cue 0x2C1 and the results' music.
void stepSceneLoad(MenuKit& kit) {
  std::uint32_t& step = kit.state().outside[outside_word::kTrialSceneLoad];
  race::helper(kit, 0x271F44, 0x21E968, {0, 0, 0, 0x80});
  if (step == 0) {
    step = 1;
  } else if (step == 1) {
    if (resourceLoad(kit, 0x271FA4, kAwardModelFirst + 2 * kTrophyModel, 2, 1) == 1) step = 2;
  } else if (step == 2) {
    if (resourceLoad(kit, 0x272004, kAwardsMap, 1, 1) == 1) {
      kit.word(blockIndex(kTableFlagWord)) = 1;
      step = 3;
      kit.word(word::kTimer18) = 0;
    }
  } else if (step == 3 && kit::ext::bank::resultsBankLoad(kit) == 1) {
    step = 0;
    kit.word(word::kSubMode) = 0;
    kit.word(word::kState) = kStateScene;
    kit.word(word::kCounter) = 0;
    kit.sound(0x272084, SoundFn::SoundStart, {0x2C1, 0xFFFF, 3});
    if (kit.sound(0x27208C, SoundFn::MusicQuery, {}) != kResultsTrack) kit.sound(0x2720A0, SoundFn::MusicStart, {kResultsTrack, 0});
  }
}

// State 0xD: the trophy's page (NEXT). The decision releases the voice bank and ramps the music down, then the name entry (0xE) or, with no place in the table, the table (0xF).
void stepScene(MenuKit& kit) {
  kit.word(word::kTextId) = 0xD;
  if (kit.listConfirm(0x2720BC, 0) == 0) return;
  kit.sound(0x2720CC, SoundFn::Fn2A0898, {});
  kit::ext::bank::resultsBankRelease(kit, 0x2720D4);
  race::helper(kit, 0x2720E0, 0x299418, {2, 0x78});
  if (asInt(kit.word(blockIndex(kPlaceWord))) == career::kNoTrialPlace) {
    kit.word(word::kSelV) = 0;
    kit.word(word::kState) = kStateTable;
  } else {
    kit.word(word::kSubMode) = 0;
    kit.word(word::kState) = kStateName;
  }
}

// State 0xE: the name entry. Up and down change the letter under the cursor, left and right move it, the decision jumps to OK and then accepts: the name is trimmed and the run enters the table.
void stepNameEntry(MenuKit& kit) {
  const RaceFacts& racef = kit.state().race;
  std::uint32_t& state = kit.word(word::kState);
  std::uint32_t& sub = kit.word(word::kSubMode);
  std::uint32_t& selV = kit.word(word::kSelV);
  career::Record& record = kit.record();
  if (!kit::ext::results::stepNameEntry(kit, 0x10, {0x272120, 0x27214C, 0x2721A4, 0x2721FC})) return;
  state = kStateTable;
  sub = 0;
  selV = 0;
  const std::int32_t laps = asInt(racef.modeSub) - 1;
  const int place = career::trialPlaceOf(record, laps, asInt(racef.raceTime));
  if (place != career::kNoTrialPlace) career::insertTrialRun(record, place, laps, asInt(racef.raceTime), asInt(racef.distance));
  selV = kit.word(blockIndex(kTableFlagWord)) == 1 ? 0 : 1;
}

// State 0xF: the table of the five best runs, RETRY and EXIT (after the scene only NEXT).
int stepTable(MenuKit& kit) {
  std::uint32_t& state = kit.word(word::kState);
  std::uint32_t& counter = kit.word(word::kCounter);
  std::uint32_t& sub = kit.word(word::kSubMode);
  std::uint32_t& selV = kit.word(word::kSelV);
  std::uint32_t& textId = kit.word(word::kTextId);
  int result = kResultStay;
  textId = selV * 2 + 0x13;
  const bool afterScene = kit.word(blockIndex(kTableFlagWord)) == 1;
  if (afterScene) textId = 0x15;
  if (sub == 0 && !afterScene && kit.listNav(0x272424, 2, 0, 0, 0)) counter = 0;
  if (sub == 2 || (sub == 0 && kit.listConfirm(0x272450, 0) != 0)) {
    if (!kit.fadeOutStep(0x272460)) {
      sub = 2;
    } else {
      if (selV == 0 && !afterScene) {
        race::helper(kit, 0x272488, 0x2A13A0, {});
        result = kResultRetry;
        race::helper(kit, 0x27249C, 0x299438, {2, 1});
      } else {
        state = kStateConfirm;
      }
      sub = 0;
    }
  }
  return result;
}

// State 0x10: the YES / NO confirm and the leave.
int stepConfirm(MenuKit& kit) {
  std::uint32_t& state = kit.word(word::kState);
  std::uint32_t& counter = kit.word(word::kCounter);
  std::uint32_t& sub = kit.word(word::kSubMode);
  std::uint32_t& selV = kit.word(word::kSelV);
  std::uint32_t& textId = kit.word(word::kTextId);
  int result = kResultStay;
  if (sub == 0) {
    const int fade = kit.fadeInStep(0x2724D0);
    if (fade == 1) {
      sub = 1;
      kit.word(blockIndex(kTableFlagWord)) = 0;
    } else if (fade == 2) {
      selV = 0;
      textId = 0x18;
      counter = 0;
    }
  }
  if (sub == 1) {
    const bool moved = kit.listNav(0x272534, 2, 0, 0, 0);
    if (moved || counter == 0x78) {
      if (moved) counter = 0;
      textId = selV + 0x19;
    }
  }
  if (sub == 2 || (sub == 1 && kit.listConfirm(0x272584, 0) != 0)) {
    if (!kit.fadeOutStep(0x272594)) {
      sub = 2;
    } else {
      race::helper(kit, 0x2725A4, 0x2A13A0, {});
      race::helper(kit, 0x2725B0, 0x299438, {2, 1});
      kit.word(blockIndex(0x1E30870)) = selV == 0 ? 2 : 0;
      state = kStateLeave;
      result = kResultLeave;
      selV = 0;
      sub = 0;
    }
  }
  return result;
}

}  // namespace

MenuResult stepResultsTrial99(MenuKit& kit, std::size_t row) {
  (void)row;
  const std::uint32_t state = kit.word(word::kState);
  int result = kResultStay;
  switch (state) {
    case kStateList: result = stepList(kit); break;
    case kStateName: stepNameEntry(kit); break;
    case kStateTable: result = stepTable(kit); break;
    case kStateConfirm: result = stepConfirm(kit); break;
    case kStateLoad: stepSceneLoad(kit); break;
    case kStateScene: stepScene(kit); break;
    default:
      return MenuResult{};
  }
  drawPage(kit);
  MenuResult out;
  out.kind = result == kResultStay ? MenuResultKind::Stay : MenuResultKind::Exit;
  out.code = static_cast<std::uint32_t>(result);
  return out;
}

}  // namespace kamata::ui::menu
