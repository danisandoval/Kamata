#include "ui/menu/screens/status_report/status_flow.h"

#include <string_view>

#include "career/rules/awards.h"
#include "career/rules/colour.h"
#include "ui/menu/kit/ext/car_table.h"
#include "ui/menu/kit/ext/draw_primitives.h"
#include "ui/menu/kit/ext/exe_tables.h"
#include "ui/menu/kit/ext/race_helpers.h"
#include "ui/menu/kit/ext/results_bank.h"
#include "ui/menu/kit/ext/turntable.h"
#include "ui/menu/kit/ext/u1b_primitives.h"
#include "ui/menu/kit/text_ref.h"
#include "ui/menu/screens/status_report/status_report.h"
#include "ui/menu/screens/status_report/status_rules.h"
#include "ui/menu/kit/ext/prelude.h"

namespace kamata::ui::menu {

namespace {

namespace u1b = kit::ext::u1b;
namespace bank = kit::ext::bank;
namespace race = kit::ext::race;
using Arg = u1b::FormatArg;

// ---- Sites (the jal's address plus 8, read from the disassembly; none of these is reached by W1, so none is proved by a row) --------------------------------------------------------------------------------------
// State 0 (0x24F868).
constexpr Site kIntroMusicQuery = 0x24F870, kIntroMusicStart = 0x24F884;
// State 1 (0x24F968).
constexpr Site kCardReady = 0x24F988, kSpinnerColourA = 0x24FA08, kSpinnerTextA = 0x24FA20, kSpinnerColourB = 0x24FAA4, kSpinnerTextB = 0x24FABC;
// State 3 and 4 (0x24FAC4, 0x24FAF0).
constexpr Site kLayoutA = 0x24FADC, kHint = 0x24FB0C, kFadeIn = 0x24FB14, kEnterCue = 0x24FB4C, kMusicQueryA = 0x24FB5C, kMusicStartA = 0x24FB6C, kPressCue = 0x24FBCC;
// State 5 (0x24FC68).
constexpr Site kConfirm = 0x24FC84, kStopSound = 0x24FC94, kLayoutB = 0x24FCA8, kEnterNext = 0x24FD20;
// State 6 to 9.
constexpr Site kVoiceStream = 0x299FA8, kVoiceFile = 0x299FC8, kVoiceSetup = 0x24FDC0, kFileA = 0x24FE04, kFileB = 0x24FE44, kVoiceStart = 0x24FEB0, kMusicQueryB = 0x24FEB8, kMusicStartB = 0x24FEC8, kEnterEnd = 0x24FEDC;
// The page 0x24DE90 (called from 0x24FD28; the cue at its end is a tail call and keeps that return address).
constexpr Site kPageColour[3] = {0x24DEF8, 0x24DF08, 0x24DF18};
constexpr Site kPageSaveA = 0x24DF2C, kPageSaveB = 0x24DF38, kPageGaugeA = 0x24DF4C, kPageFadeA = 0x24DF64, kPageGaugeB = 0x24DF78, kPageFadeB = 0x24DF90;
constexpr Site kTitleWidth = 0x24DFAC, kTitleColourA = 0x24DFC4, kTitleColourB = 0x24DFD0, kTitleText = 0x24DFEC;
constexpr Site kNameWidth = 0x24E014, kNameColourA = 0x24E02C, kNameColourB = 0x24E038, kNameText = 0x24E054;
constexpr Site kLineAColourA = 0x24E06C, kLineAColourB = 0x24E078, kLineAText = 0x24E094, kPointsColourA = 0x24E0B0, kPointsColourB = 0x24E0BC, kPointsText = 0x24E0D8;
constexpr Site kMilesColourA = 0x24E1A0, kMilesColourB = 0x24E1B0, kMilesText = 0x24E1D0, kPageRestoreA = 0x24E1E0, kPageRestoreB = 0x24E1F0;
constexpr Site kSwatchGauge = 0x24E244, kSwatchFill = 0x24E268, kBarGauge = 0x24E294, kBarFill = 0x24E2D4, kCornerGauge = 0x24E2E8, kCornerSprite[4] = {0x24E318, 0x24E340, 0x24E364, 0x24E384};
constexpr Site kRowColour[2] = {0x24E390, 0x24E39C}, kRowLine = 0x24E3C0, kWashColour = 0x24E3F8, kWashFill = 0x24E410, kTileColour = 0x24E468, kTileSprite = 0x24E488, kOvalCall = 0x24E4B4;
constexpr Site kDimSave = 0x24E4CC, kDimGauge = 0x24E4E0, kDimFade = 0x24E500, kDimColour = 0x24E520, kDimFill = 0x24E538, kDimRestore = 0x24E544, kPageCue = 0x24FD30;

// ---- The game's numbers ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
constexpr std::uint32_t kPageRect = 0x1D6ABD0;   // the rectangle block the page fills through
constexpr std::uint32_t kFormatTitle = 0x32AF38, kFormatName = 0x333D10, kFormatLine = 0x32AF48, kFormatPoints = 0x32AF58, kFormatMilesSeparated = 0x32AF70, kFormatMilesPlain = 0x32AFB0, kFormatSpinner = 0x32B040;
constexpr int kColourText = 0xFB, kColourShadow = 0xF6;
constexpr std::uint32_t kSoundStart = 0x2A0A50, kSoundStop = 0x2A0898, kSoundVoiceSetup = 0x299418, kSoundVoiceStart = 0x299438;   // the game's functions
constexpr std::uint32_t kLoadFile = 0x293950;
constexpr std::uint32_t kFileNameA = 0x306BF0, kFileNameB = 0x306BE8;
constexpr int kCardWaitLimit = 300;
// The words the game keeps outside the menu block that the report reads (an input of the host; `MenuState::outside` indices 3 to 5, see `outside_word`; the turntable's frame count is the kit's).
constexpr std::size_t kOutsideLayoutIntro = outside_word::kLayoutIntro;           // 0x1E30710: the layout block of the intro page
constexpr std::size_t kOutsideLayoutPage = outside_word::kLayoutPage;             // 0x1E306E8: the layout block of the page
constexpr std::size_t kPrefixWord144 = outside_word::kRecordPrefix + 0x11;   // 0x1E2D144, a halfword of which state 0 clears
constexpr std::size_t kWord40 = blockIndex(0x1E30840), kWord44 = blockIndex(0x1E30844), kWord60 = blockIndex(0x1E30860);

struct Local {   // the game's globals of this screen (gp words), kept in the screen's pool
  std::uint32_t cardWait = 0;    // state 1's wait for the card, `gp - 0x6950`
  std::uint32_t voiceStep = 0;   // state 6, `gp - 0x6940`
  std::uint32_t fileStep = 0;    // state 8, `gp - 0x693C`
  std::uint32_t voiceMachine = 0;   // the voice load machine `0x299F50`, gp - 0x62BC
  kit::ext::turntable::Steps turntable;    // the turntable's two loads (`0x27E7F8` at `0x334138`, `0x27E980` at `gp - 0x6534`)
};

int asInt(std::uint32_t v) { return static_cast<std::int32_t>(v); }
std::uint32_t asWord(int v) { return static_cast<std::uint32_t>(v); }
int fadeAmount(float gaugeValue) { return static_cast<int>(127.0f - gaugeValue); }
std::uint32_t withAlpha(int alpha, std::uint32_t base) { return (asWord(alpha) << 24) + base; }

const kit::ext::exe::ExeTables* tablesOf(MenuKit& kit) { return kit.context().tables.exe; }

std::int32_t soundAt(MenuKit& kit, Site site, std::uint32_t function, std::initializer_list<std::int32_t> args) { return kit.sound(site, static_cast<SoundFn>(function), args); }
std::int32_t loadAt(MenuKit& kit, Site site, std::uint32_t function, std::initializer_list<std::int32_t> args) { return kit.loader(site, static_cast<LoaderFn>(function), args); }
void ensureMusic(MenuKit& kit, Site query, Site start, int track) {
  if (kit.sound(query, SoundFn::MusicQuery, {}) != track) kit.sound(start, SoundFn::MusicStart, {track, 0});
}

}  // namespace

namespace {

// 0x299F50(entry): the car's voice load, one step a call over the step word at gp - 0x62BC (kit/ext/results_bank `voiceLoadStep`). Proved by W7 (ticks 1501 to 1511).
int voiceLoad(MenuKit& kit, Local& local, int entry) { return bank::voiceLoadStep(kit, local.voiceMachine, {kVoiceStream, kVoiceFile}, entry); }

// The waiting text of states 1 and 2: the spinner's character in the game's format, at the lower right.
void drawSpinner(MenuKit& kit, Site colourSite, Site textSite) {
  const kit::ext::exe::ExeTables* tables = tablesOf(kit);
  const int quarter = asInt(kit.word(word::kFrame)) / 4;
  const int character = tables ? static_cast<std::int8_t>(tables->statusSpinner[static_cast<std::size_t>(quarter % 4) & 3]) : 0;
  const std::uint32_t text = u1b::bufferText(kit.context().frame, kFormatSpinner, {Arg::number(character)});
  kit.text(textSite, 0, 0x1AC, 0x13D, text, kit.colour(colourSite, kColourText));
}

std::string_view nameOf(const career::Record& record) {
  std::size_t n = 0;
  while (n < record.name_long.size() && record.name_long[n] != 0) ++n;
  return std::string_view(reinterpret_cast<const char*>(record.name_long.data()), n);
}

// 0x24DE90: the status page: the entry's names, its number, the distance, the three team colour swatches, the corner pictures and the backdrop; every part is a function of its own timer (`0x1E30818`).
void drawStatusPage(MenuKit& kit) {
  std::uint32_t& timer = kit.word(word::kTimer18);
  ++timer;
  const int step = asInt(timer);
  const std::uint32_t flippedA = kit.colour(kPageColour[0], 0x99) + 0x80000000u;
  const std::uint32_t flippedB = kit.colour(kPageColour[1], 0x9A) + 0x80000000u;
  const std::uint32_t flippedC = kit.colour(kPageColour[2], 0x9B) + 0x80000000u;
  kit.colourSave(kPageSaveA, 0, kColourText);
  kit.colourSave(kPageSaveB, 1, kColourShadow);
  kit.colourFade(kPageFadeA, kColourText, fadeAmount(kit.gauge(kPageGaugeA, step - 0xA0, 0x3C, 0x7F)));
  kit.colourFade(kPageFadeB, kColourShadow, fadeAmount(kit.gauge(kPageGaugeB, step - 0xA0, 0x3C, 0x7F)));

  const career::Record& record = kit.record();
  std::uint32_t text = u1b::bufferText(kit.context().frame, kFormatTitle);
  int width = kit.textWidth(kTitleWidth, 7, text);
  std::uint32_t shadow = kit.colour(kTitleColourA, kColourText);
  std::uint32_t colour = kit.colour(kTitleColourB, kColourShadow);
  kit.textShadow(kTitleText, 7, 0x140 - width / 2, 0x58, text, shadow, colour);

  text = u1b::bufferText(kit.context().frame, kFormatName, {Arg::text(runtimeText(kit.context().frame, nameOf(record)))});
  width = kit.textWidth(kNameWidth, 8, text);
  shadow = kit.colour(kNameColourA, kColourText);
  colour = kit.colour(kNameColourB, kColourShadow);
  kit.textShadow(kNameText, 8, 0x140 - width / 2, 0x80, text, shadow, colour);

  text = u1b::bufferText(kit.context().frame, kFormatLine);
  shadow = kit.colour(kLineAColourA, kColourText);
  colour = kit.colour(kLineAColourB, kColourShadow);
  kit.textShadow(kLineAText, 7, 0xD2, 0xA7, text, shadow, colour);

  text = u1b::bufferText(kit.context().frame, kFormatPoints, {Arg::number(record.team_number)});
  shadow = kit.colour(kPointsColourA, kColourText);
  colour = kit.colour(kPointsColourB, kColourShadow);
  kit.textShadow(kPointsText, 7, 0xCF, 0xC6, text, shadow, colour);

  const status_rules::DistanceLine miles = status_rules::distanceLine(record.career_distance);
  if (miles.form == status_rules::DistanceForm::Separated) text = u1b::bufferText(kit.context().frame, kFormatMilesSeparated, {Arg::number(miles.a), Arg::number(miles.b)});
  else text = u1b::bufferText(kit.context().frame, kFormatMilesPlain, {Arg::number(miles.whole)});   // [the game passes the register that held the thousands]
  shadow = kit.colour(kMilesColourA, kColourText);
  colour = kit.colour(kMilesColourB, kColourShadow);
  kit.textShadow(kMilesText, 7, 0xE6, 0xE3, text, shadow, colour);
  kit.colourRestore(kPageRestoreA, 0, kColourText);
  kit.colourRestore(kPageRestoreB, 1, kColourShadow);

  for (int line = 0; line < 3; ++line) {   // the three team colour swatches (the packed colour of `0x274B08` with its alpha replaced by the gauge's)
    const std::uint32_t packed = career::packed_team_colour(record, static_cast<std::uint32_t>(line));
    const int alpha = static_cast<int>(kit.gauge(kSwatchGauge, step - 0xA0, 0x3C, 0x7F));
    kit.fill(kSwatchFill, kPageRect, 0x147, 0xA9 + 4 * line, 0x3C, 4, withAlpha(alpha, packed + 0x80000000u), 0xFFFFFF, 1);
  }
  {
    const int alpha = static_cast<int>(kit.gauge(kBarGauge, step - 0xA0, 0x3C, 0x7F));
    kit.fill(kBarFill, kPageRect, 0x149, 0xAB, 0x3C, 0xC, asWord(alpha << 24), 0xFFFFFF, 1);
  }
  const std::uint32_t cornerAlpha = asWord(static_cast<int>(kit.gauge(kCornerGauge, step - 0x64, 0x3C, 0x10))) << 24;
  kit.sprite(kCornerSprite[0], 0x67, 0, 0, 0xFFFFFF, 1, cornerAlpha + flippedA);
  kit.sprite(kCornerSprite[1], 0x68, 0, 0, 0xFFFFFF, 1, cornerAlpha + flippedB);
  kit.sprite(kCornerSprite[2], 0x69, 0, 0, 0xFFFFFF, 1, cornerAlpha + flippedC);
  kit.sprite(kCornerSprite[3], 0x6A, 0, 0, 0xFFFFFF, 1, cornerAlpha + flippedB);

  for (int y = 0; y < 0x1C0; y += 4) {
    const std::uint32_t a = kit.colour(kRowColour[0], 0x9F);
    const std::uint32_t b = kit.colour(kRowColour[1], 0x9F);
    gradientLine(kit, kRowLine, 0, y, 0x280, y, a, b, 0xFFFFFF);
  }
  kit.fill(kWashFill, kPageRect, 0, 0, 0x280, 0x1C0, kit.colour(kWashColour, 0x9E), 0xFFFFFF, 1);
  const int image = asInt(kit.word(word::kFrame)) / 2 % 4 + 0x74;
  for (int column = 0; column < 10; ++column)
    for (int row = 0; row < 8; ++row) kit.sprite(kTileSprite, image, column << 6, row << 6, 0xFFFFFF, 1, kit.colour(kTileColour, 0x9D));
  race::helper(kit, kOvalCall, 0x25A110, {0x104, 0x8C, 0x140, 0xB0});   // `0x25A110(0x104, 0x8C, 0x140, 0xB0)`: the oval's glow (half-axes 260 and 140 round (320, 176)); the race helper records its arguments in the call's integers
  kit.colourSave(kDimSave, 0, 0x9C);
  kit.colourFade(kDimFade, 0x9C, fadeAmount(kit.gauge(kDimGauge, step - 0x50, 0x3C, 0x7F)));
  kit.fill(kDimFill, kPageRect, 0, 0, 0x280, 0x1C0, kit.colour(kDimColour, 0x9C), 0xFFFFFF, 1);
  kit.colourRestore(kDimRestore, 0, 0x9C);
  if (step == 0x50) kit.sound(kPageCue, SoundFn::Cue, {9, 0xFFFF, 3});
}

// State 4 and 5 (0x24FAF0, 0x24FC68) end in the page.
void stateIntroPage(MenuKit& kit) {
  std::uint32_t& sub = kit.word(word::kSubMode);
  std::uint32_t& state = kit.word(word::kState);
  if (sub == 0) {
    hintSet(kit, kHint, 0xB);
    kit.word(word::kTextId) = 1;
    const int answer = kit.fadeInStep(kFadeIn);
    if (answer == 1) {   // `0x2225B0`: resets the turntable's handles through library calls the trace does not log
      sub = 1;
      soundAt(kit, kEnterCue, kSoundStart, {0x234, 0xFFFF, 3});
    } else if (answer == 2) {
      ensureMusic(kit, kMusicQueryA, kMusicStartA, 4);
      kit.word(word::kTimer24) = asWord(-3);
      kit.word(word::kTimer18) = 0;
      kit.word(kWord40) = 0;
      if (status_rules::queuesStatusAward(kit.record().event_log_count)) career::raise_award(kit.record(), status_rules::kAwardStatusShown, 0, 0, 0);
    }
  }
  if (sub == 1 && kit.pads().pad[0].decision != 0) {
    kit.sound(kPressCue, SoundFn::Cue, {10, 0xFFFF, 3});
    // The game tests the information line's page-end flag (`0x1E30AD6`) here: a page that ends turns to the next page instead of the next text.
    if (kit.infoNextPage()) {
      drawStatusPage(kit);
      return;
    }
    std::uint32_t& timer = kit.word(word::kTimer24);
    ++timer;
    if (timer == 0) timer = 1;
    const int step = asInt(timer);
    switch (status_rules::awardStep(step, kit.record().event_log_count)) {
      case status_rules::AwardStep::FixedText:
        kit.word(word::kTextId) = asWord(step + 4);
        break;
      case status_rules::AwardStep::End:
        kit.word(word::kTextId) = 0x3D;
        ++state;
        kit.word(kWord40) = 0;
        break;
      case status_rules::AwardStep::ShowEntry:
        kit.word(kWord44) = 1;
        kit.word(kWord40) = timer;
        kit.word(word::kTextId) = kit.record().event_log[static_cast<std::size_t>(step) % kit.record().event_log.size()].type;
        break;
    }
  }
  drawStatusPage(kit);
}

void stateConfirm(MenuKit& kit) {
  std::uint32_t& sub = kit.word(word::kSubMode);
  if (sub == 1 && kit.listConfirm(kConfirm, 0) != 0) {
    soundAt(kit, kStopSound, kSoundStop, {});
    kit.word(word::kTimer24) = 0;
    kit.word(word::kTextId) = 0;
    kit.layoutBlock(kLayoutB, kit.state().outside[kOutsideLayoutPage]);
    career::clear_awards(kit.record());   // `0x251620`
    if (kit.record().new_car_notice == 1) {
      kit.word(word::kFlag) = 1;
      ++kit.word(word::kState);
      kit.word(word::kPrelude) = kPreludeNone;
      sub = 0;
      kit.word(word::kCounter) = 0;
      if (status_rules::isLetterCar(kit.record().selected_car)) kit.word(word::kFlag) = 2;
    } else {
      kit.enterScreen(kEnterNext, 0x15, -1, 1);
      kit.word(word::kPrelude) = kPreludeProfileAndHelp;
    }
  }
  drawStatusPage(kit);
}

}  // namespace

MenuResult stepStatusStates(MenuKit& kit, std::size_t row) {
  Local local = readPool<Local>(kit.state(), row);
  std::uint32_t& state = kit.word(word::kState);
  switch (state) {
    case 0:
      ensureMusic(kit, kIntroMusicQuery, kIntroMusicStart, 4);
      // (The game prints a debug line of the car's table entry here, through the console's printf: nothing drawn.)
      if (kit.record().new_car_notice == 1) {
        kit.word(word::kCounter) = asWord(status_rules::isLetterCar(kit.record().selected_car) ? -1 : -2);
        ++state;
      } else {
        state = 3;
      }
      kit.state().outside[kPrefixWord144] &= 0xFFFF0000u;   // `sh zero, 0x1E2D144`
      kit.word(word::kPrelude) = kPreludePicture;
      break;
    case 1:
    case 2: {
      if (state == 1) {
        const bool stillWaiting = local.cardWait < kCardWaitLimit + 1 && kit.loader(kCardReady, LoaderFn::CardBusy, {}) != 0;
        ++local.cardWait;
        if (!stillWaiting) {
          local.cardWait = 0;
          ++state;
        }
        drawSpinner(kit, kSpinnerColourA, kSpinnerTextA);
      }
      kit::ext::turntable::drive(kit, local.turntable);
      if (kit.word(word::kCounter) == 0) ++state;
      drawSpinner(kit, kSpinnerColourB, kSpinnerTextB);
      break;
    }
    case 3:
      kit.word(word::kPrelude) = kPreludeHelpStrip;
      kit.layoutBlock(kLayoutA, kit.state().outside[kOutsideLayoutIntro]);
      kit.word(word::kTextId) = 1;
      ++state;
      stateIntroPage(kit);
      break;
    case 4:
      stateIntroPage(kit);
      break;
    case 5:
      stateConfirm(kit);
      break;
    case 6:
      if (local.voiceStep == 0) {
        if (voiceLoad(kit, local, asInt(kit::ext::turntable::selectedCarHalf(kit, kit::ext::car_table::kTeamColumn)) * 2 + 0x3A5) == 1) ++local.voiceStep;
      } else if (local.voiceStep == 1) {
        kit::ext::turntable::drive(kit, local.turntable);
      }
      break;
    case 7:
      kit.word(kWord60) = 0;
      soundAt(kit, kVoiceSetup, kSoundVoiceSetup, {2, 0x78});
      local.voiceStep = 0;
      ++state;
      break;
    case 8:
      // [Approximation, D1373: the game polls `0x293950(buffer, name, handle)` and goes on when the buffer's first byte is 0, not on a return value; the services' answer 1 stands for "done".]
      if (local.fileStep == 0) {
        if (loadAt(kit, kFileA, kLoadFile, {0, asInt(kFileNameA)}) == 1) ++local.fileStep;   // then `0x21E900`, a library call the trace does not log
      } else if (local.fileStep == 1) {
        if (loadAt(kit, kFileB, kLoadFile, {0, asInt(kFileNameB)}) == 1) {   // (the first argument is a buffer on the game's stack)
          local.fileStep = 0;
          ++state;
        }
      }
      ++kit.word(kWord60);
      break;
    case 9: {
      const std::uint32_t timer = kit.word(kWord60)++;
      if (timer >= 0x78) {
        soundAt(kit, kVoiceStart, kSoundVoiceStart, {2, 1});
        ensureMusic(kit, kMusicQueryB, kMusicStartB, 4);
        kit.word(word::kPrelude) = kPreludeProfileAndHelp;
        kit.enterScreen(kEnterEnd, 0x15, -1, 1);
        kit.word(kWord60) = 0;
      }
      break;
    }
    default:
      break;
  }
  writePool(kit.state(), row, local);
  return MenuResult{};
}

}  // namespace kamata::ui::menu
