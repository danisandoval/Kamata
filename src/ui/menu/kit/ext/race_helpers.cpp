#include "ui/menu/kit/ext/race_helpers.h"

#include <cassert>
#include <cstring>

#include <algorithm>

#include "core/convert.h"
#include "core/race_mode.h"
#include "ui/menu/kit/ext/draw_primitives.h"
#include "ui/menu/kit/ext/runner_support.h"
#include "ui/menu/kit/ext/u1b_primitives.h"
#include "ui/menu/kit/text_ref.h"

namespace kamata::ui::menu::kit::ext::race {

view::MenuCall& helper(MenuKit& kit, Site site, std::uint32_t address, std::initializer_list<std::uint32_t> ints, std::initializer_list<float> floats) {
  view::MenuCall& call = kit.append(view::MenuPrimitive::DirectPacket, site, {address});
  std::size_t i = 1;
  for (const std::uint32_t v : ints) {
    assert(i < view::kMenuCallInts && "a race helper takes at most seven integer arguments");
    if (i >= view::kMenuCallInts) break;
    call.ints[i++] = v;
  }
  call.intCount = static_cast<std::uint8_t>(i);
  std::size_t f = 0;
  for (const float v : floats) {
    if (f >= view::kMenuCallFloats) break;
    std::memcpy(&call.floats[f++], &v, sizeof v);
  }
  call.floatCount = static_cast<std::uint8_t>(f);
  return call;
}

view::MenuCall& send(MenuKit& kit, Site site, std::uint32_t slot, std::uint32_t extra) {
  view::MenuCall& call = helper(kit, site, kSend, {slot});
  call.extra[0] = extra;
  return call;
}

void sendCourseName(MenuKit& kit, Site site) {
  send(kit, site, kSendCourse0 + 2 * 4, kit.state().race.course + 1);
}

std::uint32_t titlePlate(MenuKit& kit) {
  constexpr std::uint32_t kClassWord = 0x1E2D14A;
  return titlePlateOf(kit.state().outside[outside_word::kRaceMode], kit.record().difficulty, static_cast<std::int16_t>(runner::prefixHalf(kit, kClassWord)));
}

std::uint32_t titlePlateOf(std::uint32_t mode, std::int32_t difficulty, std::int32_t classId) {
  switch (mode) {   // `0x25AA78` state 5
    case 0: return static_cast<std::uint32_t>(difficulty * 5 + classId);
    case 1: return 0x10;
    case 2: return 0x11;
    case 3: return 0x14;
    case 4: return 0x13;
    case 5: return 0x15;
    case 6: return classId != 0 ? 0x17 : 0x16;
    case 7: return 0x12;
    default: return 0;
  }
}

namespace {
constexpr std::uint32_t kAnimSet = 1, kAnimRunning = 2, kAnimFinished = 4, kAnimReverse = 8;
constexpr std::uint32_t kHelperStart = 0x2B6678, kHelperRestart = 0x2B6720, kHelperStatus = 0x2B69E8, kHelperPosition = 0x2B6AA0, kHelperStep = 0x2B6AC0, kHelperRelease = 0x2C2FF8, kHelperFree = 0x2B66E8;
constexpr std::uint32_t asWord(std::int32_t v) { return static_cast<std::uint32_t>(v); }
}  // namespace

Animation animationOf(const std::uint32_t* w) {
  return Animation{w[0], static_cast<std::int32_t>(w[1]), static_cast<std::int32_t>(w[2]), static_cast<std::int32_t>(w[3]), static_cast<std::int32_t>(w[4]), static_cast<std::int32_t>(w[5])};
}

void storeAnimation(const Animation& a, std::uint32_t* w) {
  w[0] = a.flags;
  w[1] = asWord(a.position);
  w[2] = asWord(a.start);
  w[3] = asWord(a.step);
  w[4] = asWord(a.low);
  w[5] = asWord(a.high);
}

std::int32_t animationStart(MenuKit& kit, Site site, int index, Animation& a, std::int32_t start, std::int32_t low, std::int32_t high, std::int32_t step) {
  helper(kit, site, kHelperStart, {asWord(index), asWord(start), asWord(low), asWord(high), asWord(step)});
  if ((a.flags & kAnimSet) != 0 || !(low <= start && start <= high)) return -1;
  a.start = start;
  a.low = low;
  a.high = high;
  a.step = step;
  a.flags |= kAnimSet;
  return 0;
}

std::int32_t animationRestart(MenuKit& kit, Site site, int index, Animation& a) {
  helper(kit, site, kHelperRestart, {asWord(index)});
  if ((a.flags & kAnimSet) == 0) return -1;
  const std::uint32_t before = a.flags;
  a.flags &= ~kAnimFinished;
  if ((before & kAnimReverse) != 0) {
    a.step = -a.step;
    a.start = (a.high - a.start) + a.low;
    a.flags &= ~kAnimReverse;
  }
  a.flags |= kAnimRunning;
  a.position = a.start;
  return 0;
}

std::int32_t animationStatus(MenuKit& kit, Site site, int index, const Animation& a) {
  helper(kit, site, kHelperStatus, {asWord(index)});
  if ((a.flags & kAnimFinished) != 0) return 2;
  if ((a.flags & kAnimRunning) != 0) return 1;
  return (a.flags & kAnimSet) != 0 ? 0 : -1;
}

std::int32_t animationPosition(MenuKit& kit, Site site, int index, const Animation& a) {
  helper(kit, site, kHelperPosition, {asWord(index)});
  return a.position;
}

void animationStep(MenuKit& kit, Site site, Animation& a) {
  helper(kit, site, kHelperStep, {});
  animationAdvance(a);
  kit.hintStripTableStep();   // the step is the whole table's: the strip's entry 0 runs with it (walk W64)
}

std::int32_t animationFree(MenuKit& kit, Site site, int index, Animation& a) {
  helper(kit, site, kHelperFree, {asWord(index)});
  if ((a.flags & kAnimSet) == 0) return -1;
  a.flags = 0;
  return 0;
}

namespace {
// The reversal both direction helpers make: the step negated and the start mirrored in the range.
void reverseRun(Animation& a) {
  a.step = -a.step;
  a.start = (a.high - a.start) + a.low;
}
// A run starts from its start word when it is not running yet; the finished bit is cleared.
void runFromStart(Animation& a) {
  if ((a.flags & kAnimRunning) == 0) {
    a.flags |= kAnimRunning;
    a.position = a.start;
  }
  a.flags &= ~kAnimFinished;
}
}  // namespace

std::int32_t animationRunBackward(MenuKit& kit, Site site, int index, Animation& a) {
  helper(kit, site, 0x2B68A0, {asWord(index)});
  if ((a.flags & kAnimSet) == 0) return -1;
  if ((a.flags & kAnimReverse) == 0) {
    reverseRun(a);
    a.flags |= kAnimReverse;
  }
  runFromStart(a);
  return 0;
}

std::int32_t animationRunForward(MenuKit& kit, Site site, int index, Animation& a) {
  helper(kit, site, 0x2B67D8, {asWord(index)});
  if ((a.flags & kAnimSet) == 0) return -1;
  if ((a.flags & kAnimReverse) != 0) {
    reverseRun(a);
    a.flags &= ~kAnimReverse;
  }
  runFromStart(a);
  return 0;
}

void animationStop(MenuKit& kit, Site site, int index, Animation& a) {
  helper(kit, site, 0x2B6960, {asWord(index)});
  const std::uint32_t reversed = a.flags & kAnimReverse;
  a.flags &= ~kAnimRunning;
  if (reversed != 0) {
    a.flags = reversed;   // the game's `*entry = flags & 8`: only the reverse bit stays
    reverseRun(a);
  }
  a.flags &= ~kAnimFinished;
}

void animationAdvance(Animation& a) {
  if ((a.flags & kAnimSet) == 0 || (a.flags & kAnimRunning) == 0) return;
  a.position += a.step;
  if (a.position >= a.low && a.position <= a.high) return;
  const std::uint32_t before = a.flags;
  a.flags = before & ~kAnimRunning;
  if ((before & kAnimReverse) == 0) {
    a.flags = (before & ~kAnimRunning) | kAnimFinished;
  } else {
    a.flags = before & ~(kAnimRunning | kAnimReverse);
    a.step = -a.step;
    a.start = (a.high - a.start) + a.low;   // the start of the next run (word +8), not the position (as the strip's own step: hint_strip.cpp)
  }
}

std::int32_t animationRelease(MenuKit& kit, Site site, Animation& a) {
  helper(kit, site, kHelperRelease, {});
  if ((a.flags & kAnimSet) == 0) return -1;
  a.flags = 0;
  return 0;
}

namespace {
// `(char)` of a fade amount: the game's byte (sign extended) of an int.
std::int32_t signedByte(std::int32_t v) { return static_cast<std::int8_t>(v & 0xFF); }
}  // namespace

void lapList(MenuKit& kit, Animation& animation) {
  const RaceFacts& race = kit.state().race;
  const std::int32_t lapCount = static_cast<std::int32_t>(race.lapCount);
  const std::int32_t status = animationStatus(kit, 0x2C2BBC, 5, animation);
  std::int32_t pos = status != 0 ? animationPosition(kit, 0x2C2BE4, 5, animation) : 0;
  if (kit.state().outside[outside_word::kRaceMode] == static_cast<std::uint32_t>(core::word(core::RaceMode::NinetyNineTrial))) {   // the 99 Trial: no lap rows, the count of runs (0x330400) fades out with the animation
    pos = std::min<std::int32_t>(pos, 0x3C);
    const std::int32_t runs = std::max<std::int32_t>(static_cast<std::int32_t>(race.altRecordCount) - 1, 0);
    const std::uint32_t text = ext::u1b::bufferText(kit.context().frame, 0x330400, {ext::u1b::FormatArg::number(runs)});
    kit.textFaded(0x2C2FC0, 0x13, 0x118, 0xEA, text, 0xEB, signedByte(0x7F - (pos * 0x7F) / 0x3C));
    animationStep(kit, 0x2C2FC8, animation);
    return;
  }
  std::int32_t top = 0xEA;
  if (lapCount != 1) top = lapCount == 2 ? 0xE2 : 0xDA;
  if (3 < lapCount) {
    if ((lapCount - 3) * 0x1E + 0x78 < pos) top -= (lapCount - 3) * 0x10;
    else if (0x78 < pos) top -= ((pos - 0x78) * 0x10) / 0x1E;
  }
  const std::int32_t records = static_cast<std::int32_t>(race.lapRecordCount);
  for (std::int32_t row = 0; row < lapCount;) {
    kit.colourSave(0x2C2CA0, 0, 0xEB);
    if (row < 3) {
      if (pos <= row * 10 + 10) {
        if (row * 10 < pos) kit.colourFade(0x2C2D58, 0xEB, signedByte(0x7F - ((pos - row * 10) * 0x7F) / 10));
        else kit.colourFade(0x2C2CE8, 0xEB, 0x7F);
      }
    } else if (pos <= (row - 2) * 0x1E + 0x78) {
      if ((row - 3) * 0x1E + 0x78 < pos) kit.colourFade(0x2C2D58, 0xEB, signedByte(0x7F - ((pos - 0x78 - (row - 3) * 0x1E) * 0x7F) / 0x1E));
      else kit.colourFade(0x2C2D6C, 0xEB, 0x7F);   // sites of the branches no walk reaches are the returns of the jals in the disassembly (0x2C2D64, 0x2C2DA0, 0x2C2DEC, 0x2C2EFC, 0x2C2F18, each plus 8)
    }
    const std::int32_t next = row + 1;
    if (row < lapCount - 3) {
      if (next * 0x1E + 0x78 < pos) kit.colourFade(0x2C2DA8, 0xEB, 0x7F);
      else if (row * 0x1E + 0x78 < pos) kit.colourFade(0x2C2DF4, 0xEB, signedByte(((pos - 0x78 - row * 0x1E) * 0x7F) / 0x1E));
    }
    const std::int32_t y = top + row * 0x10;
    if (row < records - 1) {
      const std::size_t index = std::min<std::size_t>(static_cast<std::size_t>(row), race.lapTimes.size() - 1);   // the host lends the counts: never index past the block
      const std::int32_t time = static_cast<std::int32_t>(race.lapTimes[index]);
      const std::int32_t seconds = time / 1000;
      const std::uint32_t text = ext::u1b::bufferText(kit.context().frame, 0x3303E0,
                                                      {ext::u1b::FormatArg::number(next), ext::u1b::FormatArg::number(seconds / 0x3C), ext::u1b::FormatArg::number(seconds % 0x3C), ext::u1b::FormatArg::number(time % 1000)});
      const std::uint32_t colour = kit.colour(0x2C2F04, 0xEB);
      kit.text(0x2C2F20, 0x12, 0xFA, y, text, colour);
    } else {
      const std::uint32_t text = ext::u1b::bufferText(kit.context().frame, 0x3303C8, {ext::u1b::FormatArg::number(next)});
      kit.text(0x2C2E58, 0x12, 0xFA, y, text, kit.colour(0x2C2E3C, 0xEB));
      if (row == records - 1 || (records == 0 && row == 0)) kit.text(0x2C2EA0, 0x11, 400, y, exeText(0x3349E0), kit.colour(0x2C2E84, 0xEB));
    }
    kit.colourRestore(0x2C2F2C, 0, 0xEB);
    row = next;
  }
  animationStep(kit, 0x2C2FC8, animation);
}

namespace {
constexpr std::uint32_t kHelperLeaveText = 0x25C7E8, kHelperReset = 0x29A370, kHelperLetter = 0x258CD8;
std::int32_t f2i(float v) { return core::softFloatToInt32(v); }
std::int32_t byteArg(std::int32_t v) { return v & 0xFF; }
}  // namespace

void leaveText(MenuKit& kit, Site callSite, int c, std::uint32_t lettersModel, std::uint32_t rectAddress) {
  helper(kit, callSite, kHelperLeaveText, {asWord(c)});
  if (c == 1) {
    helper(kit, 0x25C838, kHelperReset, {});
    if (kit.sound(0x25C840, SoundFn::MusicQuery, {}) != 0x16) kit.sound(0x25C858, SoundFn::MusicStart, {0x16, 0});
  }
  const int dim = f2i(kit.gauge(0x25C86C, c - 400, 0x3C, 0x7F));
  kit.fill(0x25C8B0, rectAddress, 0, 0, 0x280, 0x1C0, asWord(dim << 24), 0xFFFFFF, 1);
  const std::uint32_t retired = exeText(0x32BCB0);
  const int width = kit.textWidth(0x25C8C4, 5, retired);
  const std::uint32_t retiredColour = kit.colour(0x25C8DC, 0xEB);
  kit.text(0x25C8F4, 0x11, 0x140 - width / 2, 0xB2, retired, retiredColour);
  kit.colourSave(0x25C900, 0, 0xE3);
  kit.colourFade(0x25C928, 0xE3, byteArg(f2i(127.0f - kit.gauge(0x25C910, c, 0x3C, 0x7F))));
  const int half = f2i(kit.gauge(0x25C938, c, 0x3C, 0xA0));
  {
    const std::uint32_t a = kit.colour(0x25C94C, 0xE3), b = kit.colour(0x25C95C, 0xE3);
    gradientLine(kit, 0x25C980, 0x140 - half, 0xE2, half + 0x140, 0xE2, a, b, 0xFFFFFF);
  }
  kit.colourRestore(0x25C98C, 0, 0xE3);
  const auto line = [&](std::uint32_t text, int delay, int y, Site widthSite, Site saveSite, Site gaugeSite, Site fadeSite, Site colourSite, Site textSite, Site restoreSite) {
    const int w = kit.textWidth(widthSite, 5, exeText(text));
    kit.colourSave(saveSite, 0, 0xEB);
    kit.colourFade(fadeSite, 0xEB, byteArg(f2i(127.0f - kit.gauge(gaugeSite, c - delay, 0x3C, 0x7F))));
    const std::uint32_t colour = kit.colour(colourSite, 0xEB);
    kit.text(textSite, 0x11, 0x140 - w / 2, y, exeText(text), colour);
    kit.colourRestore(restoreSite, 0, 0xEB);
  };
  line(0x333DF8, 200, 0xF0, 0x25C9A0, 0x25C9BC, 0x25C9CC, 0x25C9E4, 0x25C9EC, 0x25CA04, 0x25CA10);
  line(0x32BCC8, 0xDC, 0x100, 0x25CA24, 0x25CA40, 0x25CA50, 0x25CA68, 0x25CA70, 0x25CA88, 0x25CA94);
  if (0 <= c - 0x32) {   // the text (0x32BCE0) typed in, a letter every 12 ticks, each letter turning in for 12
    std::uint32_t length = 0;
    while (kit.exeByte(0x32BCE0 + length) != 0) ++length;
    const std::uint32_t shown = std::min<std::uint32_t>(length, asWord((c - 0x32) / 0xC));
    kit.colourSave(0x25CAE0, 0, 0xE3);
    for (std::uint32_t i = 0; i < shown; ++i) {
      const std::uint32_t ch = kit.exeByte(0x32BCE0 + i);
      int age = c - (static_cast<int>(i + 1) * 0xC + 0x32);
      if (0xC < age) age = 0xC;
      if (ch != 0x20) {
        kit.colourFade(0x25CB4C, 0xE3, static_cast<std::int8_t>(age * -0xC + 0x7F));   // the game's `(char)`: negative once the letter is fully in
        helper(kit, 0x25CBB4, kHelperLetter, {lettersModel, ch - 0x21, 0xA300});
        helper(kit, 0x25CBD8, kHelperLetter, {lettersModel, ch - 0x21, 0xA300});
      }
      kit.colourRestore(0x25CC70, 0, 0xE3);
    }
  }
}

}  // namespace kamata::ui::menu::kit::ext::race
