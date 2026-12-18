// The factory's car number editor: state 4 of the machine `0x28F580`, the game's `0x2C2AE8` (docs/behaviour/menus/factory.md section 4). A small machine over the step table `0x316B60` (fade in `0x2C25A0`, the
// editor `0x2C25D8`, fade out `0x2C2948`) with its record at `0x1DAC350`, and the drawing `0x2C16B8`: the heading, the focus box over the "No." label, two digit wheels of 3D digits between moving lines, the
// scan lines and the tiled backdrop. The number is the record's byte `0x1E2D1E3` (`team_number` in the record's layout), two wheels of ten. Sites are the return addresses of the original's calls (jal address plus
// 8; checked against walk W5e).
#include <bit>

#include "ui/menu/kit/ext/card_menu.h"
#include "ui/menu/kit/ext/draw_primitives.h"
#include "ui/menu/kit/ext/race_helpers.h"
#include "ui/menu/kit/ext/runner_support.h"
#include "ui/menu/kit/text_ref.h"
#include "ui/menu/screens/factory/factory_internal.h"
#include "view/menu_scene_kinds.h"

namespace kamata::ui::menu::factory {

namespace {

namespace race = kit::ext::race;

// ---- Sites ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
// 0x2C2AE8 and its set-up 0x2C2970.
constexpr Site kDoneHint = 0x2C2B28, kSetUpHint = 0x2C2B3C;   // (the set-up's last call, `0x2C09A8(1)`, is a tail call: the site is the caller's)
constexpr Site kAnimStart[kNumberAnimations] = {0x2C29B4, 0x2C29CC, 0x2C29E4, 0x2C29FC, 0x2C2A14};
constexpr Site kAnimRestart = 0x2C2A1C, kTextId = 0x2C2A24;
// 0x2C2A38: the handler, the drawing, the five frees.
constexpr Site kAnimFree[kNumberAnimations] = {0x2C2AB0, 0x2C2AB8, 0x2C2AC0, 0x2C2AC8, 0x2C2AD0};
// The handlers.
constexpr Site kFadeIn = 0x2C25B0, kFadeOut = 0x2C2958;
constexpr Site kAcceptCue = 0x2C263C, kBackHint = 0x2C265C, kBackCue = 0x2C266C, kBackRestart = 0x2C2674, kBackTens = 0x2C2690, kBackOnes = 0x2C26A8, kCancelCue = 0x2C26D8;
constexpr Site kRightHintNone = 0x2C2724, kRightHintWheel = 0x2C2734, kRightOnesOff = 0x2C274C, kRightTensOn = 0x2C2764, kRightTensOff = 0x2C277C, kRightOnesOn = 0x2C2784, kRightCue = 0x2C2794;
constexpr Site kLeftHintNone = 0x2C27CC, kLeftHintWheel = 0x2C27DC, kLeftCue = 0x2C27EC, kLeftTensOff = 0x2C2804, kLeftTensOn = 0x2C281C, kLeftOnesOff = 0x2C2824, kLeftOnesOn = 0x2C283C, kMoveRestart = 0x2C2844;
constexpr Site kUpTens = 0x2C288C, kUpOnes = 0x2C28B8, kTurnCue = 0x2C2900, kDownTens = 0x2C28F0, kDownOnes = 0x2C2928, kDownOnesCue = 0x2C2938;
// The drawing 0x2C16B8.
constexpr Site kTitleColour = 0x2C16FC, kTitle = 0x2C1714;
constexpr Site kBoxCornerColour = 0x2C176C, kBoxCorner = 0x2C178C, kBoxSave = 0x2C1798, kBoxGauge = 0x2C17A8, kBoxFade = 0x2C17C8, kBoxWidth = 0x2C17D4, kBoxGrow = 0x2C17E4;
constexpr Site kBoxBarColour = 0x2C17F8, kBoxBar = 0x2C1814, kBoxEndColour = 0x2C181C, kBoxEnd = 0x2C183C, kBoxRestore = 0x2C1848, kLabelColour = 0x2C1874, kLabel = 0x2C1890;
constexpr Site kFrameColourTens = 0x2C1AD8, kFrameColourOnes = 0x2C1AE4;
constexpr Site kFrameLine[4] = {0x2C1C50, 0x2C1C78, 0x2C1C9C, 0x2C1CC0};
constexpr Site kSignColour = 0x2C1D1C, kWheelColour = 0x2C1DD4;
// A wheel's colours: the wheel turning (two pairs), or by its frame's animation (set up, running, finished).
struct WheelSites {
  Site turnA, turnB, turnC, turnD, idle, runningA, runningB, finished;
};
constexpr WheelSites kTensSites{0x2C1FD8, 0x2C1FE4, 0x2C2010, 0x2C201C, 0x2C1F70, 0x2C1F88, 0x2C1F94, 0x2C1FC4};
constexpr WheelSites kOnesSites{0x2C2244, 0x2C2250, 0x2C227C, 0x2C2288, 0x2C21D8, 0x2C21F4, 0x2C2200, 0x2C2230};
constexpr Site kDigit = 0x2C2000, kSign = 0x2C1D24;   // the 3D digits `0x2B7198` and the sign `0x2B71C8` (helpers the trace does not log; their `PosedGlyph` requests are drawn)
constexpr Site kShades = 0x2C1AD0, kGround = 0x2C24E4;   // the two packets' kicks `0x21FCE8` (jal plus 8; not logged: the `FlatQuad` requests stand for them)
constexpr Site kScanColourA = 0x2C2410, kScanColourB = 0x2C241C, kScanLine = 0x2C2440, kTile = 0x2C254C;

// ---- The game's numbers --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
constexpr std::uint32_t kStepNone = 0, kStepRunning = 1, kStepDone = 2;
constexpr std::uint32_t kHandlerFadeIn = 0, kHandlerEditor = 1, kHandlerFadeOut = 2;
constexpr std::uint32_t kFocusNone = 0, kFocusTens = 1, kFocusOnes = 2;
constexpr std::uint32_t kSubAccepted = 2, kSubCancelled = 3;   // the sub-mode word the editor leaves (the machine's fade out follows either)
constexpr int kTextIdEditor = 0x1B, kHintEditor = 1, kHintWheel = 10, kHintFactory = 2;
constexpr std::uint32_t kTitleText = 0x3303B0, kLabelText = 0x3349D0, kSignText = 0x3349D8;
constexpr std::uint32_t kDigitFunction = 0x2B7198, kSignFunction = 0x2B71C8;
constexpr int kDigitGlyph = 0xF;   // the digits' first glyph in the letters' model
constexpr std::uint32_t kTileColour = 0x80808080u, kGroundColour = 0x80200000u;   // the tiles' colour; the ground's (0, 0, 0x20), opaque
constexpr std::uint32_t kLetterAdvance = 0x309130;   // the 3D letters' advances (font 0), floats by character less 0x20
// The wheels' places and their rolls' floats (the executable's: `0x333A8C` to `0x333AB8`).
constexpr std::uint32_t kTensRollA = 0x333A8C, kTensRollB = 0x333A90, kOnesRollA = 0x333A94, kOnesRollB = 0x333A98, kTensScale = 0x333A9C, kOnesScale = 0x333AAC;
constexpr std::uint32_t kTensBefore = 0x333AA0, kTensAbove = 0x333AA4, kTensBelow = 0x333AA8, kOnesBefore = 0x333AB0, kOnesAbove = 0x333AB4, kOnesBelow = 0x333AB8;

int asInt(std::uint32_t v) { return static_cast<std::int32_t>(v); }
std::uint32_t asWord(int v) { return static_cast<std::uint32_t>(v); }

// The five animations, as the kit's helpers take them (entries 4 to 8: index 0 is entry 4).
struct Animations {
  std::array<race::Animation, kNumberAnimations> a{};
  explicit Animations(const NumberEditorWords& w) {
    for (std::size_t i = 0; i < a.size(); ++i) a[i] = race::animationOf(w.animations.data() + i * race::kAnimationWords);
  }
  void store(NumberEditorWords& w) const {
    for (std::size_t i = 0; i < a.size(); ++i) race::storeAnimation(a[i], w.animations.data() + i * race::kAnimationWords);
  }
  race::Animation& entry(int table) { return a[static_cast<std::size_t>(table - kNumberFirstAnimation)]; }
};
// The table's entries: the focus box, the two wheels' frames, the two wheels' turns.
constexpr int kBox = 4, kTensFrame = 5, kOnesFrame = 6, kTensTurn = 7, kOnesTurn = 8;

// 0x2C2970: the set-up: the record (the number from the career record), the five animations (the box's started), the information line's text, the hint set.
void setUp(MenuKit& kit, NumberEditorWords& w, Animations& anims) {
  w.machineState = 0;
  w.handler = kHandlerFadeIn;
  w.focus = kFocusNone;
  w.number = asWord(kit.record().team_number);
  kit.word(word::kSubMode) = 0;
  for (int i = 0; i < kNumberAnimations; ++i) {
    const int high = i < 3 ? 0x14 : 10;
    race::animationStart(kit, kAnimStart[i], kNumberFirstAnimation + i, anims.entry(kNumberFirstAnimation + i), 0, 0, high, 1);
  }
  race::animationRestart(kit, kAnimRestart, kBox, anims.entry(kBox));
  kit::ext::card::setTextId(kit, kTextId, kTextIdEditor);
  hintSet(kit, kSetUpHint, kHintEditor);
}

// 0x2C25D8: the editor's tick. 1 when the number is accepted (Cross with no wheel in focus) or the page cancelled (Triangle).
int editorStep(MenuKit& kit, NumberEditorWords& w, Animations& anims) {
  const MenuPad& pad = kit.pads().pad[0];
  const int number = asInt(w.number), tens = number / 10, ones = number % 10;
  if (pad.decision != 0) {
    if (w.focus != kFocusNone) {   // Cross on a wheel: back to no focus
      hintSet(kit, kBackHint, kHintEditor);
      kit.sound(kBackCue, SoundFn::Cue, {0, 0xFFFF, 0});
      race::animationRestart(kit, kBackRestart, kBox, anims.entry(kBox));
      if (w.focus == kFocusTens) race::animationRunBackward(kit, kBackTens, kTensFrame, anims.entry(kTensFrame));
      else if (w.focus == kFocusOnes) race::animationRunBackward(kit, kBackOnes, kOnesFrame, anims.entry(kOnesFrame));
      w.focus = kFocusNone;
      return 0;
    }
    kit.word(word::kSubMode) = kSubAccepted;
    kit.sound(kAcceptCue, SoundFn::Cue, {2, 0xFFFF, 0});
    kit.record().team_number = static_cast<std::int8_t>(w.number & 0xFF);
    return 1;
  }
  if (pad.cancel != 0) {
    kit.word(word::kSubMode) = kSubCancelled;
    kit.sound(kCancelCue, SoundFn::Cue, {1, 0xFFFF, 0});
    return 1;
  }
  const std::uint16_t pressed = pad.pressed;
  if ((pressed & kPadRight) != 0) {
    w.focus = w.focus < kFocusOnes ? w.focus + 1 : kFocusNone;
    if (w.focus == kFocusNone) hintSet(kit, kRightHintNone, kHintEditor);
    else hintSet(kit, kRightHintWheel, kHintWheel);
    if (w.focus == kFocusNone) {
      race::animationRunBackward(kit, kRightOnesOff, kOnesFrame, anims.entry(kOnesFrame));
    } else if (w.focus == kFocusTens) {
      race::animationRunForward(kit, kRightTensOn, kTensFrame, anims.entry(kTensFrame));
    } else {
      race::animationRunBackward(kit, kRightTensOff, kTensFrame, anims.entry(kTensFrame));
      race::animationRunForward(kit, kRightOnesOn, kOnesFrame, anims.entry(kOnesFrame));
    }
    kit.sound(kRightCue, SoundFn::Cue, {0, 0xFFFF, 0});
  } else if ((pressed & kPadLeft) != 0) {
    w.focus = w.focus < kFocusTens ? kFocusOnes : w.focus - 1;
    if (w.focus == kFocusNone) hintSet(kit, kLeftHintNone, kHintEditor);
    else hintSet(kit, kLeftHintWheel, kHintWheel);
    kit.sound(kLeftCue, SoundFn::Cue, {0, 0xFFFF, 0});
    if (w.focus == kFocusNone) {
      race::animationRunBackward(kit, kLeftTensOff, kTensFrame, anims.entry(kTensFrame));
    } else if (w.focus == kFocusTens) {
      race::animationRunForward(kit, kLeftTensOn, kTensFrame, anims.entry(kTensFrame));
      race::animationRunBackward(kit, kLeftOnesOff, kOnesFrame, anims.entry(kOnesFrame));
    } else {
      race::animationRunForward(kit, kLeftOnesOn, kOnesFrame, anims.entry(kOnesFrame));
    }
  } else if ((pressed & kPadUp) != 0) {
    if (w.focus == kFocusTens) {
      w.number = asWord(tens < 9 ? number + 10 : ones);
      race::animationRunBackward(kit, kUpTens, kTensTurn, anims.entry(kTensTurn));
    } else if (w.focus == kFocusOnes) {
      w.number = asWord(ones > 8 ? tens * 10 : number + 1);
      race::animationRunBackward(kit, kUpOnes, kOnesTurn, anims.entry(kOnesTurn));
    } else {
      return 0;
    }
    kit.sound(kTurnCue, SoundFn::Cue, {4, 0xFFFF, 0});
    return 0;
  } else if ((pressed & kPadDown) != 0) {
    if (w.focus == kFocusTens) {
      w.number = asWord(tens < 1 ? number + 90 : number - 10);
      race::animationRunForward(kit, kDownTens, kTensTurn, anims.entry(kTensTurn));
      kit.sound(kTurnCue, SoundFn::Cue, {4, 0xFFFF, 0});
    } else if (w.focus == kFocusOnes) {
      w.number = asWord(ones < 1 ? number + 9 : number - 1);
      race::animationRunForward(kit, kDownOnes, kOnesTurn, anims.entry(kOnesTurn));
      kit.sound(kDownOnesCue, SoundFn::Cue, {4, 0xFFFF, 0});
    }
    return 0;
  } else {
    return 0;
  }
  race::animationRestart(kit, kMoveRestart, kBox, anims.entry(kBox));
  return 0;
}

// The alpha of a wheel's frame lines: by its frame's animation (running: the position over 20; set up: none; finished: full).
std::uint32_t frameAlpha(int status, int position) {
  if (status == 0) return 0;
  if (status == 1) return asWord((position << 7) / 0x14) << 24;
  return 0x80000000u;
}

// `0x2C1610(a, b, position, steps)`: each byte of the colour word moved from a's towards b's by position / steps (truncated, as the game divides). [read]
std::uint32_t mix(std::uint32_t a, std::uint32_t b, int position, int steps) {
  std::uint32_t out = 0;
  for (int shift = 0; shift < 32; shift += 8) {
    const int from = static_cast<int>((a >> shift) & 0xFF), to = static_cast<int>((b >> shift) & 0xFF);
    out |= (asWord((to - from) * position / steps + from) & 0xFF) << shift;
  }
  return out;
}

// A wheel's state as the drawing reads it: its frame's animation (5 or 6) and its turn's (7 or 8).
struct Wheel {
  int frameStatus, frameAt, turnStatus, turnAt;
  std::uint32_t frameColour;   // the frame lines' colour (alpha by the frame's animation)
};

// One wheel's colours: the middle digit's and the digit above's. While the wheel turns, `0x2C1610` mixes 0xF0 and 0xF3 by the turn; else the middle follows the frame's animation and the digit above takes
// the frame's colour. [read: the code at 0x2C1F38 to 0x2C2020 and 0x2C21C0 to 0x2C2290]
struct WheelColours {
  std::uint32_t middle, above;
};
WheelColours wheelColours(MenuKit& kit, const WheelSites& s, const Wheel& w) {
  if (w.turnStatus == 1) {
    const std::uint32_t a = kit.colour(s.turnA, 0xF0);
    const std::uint32_t b = kit.colour(s.turnB, 0xF3);
    const std::uint32_t middle = mix(a, b, w.turnAt, 10);
    const std::uint32_t c = kit.colour(s.turnC, 0xF3);
    const std::uint32_t d = kit.colour(s.turnD, 0xF0);
    return {middle, mix(c, d, w.turnAt, 10)};
  }
  if (w.frameStatus == 0) return {kit.colour(s.idle, 0xF3), w.frameColour};
  if (w.frameStatus == 1) {
    const std::uint32_t a = kit.colour(s.runningA, 0xF3);
    const std::uint32_t b = kit.colour(s.runningB, 0xF0);
    return {mix(a, b, w.frameAt, 0x14), w.frameColour};
  }
  return {kit.colour(s.finished, 0xF0), w.frameColour};
}

// One 3D digit or letter (`0x2B7198(model, glyph, 0, colour)` through `0x2B6EE8`): the helper call (not logged) and the `PosedGlyph` request the menus' builder draws, with the pose the game writes into the letters'
// record before it: x, y and scale at +0x10 to +0x18, the turn about x at +0 and the lift at +0x20 (the digits' drum: z -1200). [read @ 0x2C16B8, 0x2B6EE8]
void glyph(MenuKit& kit, Site site, int index, std::uint32_t colour, float x, float y, float scale, float turn, float lift) {
  race::helper(kit, site, kDigitFunction, {kit.state().outside[outside_word::kRaceLetters], asWord(index), 0, colour});
  kit::ext::runner::sceneWords(kit, view::kindOf(view::MenuSceneKind::PosedGlyph), site,
                               {asWord(index), colour, std::bit_cast<std::uint32_t>(x), std::bit_cast<std::uint32_t>(y), std::bit_cast<std::uint32_t>(scale), std::bit_cast<std::uint32_t>(turn), std::bit_cast<std::uint32_t>(lift)});
}

// A wheel's digits on the drum: the one before (only while turning), above, below and the shown one, each turned by the roll plus its place's angle. While the wheel turns the shown digit is the next one (the
// code's `bne s0` at 0x2C1F38: the upper word of the turn's status, 0 for a running turn, so the digit always moves on by one). [read]
void wheelDigits(MenuKit& kit, int value, const Wheel& w, std::uint32_t beforeColour, const WheelColours& c, std::uint32_t belowColour, float x, float scale, float roll, std::uint32_t before, std::uint32_t above,
                 std::uint32_t below) {
  constexpr float kDrumY = 243.0f, kDrum = -1200.0f;
  const int shown = w.turnStatus == 1 ? (value + 1) % 10 : value;
  if (w.turnStatus == 1) glyph(kit, kDigit, (shown + 8) % 10 + kDigitGlyph, beforeColour, x, kDrumY, scale, roll + kit.exeReal(before), kDrum);
  glyph(kit, kDigit, (shown + 9) % 10 + kDigitGlyph, c.above, x, kDrumY, scale, roll + kit.exeReal(above), kDrum);
  glyph(kit, kDigit, (shown + 1) % 10 + kDigitGlyph, belowColour, x, kDrumY, scale, roll + kit.exeReal(below), kDrum);
  glyph(kit, kDigit, shown + kDigitGlyph, c.middle, x, kDrumY, scale, roll + 0.0f, kDrum);
}

// `0x2B71C8(text, 0, colour)`: the sign "no." in 3D letters of font 0 at the pose (111, 245) scale 2, each letter moved on by the two letters' advances (the table `0x309130`) plus 180, times the scale over 32. [read]
void sign(MenuKit& kit, std::uint32_t colour) {
  constexpr float kX = 111.0f, kY = 245.0f, kScale = 2.0f;
  race::helper(kit, kSign, kSignFunction, {kSignText, 0, colour}, {kX, kY, kScale});
  float x = kX;
  for (std::uint32_t i = 0; i < 8; ++i) {
    const int c = static_cast<std::int8_t>(kit.exeByte(kSignText + i));
    if (c == 0) break;
    if (c != 0x20) kit::ext::runner::sceneWords(kit, view::kindOf(view::MenuSceneKind::PosedGlyph), kSign,
                                                 {asWord(c - 0x21), colour, std::bit_cast<std::uint32_t>(x), std::bit_cast<std::uint32_t>(kY), std::bit_cast<std::uint32_t>(kScale), 0, 0});
    const int next = static_cast<std::int8_t>(kit.exeByte(kSignText + i + 1));
    if (next == 0) break;
    const float advance = kit.exeReal(kLetterAdvance + 4u * asWord(c - 0x20)) + kit.exeReal(kLetterAdvance + 4u * asWord(next - 0x20));
    x = x + (advance + 180.0f) * kScale * 0.03125f;
  }
}

// The packet the drawing writes after the label (`0x21FCE8`): the drum's shades, black at the top and the bottom (opaque sprites, 0 to 40 and 388 to 448) and fading into the middle (0x80 to 0 between 40
// and 160, 0 to 0x80 between 268 and 388); and the one before the tiles: the screen's dark blue ground (0, 0, 0x20), opaque, over the tiles drawn after it. [read: the stores at 0x2C1870 to 0x2C1AC4 and 0x2C2450 to 0x2C24B0]
void flatQuad(MenuKit& kit, Site site, int x0, int y0, int x1, int y1, std::uint32_t top, std::uint32_t bottom) {
  kit::ext::runner::sceneWords(kit, view::kindOf(view::MenuSceneKind::FlatQuad), site, {asWord(x0), asWord(y0), asWord(x1), asWord(y1), top, bottom});
}
void drumShades(MenuKit& kit) {
  constexpr std::uint32_t kBlack = 0x80000000u, kClear = 0;
  flatQuad(kit, kShades, 0, 40, 0x280, 160, kBlack, kClear);
  flatQuad(kit, kShades, 0, 0, 0x280, 40, kBlack, kBlack);
  flatQuad(kit, kShades, 0, 268, 0x280, 388, kClear, kBlack);
  flatQuad(kit, kShades, 0, 388, 0x280, 0x1C0, kBlack, kBlack);
}

// 0x2C16B8: the page's drawing.
void draw(MenuKit& kit, const NumberEditorWords& w, Animations& anims) {
  kit.text(kTitle, 0, 10, 0x46, exeText(kTitleText), kit.colour(kTitleColour, 0xFB));
  if (w.focus == kFocusNone) {   // the box over the label grows in
    race::Animation& box = anims.entry(kBox);
    const int grow = race::animationStatus(kit, 0, kBox, box) == 0 ? 0x3C : race::animationPosition(kit, 0, kBox, box);
    kit.sprite(kBoxCorner, 0x5F, 0x2A, 0x7C, 0xFFFFFF, 1, kit.colour(kBoxCornerColour, 0xFB));
    kit.colourSave(kBoxSave, 0, 0xFB);
    const float level = kit.gauge(kBoxGauge, grow, 0x12, 0x7F);
    kit.colourFade(kBoxFade, 0xFB, static_cast<int>(127.0f - level) & 0xFF);
    const int width = kit.textWidth(kBoxWidth, 0, exeText(kLabelText));
    const int span = static_cast<int>(kit.gauge(kBoxGrow, grow, 0x12, width));
    kit.spriteWidth(kBoxBar, 0x52, 0x3C, 0x7A, span + 0xC, kit.colour(kBoxBarColour, 0xFB));
    kit.sprite(kBoxEnd, 0x56, span + 0x48, 0x7A, 0xFFFFFF, 1, kit.colour(kBoxEndColour, 0xFB));
    kit.colourRestore(kBoxRestore, 0, 0xFB);
  }
  kit.text(kLabel, 0, 0x48, 0x7E, exeText(kLabelText), kit.colour(kLabelColour, w.focus != kFocusNone ? 0xFB : 0xF8));
  drumShades(kit);
  std::uint32_t tensFrame = kit.colour(kFrameColourTens, 0xF3) & 0xFFFFFF;
  std::uint32_t onesFrame = kit.colour(kFrameColourOnes, 0xF3) & 0xFFFFFF;
  Wheel tens{race::animationStatus(kit, 0, kTensFrame, anims.entry(kTensFrame)), 0, race::animationStatus(kit, 0, kTensTurn, anims.entry(kTensTurn)), 0, 0};
  Wheel ones{race::animationStatus(kit, 0, kOnesFrame, anims.entry(kOnesFrame)), 0, race::animationStatus(kit, 0, kOnesTurn, anims.entry(kOnesTurn)), 0, 0};
  tens.frameAt = tens.frameStatus == 1 ? race::animationPosition(kit, 0, kTensFrame, anims.entry(kTensFrame)) : 0;
  ones.frameAt = ones.frameStatus == 1 ? race::animationPosition(kit, 0, kOnesFrame, anims.entry(kOnesFrame)) : 0;
  tens.turnAt = tens.turnStatus == 1 ? race::animationPosition(kit, 0, kTensTurn, anims.entry(kTensTurn)) : 0;
  ones.turnAt = ones.turnStatus == 1 ? race::animationPosition(kit, 0, kOnesTurn, anims.entry(kOnesTurn)) : 0;
  tens.frameColour = tensFrame | frameAlpha(tens.frameStatus, tens.frameAt);
  ones.frameColour = onesFrame | frameAlpha(ones.frameStatus, ones.frameAt);
  const int tensShift = tens.turnAt * 2, onesShift = ones.turnAt * 2;
  for (int y = 0; y < 0x1C0; y += 4) {   // the wheels' frames: lines that scroll with the turn
    gradientLine(kit, kFrameLine[0], 0x12A, y + tensShift, 0x12D, y + tensShift, tens.frameColour, tens.frameColour, 0xFFFFFF);
    gradientLine(kit, kFrameLine[1], 0x1A8, y + tensShift, 0x1AB, y + tensShift, tens.frameColour, tens.frameColour, 0xFFFFFF);
    gradientLine(kit, kFrameLine[2], 0x1A8, y + onesShift, 0x1AB, y + onesShift, ones.frameColour, ones.frameColour, 0xFFFFFF);
    gradientLine(kit, kFrameLine[3], 0x226, y + onesShift, 0x229, y + onesShift, ones.frameColour, ones.frameColour, 0xFFFFFF);
  }
  sign(kit, kit.colour(kSignColour, 0xF3));
  // The wheels' turns: a turn that has finished is stopped (`0x2B6960`).
  if (tens.turnStatus == 2) race::animationStop(kit, 0, kTensTurn, anims.entry(kTensTurn));
  if (ones.turnStatus == 2) race::animationStop(kit, 0, kOnesTurn, anims.entry(kOnesTurn));
  const std::uint32_t turnColour = kit.colour(kWheelColour, 0xF3) & 0xFFFFFF;
  const auto turnAlpha = [](const Wheel& wheel) { return wheel.turnStatus == 1 ? asWord((wheel.turnAt << 7) / 10) << 24 : 0x80000000u; };
  const float tensRoll = tens.turnStatus == 1 ? static_cast<float>(tens.turnAt) * kit.exeReal(kTensRollA) * kit.exeReal(kTensRollB) / 10.0f : 0.0f;
  const float onesRoll = ones.turnStatus == 1 ? static_cast<float>(ones.turnAt) * kit.exeReal(kOnesRollA) * kit.exeReal(kOnesRollB) / 10.0f : 0.0f;
  const WheelColours tensColours = wheelColours(kit, kTensSites, tens);
  wheelDigits(kit, asInt(w.number) / 10, tens, turnColour | turnAlpha(tens), tensColours, tens.frameColour, 362.0f, kit.exeReal(kTensScale), tensRoll, kTensBefore, kTensAbove, kTensBelow);
  const WheelColours onesColours = wheelColours(kit, kOnesSites, ones);
  wheelDigits(kit, asInt(w.number) % 10, ones, turnColour | turnAlpha(ones), onesColours, ones.frameColour, 488.0f, kit.exeReal(kOnesScale), onesRoll, kOnesBefore, kOnesAbove, kOnesBelow);
  for (int y = 0; y < 0x1C0; y += 4) {   // the scan lines
    const std::uint32_t a = kit.colour(kScanColourA, 0x80);
    const std::uint32_t b = kit.colour(kScanColourB, 0x80);
    gradientLine(kit, kScanLine, 0, y, 0x280, y, a, b, 0xFFFFFF);
  }
  flatQuad(kit, kGround, 0, 0, 0x280, 0x1C0, kGroundColour, kGroundColour);
  // The tiles cycle with the frame counter, one of four sprites every two frames.
  const int half = asInt(kit.word(word::kFrame)) / 2;
  const int tile = half - (((half + (half < 0 ? 3 : 0)) >> 2) * 4);
  for (int column = 0; column < 10; ++column)
    for (int row = 0; row < 8; ++row) kit.sprite(kTile, 0x74 + tile, column << 6, row << 6, 0xFFFFFF, 1, kTileColour);
}

// 0x2C2A38: the handler of the machine's record, the drawing, and the frees when a handler says it is finished.
void machineTick(MenuKit& kit, NumberEditorWords& w, Animations& anims) {
  int result = 0;
  switch (w.handler) {
    case kHandlerFadeIn: {   // 0x2C25A0
      const int faded = kit.fadeInStep(kFadeIn);
      if (faded == 1) kit.word(word::kSubMode) = 1;
      result = faded == 1 ? 1 : 0;
      break;
    }
    case kHandlerEditor: result = editorStep(kit, w, anims); break;
    case kHandlerFadeOut: result = kit.fadeOutStep(kFadeOut) ? 2 : 0; break;   // 0x2C2948
    default: break;
  }
  draw(kit, w, anims);
  if ((result & 1) != 0) {
    ++w.handler;
  } else if ((result & 2) != 0) {
    for (int i = 0; i < kNumberAnimations; ++i) race::animationFree(kit, kAnimFree[i], kNumberFirstAnimation + i, anims.entry(kNumberFirstAnimation + i));
    w.step = kStepDone;
  }
}

}  // namespace

// 0x2C2AE8. The hint strip steps the animation table in the prelude (`0x2B6AC0`, not logged): the editor's five entries are this pool's, so they are advanced here first.
MenuResult stepNumberEditor(MenuKit& kit, std::size_t row) {
  FactoryPool pool = readPool<FactoryPool>(kit.state(), row);
  NumberEditorWords& w = pool.number;
  Animations anims(w);
  for (race::Animation& a : anims.a) race::animationAdvance(a);
  if (w.step == kStepNone) {
    setUp(kit, w, anims);
    w.step = kStepRunning;
  } else {
    machineTick(kit, w, anims);
    if (w.step == kStepDone) {
      kit.word(word::kState) = kStateMain;
      kit.word(word::kSubMode) = 0;
      hintSet(kit, kDoneHint, kHintFactory);
      w.step = kStepNone;
    }
  }
  anims.store(w);
  writePool(kit.state(), row, pool);
  return MenuResult{};
}

}  // namespace kamata::ui::menu::factory
