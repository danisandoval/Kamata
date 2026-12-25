#include "ui/menu/screens/results_time_attack/results_time_attack_page.h"

#include <algorithm>
#include <array>

#include "career/record.h"
#include "career/rules/course_kind.h"
#include "career/rules/time_attack_rank.h"
#include "core/convert.h"
#include "ui/menu/kit/ext/draw_primitives.h"
#include "ui/menu/kit/ext/entry_text.h"
#include "ui/menu/kit/ext/race_helpers.h"
#include "ui/menu/kit/ext/results_history.h"
#include "ui/menu/kit/ext/runner_support.h"
#include "ui/menu/kit/ext/u1b_primitives.h"
#include "ui/menu/kit/text_ref.h"
#include "ui/menu/screens/results_free_run/results_free_run.h"
#include "ui/menu/kit/ext/results_pieces.h"
#include "ui/menu/kit/ext/word_cast.h"

namespace kamata::ui::menu::time_attack_results {

namespace u1b = kit::ext::u1b;
namespace race = kit::ext::race;
namespace entry = kit::ext::entry;
using kit::ext::cast::asInt;
using kit::ext::results::choiceList;
using kit::ext::results::classBox;
using kit::ext::results::confirmBox;
using kit::ext::results::resultsBackdrop;

namespace {

// ---- The game's numbers ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
constexpr std::uint32_t kHandlerMenus = 0x50001;   // the flow's handler word while the page is drawn over the menus
constexpr std::uint32_t kRectResults = 0x1D6AC70;
constexpr std::uint32_t kCourseLengths = 0x30527E;   // a halfword per course, 0x24 bytes apart
constexpr std::uint32_t kTextTotalLabel = 0x333FD8, kTextDash = 0x32C960, kTextDashSpeed = 0x32C970, kFormatLapRow = 0x32C980, kFormatSpeed = 0x32C950, kFormatTime = 0x32D920;
constexpr std::uint32_t kTextSectionTitle = 0x32C990, kTextSectionRun = 0x333FE0, kTextSectionBest = 0x32C9A8, kFormatSectionFirst = 0x32C9B8, kFormatSectionNext = 0x32C9C8, kTextBestLap = 0x333FE8;
constexpr std::uint32_t kTextCongratulations = 0x32C9F0, kTextNewRecord = 0x32C9D8, kTextBestLapLabel = 0x333FF0, kTextTotalTime = 0x32CA08, kTextEnterName = 0x32CA18, kTextOk = 0x333FB8, kFormatName = 0x334018;
constexpr std::uint32_t kFormatFirst = 0x334010, kFormatSecond = 0x334008, kFormatThird = 0x333FF8, kFormatOther = 0x334000, kFormatPlace = 0x334020;
constexpr std::uint32_t kTextTotalTable = 0x32CA28, kTextLapTable = 0x32CA40, kTextTableFoot = 0x334028;
constexpr std::uint32_t kMarkModelWord = 0x1E30880, kHelperLetter = 0x258CD8, kHelperLine = 0x25B960, kHelperLayer = 0x2583A0;
constexpr int kNameLength = 8;

// The two lists' labels are a copy of the executable's table (0x32C900 on, ten bytes a label): RESULT, SECTION, REPLAY, NEXT, then RETRY, TA MENU, an empty slot and EXIT.
constexpr std::array<std::uint32_t, 4> kListLabels = {0x32C900, 0x32C90A, 0x32C914, 0x32C91E};
constexpr std::array<std::uint32_t, 4> kChoiceLabels = {0x32C928, 0x32C932, 0x32C93C, 0x32C946};

// A line of the page: the colour call, then the text call (the game's order).
void line(MenuKit& kit, Site colourSite, int colourId, Site textSite, int font, int x, int y, std::uint32_t text) {
  kit.text(textSite, font, x, y, text, kit.colour(colourSite, colourId));
}

// A time as the page shows it: `0x276920(ms)` writes it into the shared buffer, the text is that buffer's.
std::uint32_t timeText(MenuKit& kit, Site site, std::int32_t milliseconds) {
  timeFormat(kit, site, milliseconds);
  const std::int32_t seconds = milliseconds / 1000;
  return u1b::bufferText(kit.context().frame, kFormatTime, {u1b::FormatArg::number(seconds / 0x3C), u1b::FormatArg::number(seconds % 0x3C), u1b::FormatArg::number(milliseconds % 1000)});
}

// The speed's text: the course's length scaled, over the time, in miles an hour (a zero time gives the largest float).
std::uint32_t speedText(MenuKit& kit, float scaledLength, std::int32_t milliseconds) {
  const float speed = core::consoleQuotient(scaledLength, static_cast<float>(milliseconds)) / 5280.0f;
  return u1b::bufferText(kit.context().frame, kFormatSpeed, {u1b::FormatArg::real(speed)});
}

std::uint32_t placeText(MenuKit& kit, std::int32_t place) {
  const std::uint32_t format = place == 0 ? kFormatFirst : place == 1 ? kFormatSecond : place == 2 ? kFormatThird : kFormatOther;
  return u1b::bufferText(kit.context().frame, format, {u1b::FormatArg::number(place + 1)});
}

// The lists of the states 0xB (RESULT, SECTION, REPLAY, NEXT; REPLAY is blank and NEXT moves up for a race that was not finished) and 0xD (RETRY, TA MENU, EXIT).
void drawLists(MenuKit& kit, std::uint32_t state, const Run& run) {
  if (state == kStateChoice) {
    choiceList(kit, {0, 1, -1, 2}, {stackSlotText(kChoiceLabels[0], 0), stackSlotText(kChoiceLabels[1], 10), stackSlotText(kChoiceLabels[2], 20), stackSlotText(kChoiceLabels[3], 30)});
    return;
  }
  std::array<std::int32_t, 4> ids = {0, 1, 2, 3};
  std::array<std::uint32_t, 4> texts = {stackSlotText(kListLabels[0], 0), stackSlotText(kListLabels[1], 10), stackSlotText(kListLabels[2], 20), stackSlotText(kListLabels[3], 30)};
  if (!run.finished) {
    texts[2] = stackSlotText(kExeTextSpace, 20);
    ids = {0, 1, -1, 2};
  }
  choiceList(kit, ids, texts);
}

// The two rules, the sprite and the upload at the top (the page's common part).
void drawRules(MenuKit& kit) {
  {
    const std::uint32_t a = kit.colour(0x26E2F0, 0xF3), b = kit.colour(0x26E300, 0xF3);
    gradientLine(kit, 0x26E328, 200, 0x62, 600, 0x62, a, b, 0xFFFFFF);
  }
  {
    const std::uint32_t a = kit.colour(0x26E338, 0xF3), b = kit.colour(0x26E344, 0xF3);
    gradientLine(kit, 0x26E368, 200, 0x88, 600, 0x88, a, b, 0xFFFFFF);
  }
  kit.sprite(0x26E390, 0x2F, 0xD0, 0x6B, 0xFFFFFF, 1, kit.colour(0x26E370, 0xFB));
  race::sendCourseName(kit, 0x26E3A8);
  if (kit.state().race.direction == 1) line(kit, 0x26E3C8, 0xFA, 0x26E3E0, 0x11, 0x223, 0x8B, exeText(0x333FD0));   // the reverse course's mark
  line(kit, 0x26E3F4, 0xFB, 0x26E410, 0x11, 0xDD, 0x98, exeText(0x333F70));
  race::send(kit, 0x26E428, race::kSendPacket0 + 4 * 3);
}

// State 0xB, the first page: the total and its speed, then the three laps.
void drawRunPage(MenuKit& kit, const Run& run) {
  const RaceFacts& racef = kit.state().race;
  const std::int32_t length = static_cast<std::int16_t>(kit.exeHalf(kCourseLengths + racef.course * 0x24));
  const std::int32_t time = asInt(racef.raceTime);
  line(kit, 0x26E45C, 0xFB, 0x26E474, 0x12, 0xF0, 0xEC, exeText(kTextTotalLabel));
  if (run.finished) {
    line(kit, 0x26E49C, 0xFB, 0x26E4B4, 0x12, 0x145, 0xEC, timeText(kit, 0x26E48C, time));
    line(kit, 0x26E538, 0xFB, 0x26E550, 0x12, 0x1AC, 0xEC, speedText(kit, static_cast<float>(length) * 3.0f * kit.exeReal(0x333690), time));
  } else {
    line(kit, 0x26E564, 0xFB, 0x26E57C, 0x12, 0x145, 0xEC, exeText(kTextDash));
    line(kit, 0x26E58C, 0xFB, 0x26E5A4, 0x12, 0x1AC, 0xEC, exeText(kTextDashSpeed));
  }
  for (int i = 0; i < 3; ++i) {
    const int y = i * 0xF + 0xB0;
    line(kit, 0x26E5F8, 0xFB, 0x26E610, 0x12, 0xF6, y, u1b::bufferText(kit.context().frame, kFormatLapRow, {u1b::FormatArg::number(i + 1)}));
    if ((racef.padsHeld == 0 && run.finished) || i < asInt(racef.lapRecordCount) - 1) {
      const std::int32_t lap = asInt(racef.lapTimes[static_cast<std::size_t>(i)]);
      line(kit, 0x26E668, 0xFB, 0x26E680, 0x12, 0x145, y, timeText(kit, 0x26E658, lap));
      line(kit, 0x26E700, 0xFB, 0x26E718, 0x12, 0x1AC, y, speedText(kit, static_cast<float>(length) * kit.exeReal(0x333694), lap));
    } else {
      line(kit, 0x26E728, 0xFB, 0x26E744, 0x12, 0x145, y, exeText(kTextDash));
      line(kit, 0x26E74C, 0xFB, 0x26E764, 0x12, 0x1AC, y, exeText(kTextDashSpeed));
    }
  }
}

// State 0xB, the sector page (the cursor on SECTION): the record's sector times beside the shown ones, and the best lap.
void drawSectorPage(MenuKit& kit, const Run& run) {
  const RaceFacts& racef = kit.state().race;
  const career::TimeAttackClass& block = kit.record().time_attack[static_cast<std::size_t>(run.timeClass)];
  line(kit, 0x26E794, 0xF8, 0x26E7B0, 0x13, 0xD8, 0xA6, exeText(kTextSectionTitle));
  line(kit, 0x26E7C0, 0xFB, 0x26E7D8, 0x12, 0x14A, 0xBC, exeText(kTextSectionRun));
  line(kit, 0x26E7E8, 0xFC, 0x26E800, 0x12, 0x1C2, 0xBC, exeText(kTextSectionBest));
  for (int i = 0; i < 3; ++i) {
    const std::size_t at = static_cast<std::size_t>(i);
    const int y = i * 0xF + 0xCC;
    const std::uint32_t label = i == 0 ? u1b::bufferText(kit.context().frame, kFormatSectionFirst) : u1b::bufferText(kit.context().frame, kFormatSectionNext, {u1b::FormatArg::number(i + 1)});
    line(kit, 0x26E870, 0xFB, 0x26E88C, 0x12, 0xE2, y, label);
    line(kit, 0x26E8BC, 0xFB, 0x26E8D4, 0x12, 0x14A, y, timeText(kit, 0x26E8B4, asInt(block.lap_sectors[run.kind][at])));
    if (run.finished) line(kit, 0x26E8FC, 0xFC, 0x26E914, 0x12, 0x1DC, y, timeText(kit, 0x26E8F4, asInt(racef.sectorsShown[at])));
    else line(kit, 0x26E924, 0xFC, 0x26E93C, 0x12, 0x1DC, y, exeText(kTextDash));
  }
  line(kit, 0x26E954, 0xFB, 0x26E978, 0x12, 0xE9, 0x10A, exeText(kTextBestLap));
  line(kit, 0x26E9B4, 0xFB, 0x26E9CC, 0x12, 0x14A, 0x10A, timeText(kit, 0x26E9AC, asInt(block.best_lap[run.kind][0].value)));
  if (run.finished) line(kit, 0x26E9FC, 0xFC, 0x26EA14, 0x12, 0x1DC, 0x10A, timeText(kit, 0x26E9F4, race::bestLapCall(kit, 0x26E9EC)));
  else line(kit, 0x26EA28, 0xFC, 0x26EA40, 0x12, 0x1DC, 0x10A, exeText(kTextDash));
}

// State 0xC: the name entry's page: what the run did to the two tables, the typed name, the cursor and the letters.
void drawNameEntry(MenuKit& kit) {
  const RaceFacts& racef = kit.state().race;
  const career::Record& record = kit.record();
  view::MenuCallFrame& frame = kit.context().frame;
  const std::int32_t cursor = asInt(kit.word(word::kSelH));
  if (kit.state().outside[outside_word::kFlowHandler] == kHandlerMenus) {
    line(kit, 0x26EAA8, 0xFB, 0x26EAC0, 5, 0x10C, 0xBA, exeText(kTextNewRecord));
    return;
  }
  const std::int32_t lapPlace = asInt(kit.word(blockIndex(kPlaceWordLap))), totalPlace = asInt(kit.word(blockIndex(kPlaceWordTotal)));
  line(kit, 0x26EAD8, 0xFC, 0x26EAF4, 0x14, 0x10B, 0xA8, exeText(kTextCongratulations));
  line(kit, 0x26EB04, 0xFB, 0x26EB1C, 0x11, 0x126, 0xC2, exeText(kTextNewRecord));
  line(kit, 0x26EB2C, 0xFB, 0x26EB44, 0x14, 0x116, 0xD6, exeText(kTextBestLapLabel));
  line(kit, 0x26EB5C, 0xFB, 0x26EB74, 0x14, 0x165, 0xD6, timeText(kit, 0x26EB54, race::bestLapCall(kit, 0x26EB4C)));
  kit.text(0x26EC10, 0x14, 0x1FC, 0xD6, placeText(kit, lapPlace), lapPlace != career::kNoTimeAttackPlace ? kit.colour(0x26EBE8, 0xFA) : 0u);
  line(kit, 0x26EC20, 0xFB, 0x26EC38, 0x14, 0xF2, 0xE8, exeText(kTextTotalTime));
  line(kit, 0x26EC50, 0xFB, 0x26EC68, 0x14, 0x165, 0xE8, timeText(kit, 0x26EC48, asInt(racef.raceTime)));
  kit.text(0x26ED08, 0x14, 0x1FC, 0xE8, placeText(kit, totalPlace), totalPlace != career::kNoTimeAttackPlace ? kit.colour(0x26ECE4, 0xFA) : 0u);
  line(kit, 0x26ED2C, 0xFB, 0x26ED4C, 0x11, 0xCE, 0x112, exeText(kTextEnterName));
  line(kit, 0x26ED6C, cursor != kNameLength ? 0xFB : 0xF8, 0x26ED84, 0x13, 0x22C, 0x122, exeText(kTextOk));
  race::send(kit, 0x26ED98, race::kSendPacket0 + 4 * 3);
  const std::uint32_t name = runtimeText(frame, entry::viewOf(record.name_short));
  line(kit, 0x26EDC0, 0xFB, 0x26EDD8, 0xD, 0x116, 0x122, u1b::bufferText(frame, kFormatName, {u1b::FormatArg::text(name)}));
  race::send(kit, 0x26EDEC, race::kSendPacket0 + 4 * 1);
  if (cursor == kNameLength) {
    kit.sprite(0x26EE24, 0xAA, 0x210, 0x120, 0xFFFFFF, 1, kit.colour(0x26EE04, 0xEB));
    race::send(kit, 0x26EE3C, race::kSendPacket0);
  } else {
    const std::int32_t counter = asInt(kit.word(word::kCounter)) + 2;
    kit.word(word::kCounter) = static_cast<std::uint32_t>(counter);
    race::helper(kit, 0x26EE90, kHelperLine, {static_cast<std::uint32_t>(cursor * 0x14 + 0x116), 0x131, static_cast<std::uint32_t>(cursor * 0x14 + 0x12A), 0x131, static_cast<std::uint32_t>(counter), kit.colour(0x26EE74, 0xF4)});
  }
  arrow(kit, 0x26EEB8, 0x53, 0x6D, 0xC, 0, kit.colour(0x26EE9C, 0xF3));
  arrow(kit, 0x26EED8, 0x53, 0x10C, 0xC, 1, kit.colour(0x26EEC0, 0xF3));
  // The big letter under the cursor (two layers) and the mark beside it: helper calls the oracle logs, with no scene request carrying their pose (as the 99 trial's page).
  const std::size_t shown = static_cast<std::size_t>(std::min(cursor, kNameLength - 1));
  const std::int32_t glyph = static_cast<std::int8_t>(record.name_short[shown]) - 0x21;
  const std::uint32_t letters = kit.state().outside[outside_word::kRaceLetters];
  if (glyph >= 0) {
    race::helper(kit, 0x26EF5C, kHelperLetter, {letters, static_cast<std::uint32_t>(glyph), 0xA300});
    race::helper(kit, 0x26EFA0, kHelperLetter, {letters, static_cast<std::uint32_t>(glyph), 0xA500});
  }
  race::helper(kit, 0x26EFF0, kHelperLetter, {kit.word(blockIndex(kMarkModelWord)), 3, 0xB310});
}

// One row of the table of the five best: the place, the name centred, the time and the speed; the row the run took is in the other colour.
struct TableSites {
  Site placeColour, placeText, widthSite, nameColour, nameText, timeFormatSite, timeColour, timeTextSite, speedColour, speedTextSite;
};

void drawTableRow(MenuKit& kit, const TableSites& s, int i, bool highlighted, const career::NamedValue& value, float speedScale) {
  const std::int32_t length = static_cast<std::int16_t>(kit.exeHalf(kCourseLengths + kit.state().race.course * 0x24));
  view::MenuCallFrame& frame = kit.context().frame;
  const int y = i * 0x10 + 0xBE;
  const int colour = highlighted ? 0xFC : 0xFB;
  line(kit, s.placeColour, colour, s.placeText, 0x12, 0xD1, y, u1b::bufferText(frame, kFormatPlace, {u1b::FormatArg::number(i + 1)}));
  const std::uint32_t name = runtimeText(frame, entry::viewOf(value.name));
  const int width = kit.textWidth(s.widthSite, 0x12, name);
  line(kit, s.nameColour, colour, s.nameText, 0x12, 0x12F - width / 2, y, name);
  line(kit, s.timeColour, colour, s.timeTextSite, 0x12, 0x179, y, timeText(kit, s.timeFormatSite, asInt(value.value)));
  line(kit, s.speedColour, colour, s.speedTextSite, 0x12, 0x1DB, y, speedText(kit, static_cast<float>(length) * speedScale, asInt(value.value)));
}

// State 0xD: the table of the totals (the cursor's second item on 0) or of the best laps, the foot line and the two arrow boxes.
void drawTables(MenuKit& kit, const Run& run) {
  const career::TimeAttackClass& block = kit.record().time_attack[static_cast<std::size_t>(run.timeClass)];
  if (kit.state().outside[outside_word::kFlowHandler] == kHandlerMenus) {
    line(kit, 0x26F024, 0xF8, 0x26F03C, 7, 0xC4, 0xA6, exeText(kTextTotalTable));
    return;
  }
  if (kit.word(word::kSelH) == 0) {
    const std::int32_t place = asInt(kit.word(blockIndex(kPlaceWordTotal)));
    line(kit, 0x26F060, 0xF8, 0x26F084, 0x13, 0xC4, 0xA6, exeText(kTextTotalTable));
    const TableSites sites = {0x26F0CC, 0x26F0E4, 0x26F124, 0x26F14C, 0x26F164, 0x26F190, 0x26F1A4, 0x26F1BC, 0x26F270, 0x26F288};
    for (int i = 0; i < career::kTimeAttackPlaces; ++i) drawTableRow(kit, sites, i, i == place, block.best_total[run.kind][static_cast<std::size_t>(i)], kit.exeReal(0x3336A0));
  } else {
    const std::int32_t place = asInt(kit.word(blockIndex(kPlaceWordLap)));
    line(kit, 0x26F2AC, 0xF8, 0x26F2D0, 0x13, 0xC4, 0xA6, exeText(kTextLapTable));
    const TableSites sites = {0x26F314, 0x26F32C, 0x26F36C, 0x26F394, 0x26F3AC, 0x26F3D8, 0x26F3EC, 0x26F404, 0x26F4B8, 0x26F4D0};
    for (int i = 0; i < career::kTimeAttackPlaces; ++i) drawTableRow(kit, sites, i, i == place, block.best_lap[run.kind][static_cast<std::size_t>(i)], kit.exeReal(0x3336A4));
  }
  line(kit, 0x26F4F0, 0xFB, 0x26F514, 0x11, 0x17C, 0x125, exeText(kTextTableFoot));
  race::send(kit, 0x26F530, race::kSendPacket0 + 4 * 3);
  for (int i = 0; i < 2; ++i) {   // the two arrow boxes at the right
    const int x = i * 0x105;
    kit.spriteWidth(0x26F56C, 0xA6, x + 0x106, 0x120, 0xC, kit.colour(0x26F550, 0xEB));
    kit.sprite(0x26F598, 0xA8, x + 0x112, 0x120, 0xFFFFFF, 1, kit.colour(0x26F578, 0xEB));
    race::send(kit, 0x26F5B0, race::kSendPacket0);
    const std::uint32_t a = kit.colour(0x26F5D0, 0xF3), b = kit.colour(0x26F5DC, 0xF3);
    const int y = i * 0x13 + 0x120;
    gradientLine(kit, 0x26F600, 0x113, y, 0x218, y, a, b, 0xFFFFFF);
    kit.sprite(0x26F628, i + 0x47, x + 0x10A, 0x124, 0xFFFFFF, 1, kit.colour(0x26F608, 0xFB));
    race::helper(kit, 0x26F630, kHelperLayer, {7});
  }
}

}  // namespace

Run runOf(MenuKit& kit) {
  const RaceFacts& racef = kit.state().race;
  Run run;
  run.timeClass = static_cast<std::int16_t>(kit::ext::runner::prefixHalf(kit, 0x1E2D14C));
  run.kind = career::course_kind(racef.course, racef.direction);
  run.finished = racef.modeSub == 4;
  return run;
}

void drawPage(MenuKit& kit) {
  const RaceFacts& racef = kit.state().race;
  const std::uint32_t state = kit.word(word::kState);
  const Run run = runOf(kit);
  kit.infoLine(0x26E238, kit.word(word::kTextId));
  kit.picture();
  classBox(kit, run.timeClass + 0xB, 0x26E258);
  if (state != kStateName) {
    if (state == kStateConfirm) {
      confirmBox(kit, 0x26E2DC);
      return;
    }
    drawLists(kit, state, run);
  }
  drawRules(kit);
  if (state == kStateList) {
    if (kit.word(word::kSelV) == 1) drawSectorPage(kit, run);
    else drawRunPage(kit, run);
    race::send(kit, 0x26EA6C, race::kSendPacket0 + 4 * 3);
  } else if (state == kStateName) {
    drawNameEntry(kit);
  } else if (state == kStateChoice) {
    drawTables(kit, run);
  }
  resultsBackdrop(kit, asInt(racef.course));
  if (racef.padsHeld == 1) kit.fill(0x26F6AC, kRectResults, 0, 0, 0x280, 0x1C0, 0x80000000u, 0xFFFFFF, 0);
}

}  // namespace kamata::ui::menu::time_attack_results
