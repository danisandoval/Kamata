// The car page's drawing (`0x2B4458` from the label 0x2B48F4; docs/behaviour/menus/vs_state_05.md section 3): the model's load and the 3D scene, then the 2D pieces over it.
#include <bit>
#include <cstring>

#include "ui/menu/kit/ext/car_table.h"
#include "ui/menu/kit/ext/draw_primitives.h"
#include "ui/menu/kit/ext/runner_support.h"
#include "ui/menu/kit/ext/u1b_primitives.h"
#include "ui/menu/kit/ext/vs_panel.h"
#include "ui/menu/kit/ext/vs_frame_words.h"
#include "ui/menu/kit/ext/vs_player_area.h"
#include "ui/menu/kit/ext/vs_player_car_parts.h"
#include "ui/menu/kit/text_ref.h"

namespace kamata::ui::menu::kit::ext::vs::car_page {

namespace {

// ---- Sites (the jal's address plus 8, from the disassembly of 0x2B4458) -------------------------------------------------------------------------------------------------------------------------------------------
constexpr Site kModelLoad = 0x2B4954, kCarScene = 0x2B4A44, kCarPaint = 0x2B4A74;
constexpr FadeSites kArrowFadeA{0x2B4AAC, 0x2B4AD0, 0x2B4AE8}, kArrowFadeB{0x2B4AF4, 0x2B4B08, 0x2B4B20}, kArrowFadeC{0x2B4B2C, 0x2B4B40, 0x2B4B58};
constexpr Site kLeftColour = 0x2B4B6C, kLeftArrow = 0x2B4B84, kRightColour = 0x2B4B98, kRightArrow = 0x2B4BB0, kUpColour = 0x2B4BD4, kUpArrow = 0x2B4BEC, kDownColour = 0x2B4C00, kDownArrow = 0x2B4C18;
// A neighbour's name, its panel and the panel's packet (the next car's on the right, the previous car's on the left), and CHANGE COLOR's.
struct LabelSites {
  Site width, textColour, text, panelColour, panel, packet;
};
constexpr LabelSites kNextLabel{0x2B4C60, 0x2B4C7C, 0x2B4C94, 0x2B4C9C, 0x2B4CBC, 0x2B4CC4};
constexpr LabelSites kPreviousLabel{0x2B4CF0, 0x2B4D0C, 0x2B4D24, 0x2B4D2C, 0x2B4D4C, 0x2B4D54};
constexpr LabelSites kColourLabel{0x2B4DA8, 0x2B4DC4, 0x2B4DDC, 0x2B4DE4, 0x2B4E04, 0x2B4E0C};
constexpr Site kRestoreC = 0x2B4E18, kRestoreB = 0x2B4E24, kRestoreA = 0x2B4E30;
constexpr Site kOkWidth = 0x2B4E68, kOkColour = 0x2B4EB4, kOkText = 0x2B4ECC, kOkRestore = 0x2B4ED8;
constexpr FadeSites kOkFade{0x2B4E80, 0x2B4E94, 0x2B4EAC}, kUnderlineFade{0x2B4EE4, 0x2B4EF4, 0x2B4F0C};
constexpr Site kUnderlineGauge = 0x2B4F1C, kUnderlineColour = 0x2B4F30, kUnderline = 0x2B4F4C, kUnderlineEndColour = 0x2B4F54, kUnderlineEnd = 0x2B4F74, kUnderlineRestore = 0x2B4F80;
constexpr Site kMarkColour = 0x2B4F88, kMark = 0x2B4FA8;

// ---- The game's numbers -----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
constexpr std::uint32_t kTitle = 0x3347C8, kTitleDetail = 0x3347D0;   // "GARAGE" and the empty text
constexpr std::uint32_t kOkLabel = 0x3347D8;                         // "OK"
constexpr std::uint32_t kChangeColour = 0x32FF48;                    // "CHANGE COLOR", copied into the shared buffer
constexpr std::uint32_t kStartYaw = 0x333A3C, kYawWrap = 0x333A40, kYawTurn = 0x333A44;   // floats of the executable's small data
constexpr double kYawStep = 0.01;                                    // the turn a tick, added in double (`0x2D2DD0`, `0x2D11D8`, `0x2D1A70`)
constexpr int kScene = 0x48, kHeading = 0x24, kArrows = 0x36, kOk = 0x5A, kCounterMost = 0x6C;

// The player's colour set `group` as the host paints it (each swatch red | green << 8 | blue << 16), with the player's number and the load's column and row (the style and the wheel type).
void playerPaint(MenuKit& kit, Site site, const Pool& pool, std::uint32_t player, std::int32_t group, std::int32_t column, std::int32_t row) {
  std::uint32_t colours[4];
  for (std::uint32_t swatch = 0; swatch < 4; ++swatch) {
    const std::uint32_t at = areaAddress(player, area::kColours + area::kColourSetBytes * static_cast<std::uint32_t>(group) + area::kSwatchBytes * swatch);
    colours[swatch] = (wordAt(pool, at) & 0xFFu) | ((wordAt(pool, at + 4) & 0xFFu) << 8) | ((wordAt(pool, at + 8) & 0xFFu) << 16);
  }
  // [4] the player's number: `0x274240` paints the record's byte 0x83, which the VS page holds the player's number in while it loads (`vs_player_car.cpp`); [5] and [6] the load's style and wheel type.
  runner::sceneWords(kit, view::kindOf(view::MenuSceneKind::CarPaint), site,
                     {colours[0], colours[1], colours[2], colours[3], static_cast<std::uint32_t>(static_cast<std::int32_t>(areaByte(pool, player, player_byte::kNumber))),
                      static_cast<std::uint32_t>(column), static_cast<std::uint32_t>(row)});
}

// The model's load (`0x274240(model, column, row)`, polled), then the scene: the camera of the car's row, the car turning, its paint.
void drawScene(MenuKit& kit, Pool& pool, std::uint32_t player) {
  std::uint32_t& load = playerWord(pool, player_word::kModelLoad);
  const std::int32_t row = carouselCar(pool);
  const auto model = static_cast<std::int32_t>(car_table::modelOf(kit, static_cast<std::uint32_t>(row)));
  if (load == kLoading) {
    // The library's read inside the load (`0x22C730` through `0x222258`) keeps its pending count 1 until the tick the load answers.
    const bool done = kit.loader(kModelLoad, LoaderFn::ModelLoad, {model, signedWord(pool, player_word::kPaintColumn), signedWord(pool, player_word::kPaintRow), 0}) == 1;
    frameWord(pool, frame_word::kLibraryPending) = done ? 0u : 1u;
    markHeap(pool);   // the model takes its room from the heap
    if (done) {
      load = kShown;
      playerWord(pool, player_word::kYaw) = std::bit_cast<std::uint32_t>(kit.exeReal(kStartYaw));
    }
    return;
  }
  if (load != kShown) return;
  float yaw = static_cast<float>(static_cast<double>(std::bit_cast<float>(playerWord(pool, player_word::kYaw))) + kYawStep);
  if (kit.exeReal(kYawWrap) < yaw) yaw -= kit.exeReal(kYawTurn);
  playerWord(pool, player_word::kYaw) = std::bit_cast<std::uint32_t>(yaw);
  // 0x220E10 and 0x220ED0: the camera's matrices from the car row's camera row (the host finds it: `assets::vsCameraRowOfCar`); 0x26A8F8: the car (not logged: one scene request).
  runner::sceneWords(kit, view::kindOf(view::MenuSceneKind::VsCar), kCarScene, {static_cast<std::uint32_t>(row), playerWord(pool, player_word::kYaw), classCar(row) ? 1u : 0u});
  runner::sceneWords(kit, view::kindOf(view::MenuSceneKind::VsCarSet), runner::kSiteAddition,
                     {static_cast<std::uint32_t>(row), playerWord(pool, player_word::kPaintColumn), playerWord(pool, player_word::kPaintRow)});
  if (classCar(row)) playerPaint(kit, kCarPaint, pool, player, signedWord(pool, player_word::kColourGroup), signedWord(pool, player_word::kPaintColumn), signedWord(pool, player_word::kPaintRow));   // `0x22BE78(0, swatches)`
}

// A name or a label centred on `x` in font 5 at `y`, then its panel sprite (drawn at the sprite's own place) and the packet after it.
void drawLabel(MenuKit& kit, const LabelSites& s, std::uint32_t text, int x, int y, int panel) {
  const int width = kit.textWidth(s.width, 5, text);
  kit.text(s.text, 5, x - width / 2, y, text, kit.colour(s.textColour, 0xFB));
  kit.sprite(s.panel, panel, 0, 0, 0xFFFFFF, 1, kit.colour(s.panelColour, 0xFB));
  kit.directPacket(s.packet, 0x258350, {0x14, 0, 0, 0});
}

// The arrows, the neighbours' names, CHANGE COLOR and the bars.
void drawCarouselPieces(MenuKit& kit, Pool& pool, std::uint32_t player) {
  const int ticks = counter(pool) - kArrows;
  fadeIn(kit, kArrowFadeA, 2, 0xF0, ticks);
  fadeIn(kit, kArrowFadeB, 3, 0xF5, ticks);
  fadeIn(kit, kArrowFadeC, 4, 0xFB, ticks);
  const std::int32_t row = carouselCar(pool);
  arrow(kit, kLeftArrow, 0x2D, 0xE4, 10, 2, kit.colour(kLeftColour, arrowColour(pool, kArrowTimerLeft)));
  arrow(kit, kRightArrow, 0x251, 0xE4, 10, 3, kit.colour(kRightColour, arrowColour(pool, kArrowTimerRight)));
  if (classCar(row)) {
    arrow(kit, kUpArrow, 0xEB, 0x156, 10, 0, kit.colour(kUpColour, arrowColour(pool, kArrowTimerUp)));
    arrow(kit, kDownArrow, 0x195, 0x14F, 10, 1, kit.colour(kDownColour, arrowColour(pool, kArrowTimerDown)));
  }
  stepArrowTimers(pool);   // returns to 0x2B4C20
  const auto nameOf = [&kit](std::int32_t r) { return car_table::nameText(car_table::modelOf(kit, static_cast<std::uint32_t>(r))); };
  drawLabel(kit, kNextLabel, nameOf(nextCar(pool, player, row)), 0x217, 0xE0, 0xD0);
  drawLabel(kit, kPreviousLabel, nameOf(previousCar(pool, player, row)), 0x69, 0xE0, 0xCF);
  if (classCar(row)) drawLabel(kit, kColourLabel, u1b::bufferText(kit.context().frame, kChangeColour), 0x140, 0x14E, 0xD1);
  kit.colourRestore(kRestoreC, 4, 0xFB);
  kit.colourRestore(kRestoreB, 3, 0xF5);
  kit.colourRestore(kRestoreA, 2, 0xF0);
  drawCarBars(kit, row, kBarsFrameCar);
}

// OK, and its underline growing from the last move.
void drawOk(MenuKit& kit, Pool& pool) {
  const int width = kit.textWidth(kOkWidth, 8, exeText(kOkLabel));
  fadeIn(kit, kOkFade, 5, 0xF8, counter(pool) - kOk);
  kit.text(kOkText, 8, 0x46, 0x78, exeText(kOkLabel), kit.colour(kOkColour, 0xF8));
  kit.colourRestore(kOkRestore, 5, 0xF8);
  const int pulse = signedWord(pool, player_word::kPulse);
  fadeIn(kit, kUnderlineFade, 0, 0xFB, pulse);
  const int grown = truncated(kit.gauge(kUnderlineGauge, pulse, 0x12, width / 2));
  kit.spriteWidth(kUnderline, 0x54, 0x3B, 0x76, grown * 2 + 0xE, kit.colour(kUnderlineColour, 0xFB));
  kit.sprite(kUnderlineEnd, 0x58, grown * 2 + 0x47, 0x76, 0xFFFFFF, 1, kit.colour(kUnderlineEndColour, 0xFB));
  kit.colourRestore(kUnderlineRestore, 0, 0xFB);
  kit.sprite(kMark, 0x5F, 0x28, 0x79, 0xFFFFFF, 1, kit.colour(kMarkColour, 0xFB));
}

}  // namespace

void drawPage(MenuKit& kit, Pool& pool, std::uint32_t player) {
  slotPanel(kit, pool, kTitle, 0xFB, kTitleDetail, 0xFB);   // returns to 0x2B4908
  if (counter(pool) > kScene) drawScene(kit, pool, player);
  if (counter(pool) > kHeading) drawCarHeading(kit, pool, carouselCar(pool));
  if (counter(pool) > kArrows) drawCarouselPieces(kit, pool, player);
  if (counter(pool) > kOk) drawOk(kit, pool);
  stepCounter(pool, kCounterMost);
}

}  // namespace kamata::ui::menu::kit::ext::vs::car_page
