#include "render/menu/menu_layer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <optional>

#include "core/trig.h"
#include "render/menu/menu_colour.h"
#include "render/menu/menu_ending_cards.h"
#include "render/menu/menu_race_helpers.h"
#include "view/ending_helpers.h"
#include "view/ending_roll.h"
#include "view/menu_colour_table.h"
#include "view/menu_scene_kinds.h"

namespace kamata::render::menu {
namespace {

using view::MenuCall;
using view::MenuPrimitive;

// A float a call carries as its bits (the letters' pose in `extra`).
float floatOf(std::uint32_t bits) {
  float f;
  std::memcpy(&f, &bits, sizeof f);
  return f;
}
// The 3D letters' cursor constants [observed @ 0x259420]: the step is `(advance + advance + constant) * scale / 32`.
constexpr float kLetterAdvanceConstant = 180.0f, kLetterFontFourConstant = 18.0f;
static_assert(600.0f - 30.0f < kStretchWidth - 1.0f, "the information line's extent must stay below a stretched piece's width");
constexpr float kInfoTextLeft = 30.0f, kInfoTextRight = 600.0f;   // the information box's text area: the line starts at x 30 and wraps before the right edge; narrower than a stretched piece (`kStretchWidth`) on purpose
constexpr float kLetterCentringConstant = 90.0f;  // the centring routine's own constant [observed @ 0x2596B8]

// The depth of a race-side frame's fills and its sound page's panel (K8 R6, D1707): under every helper's piece. The stock frames show it (t-4800: the R in its disc and the ring over the retire fade's wash and dim
// fills; t-3760: the labels over the list's dim fill; t-4000: the bars and labels over the blue panel), though the packets give the fills and the panel the nearest depth.
constexpr std::uint32_t kRaceUnderDepth = 2;
// K8 G1: the garage's selection bar. Its packet writes Z 0, yet the stock frames (W15, t-2300) show it over the backdrop `0x262298` (drawn after it, its sprites at the nearest depth) and under the hint's text
// (drawn before it): the nearest depth too, so the call order decides. [ours, from the pictures]
constexpr std::uint32_t kGarageBarDepth = 0xFFFFFF;
constexpr std::uint32_t kSpriteCellDepth = 0xFFFFFF;   // `0x24C208`'s packet writes no depth of its own: drawn in call order with the sprites at the front
// The lattice's tint: a colour word's bytes with 0x80 as full strength (`colourOf`, menu_colour.h).
constexpr float kFull = 128.0f;

// The text primitives take their coordinates as 16-bit shorts: a register's upper half is not an argument.
float shortOf(std::uint32_t word) { return static_cast<float>(static_cast<std::int16_t>(word & 0xFFFF)); }

// The font numbers from 101 up (the routine tests `< 0x65`) name their descriptor less 100 and give the position in the chip's fixed point (x in sixteenths, y in eighths) [observed @ 0x250458].
constexpr std::uint32_t kFirstFixedPointFont = 101, kFixedPointOffset = 100;
// Where a newline sends the cursor: x `0x7240` in the routine's own units, which is 100 pixels in both forms ((0x7240 - 0x6C0 * 16) / 16 and (0x7240 - 0x6C00) / 16) [observed @ 0x250458].
constexpr float kNewlineX = 100.0f;
// The depth of a glyph's vertices: a constant of the routine (`0xFFFFFF`, the nearest) [observed @ 0x250458].
// K8 U5: the factory's own packets (`PosedGlyph`, `FlatQuad`, `FlatDisc`: what the number editor and the RGB page write and kick themselves) take this depth too and are ordered as the calls are, each in the
// place its request names (the calls made before it): so the editor's ground covers the tiles drawn after it and lies under the scan lines drawn before it, as the tiled backdrop `0x290350`'s wash does
// [observed: the oracle's frames of W5e].
constexpr std::uint32_t kTextDepth = 0xFFFFFF;
// A line is drawn on one line of a field, which is two lines of the frame down, and one pixel across.
constexpr float kLineDown = 2.0f, kLineAcross = 1.0f;
// The dot lattice: the most columns it adds on the left to fill a wide layer, and the largest coordinate a vertex may have (a cell past it is not drawn).
constexpr float kLatticeLargestCoordinate = 1.0e6f;
constexpr int kMaxExtraColumns = 40;
constexpr std::uint8_t kNarrowToggle = 7, kNewline = 10;
// Where the opening's captions begin: the cursor sits here while no text has been drawn on its line [observed @ 0x24A388: the pen starts at x 13].
constexpr float kIntroCursorHome = 13.0f;
// The key tag of the opening's pieces (a model's key is its request's site << 16 | index, a site being below 2^24: bits 32 and up are free), so they never collide with a mesh's [ours].
constexpr std::uint64_t kIntroKeyTag = std::uint64_t{0x7F} << 32;
constexpr std::uint8_t kFirstCharacter = 0x20;
// A glyph's width in narrow mode steps the cursor by the cell less this.
constexpr int kNarrowTrim = 4;

// The colour table's save slots (`0x1D6AC00` to `0x1D6AC2C`, the kit's `kColourSlots`; render does not include the kit).
constexpr std::size_t kColourSaveSlots = 11;

// `0x2596B8(string, font)`: minus half of the string's width at `scale`: the sum over the characters after the first and then the terminator of `(advance + 90) * scale / 16` [observed @ 0x2596B8]; a character
// the advance table has no entry for adds nothing.
float letterCentring(const MenuLetterFontArt& font, const std::string& text, float scale) {
  float width = 0.0f;
  for (std::size_t i = 1; i < text.size(); ++i) {
    const unsigned char ch = static_cast<unsigned char>(text[i]);
    if (ch >= 0x20 && ch <= 0x7E) width += (font.advance[ch - 0x20] + kLetterCentringConstant) * scale / 16.0f;
  }
  if (!text.empty()) width += (font.terminatorAdvance + kLetterCentringConstant) * scale / 16.0f;
  return -width * 0.5f;
}

// Builds one layer; each draw call adds a piece.
class Builder {
 public:
  Builder(const view::MenuCallFrame& frame, const MenuLayerArt& art, const MenuTextLookup& text, MenuLayerResult& out, const LatticeWords* lattice, float width, CourseCardViewMemo* courseCardMemo,
          const MenuFigureShape* figure)
      : frame_(frame), art_(art), lookup_(text), out_(out), lattice_(lattice), courseCardMemo_(courseCardMemo), figure_(figure), width_(width), intro_(hasIntro(frame)), packets_(packetsOf(frame)), raceFrame_(art.race.enabled && hasRaceHelpers(frame)),
        exact_(((raceFrame_ || !art.backdropSlots.empty()) && std::any_of(frame.calls.begin(), frame.calls.end(), isRaceSend)) ||
               std::any_of(frame.calls.begin(), frame.calls.end(), [&](const MenuCall& c) { return playerUploadOf(c).has_value(); })),   // K8 music player: its writer sends, on a race-side page only
        letterColours_(art.letters.colours) {
    if (exact_) batchesOf(frame);
    // The words past the table (view::menu_colour): unknown (0, transparent) until a fade of the frame carries one (playtest 3.1).
    constexpr std::size_t kWords = view::menu_colour::kEntries + view::menu_colour::kPastTable;
    if (letterColours_.size() < kWords) letterColours_.resize(kWords, 0u);
  }

  // Whether a frame drawn with race art is a race-side screen's: it holds a drawing helper call. (Without race art no frame is: the front end records some of the same addresses its own way, e.g. the car select's
  // fills as `0x21E968` packets with their values in `extra`.)
  static bool hasRaceHelpers(const view::MenuCallFrame& frame) {
    return std::any_of(frame.calls.begin(), frame.calls.end(), [](const MenuCall& c) {
      if (c.primitive != MenuPrimitive::DirectPacket || writerUploadOf(c).has_value()) return false;   // (the packet writer: the menus' own pages send it too)
      const RaceHelperKind kind = raceHelperKind(c.ints[0]);
      return kind == RaceHelperKind::Drawing || kind == RaceHelperKind::Letter || kind == RaceHelperKind::Switch;
    });
  }

  static bool hasIntro(const view::MenuCallFrame& frame) {
    return std::any_of(frame.scenes.begin(), frame.scenes.end(), [](const view::MenuSceneRequest& r) { return r.kind == view::kindOf(view::MenuSceneKind::IntroLayers); });
  }

  void call(const MenuCall& c, std::uint32_t index) {
    callIndex_ = index;
    chainPlace_ = 2 * index + 1;
    switch (c.primitive) {
      case MenuPrimitive::Sprite: sprite(c); break;
      case MenuPrimitive::SpriteWidth: pendingWidth_ = {c.ints[0], static_cast<std::int32_t>(static_cast<std::int16_t>(c.ints[3] & 0xFFFF))}; break;
      case MenuPrimitive::Text: textRun(c); break;
      case MenuPrimitive::Fill: fill(c); break;
      case MenuPrimitive::GradientLine:
      case MenuPrimitive::LinePacket: line(c); break;   // the scan-line packet writer `0x275DB0`: the main menu's background is 224 of them, depth 1, so behind everything else
      case MenuPrimitive::DrawState: break;   // 0x258080 writes the chip's TEST register; the order of the pieces does not depend on it (`orderByDepth`)
      case MenuPrimitive::ColourSave:
      case MenuPrimitive::ColourRestore:
      case MenuPrimitive::ColourFade: colourCall(c); break;
      case MenuPrimitive::ColourFetch:
        if (c.ints[0] < letterColours_.size()) fetched_[c.ints[0]] = letterColours_[c.ints[0]];
        break;
      case MenuPrimitive::DotLattice: dotLattice(c); break;
      case MenuPrimitive::Letters3d:
      case MenuPrimitive::LetterGlyph: letters(c); break;
      case MenuPrimitive::InfoGlyph: infoGlyph(c); break;
      case MenuPrimitive::Unnamed274810: arrow(c); break;
      case MenuPrimitive::DirectPacket:
        if (c.ints[0] == view::garage_bar_packet::kKind) garageBar(c);
        else if (c.ints[0] == view::page_fill_packet::kKind) pageFill(c);
        else if (c.ints[0] == view::sprite_cell_packet::kKind) spriteCell(c);
        else if (c.ints[0] == view::course_setup_packet::kKind) courseSetup_ = true;   // the trail's reset; the display it clears is the card's own fill
        else if (c.ints[0] == view::ending_helpers::kEndingPictureHelper) endingPictureCall(c);
        else if (c.ints[0] == view::ending_helpers::kEndingBarsHelper || c.ints[0] == view::ending_helpers::kEndingWideBarsHelper) endingBarsCall(c);
        else if (view::ending_helpers::isParentHelper(c.ints[0])) break;   // the ending's cards and roll: the helpers they call draw
        else if (view::ending_helpers::isCardHelper(c.ints[0])) endingCardCall(c);
        else raceHelper(c);
        break;
      default: break;   // the rest draws nothing of its own (or draws through the calls it makes)
    }
  }

  // The scene requests the builder draws (the others are the host's: the pictures, the 3D scenes). They have no place in the call list, so they are built after the calls; their pieces take the place in the
  // chain the request was made at (`MenuPiece::chain`).
  void scene(const view::MenuSceneRequest& request) {
    chainPlace_ = 2 * request.callsBefore;
    if (request.kind == view::kindOf(view::MenuSceneKind::ClassMesh)) mesh(request);
    if (request.kind == view::kindOf(view::MenuSceneKind::CourseCamera)) courseCard(request);
    if (request.kind == view::kindOf(view::MenuSceneKind::CourseLetters)) courseLetters(request);
    if (request.kind == view::kindOf(view::MenuSceneKind::IntroLayers)) intro(request);
    if (request.kind == view::kindOf(view::MenuSceneKind::Silhouette)) silhouette(request);
    if (request.kind == view::kindOf(view::MenuSceneKind::RaceLetter) || request.kind == view::kindOf(view::MenuSceneKind::RaceStrip) || request.kind == view::kindOf(view::MenuSceneKind::RaceTriangle)) raceScene(request);
    if (request.kind == view::kindOf(view::MenuSceneKind::PosedGlyph)) posedGlyph(request);
    if (request.kind == view::kindOf(view::MenuSceneKind::FlatQuad)) flatQuad(request);
    if (request.kind == view::kindOf(view::MenuSceneKind::FlatDisc)) flatDisc(request);
  }

  // After the calls and the requests: a 3D letter call with no drawn request of its site (none, or a glyph the art lacks) is a helper not drawn; a direct packet the builder does not know is not drawn, except one
  // a `RaceStrip` or `RaceTriangle` request of its site drew (the request is that packet's picture: the sound page's panel, the retire page's arrows). Paired by site, one request for one call.
  void close() {
    const auto unpaired = [](const std::vector<std::uint32_t>& calls, std::vector<std::uint32_t> drawn) {
      std::size_t left = 0;
      for (const std::uint32_t site : calls) {
        const auto at = std::find(drawn.begin(), drawn.end(), site);
        if (at == drawn.end()) ++left;
        else drawn.erase(at);
      }
      return left;
    };
    const std::size_t notDrawn = unpaired(letterCallSites_, drawnLetterSites_) + unpaired(unknownSites_, drawnPacketSites_);
    if (notDrawn > 0) out_.stats.notDrawn[static_cast<std::uint8_t>(MenuPrimitive::DirectPacket)] += notDrawn;
    out_.trail.reset = courseSetup_;   // a set-up tick draws no view (the card's view starts at its counter's 0x1CD), but the buffers are cleared
    out_.trail.width = width_;
  }

 private:
  // K8 R7 (docs/status/k8/r7.md 2): a frame that records its sends is cut into batches at each switch and send; each batch has the upload of the call that closes it, the batch after the last none.
  void batchesOf(const view::MenuCallFrame& frame) {
    batchOf_.assign(frame.calls.size(), 0);
    for (std::size_t i = 0; i < frame.calls.size(); ++i) {
      batchOf_[i] = static_cast<std::uint32_t>(uploads_.size());
      if (const auto u = raceUploadOf(frame.calls[i])) uploads_.push_back(*u);
      else if (const auto w = playerUploadOf(frame.calls[i])) uploads_.push_back(*w);   // (the menus' own pages: `MenuLayers`' residency)
    }
    uploads_.push_back(kRaceUploadNone);
  }

  // K8 music player: the writer's send of one of the player's files (`MenuRaceArt::writerFirstSlot` on) on a race-side page with the player's rows; nothing for any other call, so a race-side frame that sends
  // another slot (or a frame drawn without the player's art) batches as before.
  std::optional<std::uint32_t> playerUploadOf(const MenuCall& c) const {
    if (!raceFrame_ || art_.race.writerBoxRows.empty()) return std::nullopt;
    const auto w = writerUploadOf(c);
    if (!w) return std::nullopt;
    const std::uint32_t slot = *w & ~kRaceUploadKind;
    return slot >= art_.race.writerFirstSlot && slot - art_.race.writerFirstSlot < kRaceWriterFiles ? w : std::nullopt;
  }

  // What the chip holds for a picture of the call being drawn, in an exact frame: the upload of the call's batch, then those of the batches before it in the frame, then those after it (sent in the previous frame),
  // the first of which `pick` finds a picture in; `fallback` (what the menus left in the chip) when none does.
  template <class Pick>
  TextureId resident(Pick pick, TextureId fallback) const {
    if (callIndex_ >= batchOf_.size()) return fallback;
    const std::size_t n = uploads_.size(), first = batchOf_[callIndex_];
    for (std::size_t k = 0; k < n; ++k) {
      const std::uint32_t u = uploads_[(first + n - k) % n];
      if (u == kRaceUploadNone) continue;
      if (const TextureId t = pick(u); t != kNoTexture) return t;
    }
    return fallback;
  }

  // A menus' sprite's picture in an exact frame (the course's picture for the course sprite after its course file's upload).
  TextureId raceSprite(std::uint32_t id, TextureId fallback) const {
    const MenuRaceArt& race = art_.race;
    return resident(
        [&](std::uint32_t u) {
          if (u < kRacePackets) return id < race.menuSprites.size() ? race.menuSprites[id][u] : kNoTexture;
          if (u == kRaceUploadMenus) return id < race.infoSheetSprites.size() ? race.infoSheetSprites[id] : kNoTexture;
          if ((u & kRaceUploadKind) == kRaceUploadCourseName && id == race.courseNameSprite) {
            const std::uint32_t course = u & ~kRaceUploadKind;
            return course < race.courseNames.size() ? race.courseNames[course] : kNoTexture;
          }
          if ((u & kRaceUploadKind) == kRaceUploadSlot) {
            const std::uint32_t slot = u & ~kRaceUploadKind;
            if (slot >= kCourseSlotFirst && slot < kCourseSlotFirst + kCourseSlotCount) {   // the race's course file (a race-side page)
              const std::uint32_t course = slot - kCourseSlotFirst;
              if (race.courseSprite != ~0u && id == race.courseSprite + course && course < race.courses.size()) return race.courses[course];
            }
            if (slot < kMenuSlots && id < art_.backdropSlots.size()) return art_.backdropSlots[id][slot];   // the menus' backdrops (a menus' page)
          }
          return kNoTexture;
        },
        fallback);
  }

  // The packet each call's batch is uploaded with (docs/status/k8/r6.md 1): the one the next `0x2583A0(n)` of the frame names, `kRaceDefaultPacket` after the last.
  static std::vector<std::uint32_t> packetsOf(const view::MenuCallFrame& frame) {
    std::vector<std::uint32_t> packets(frame.calls.size(), kRaceDefaultPacket);
    std::uint32_t next = kRaceDefaultPacket;
    for (std::size_t i = frame.calls.size(); i-- > 0;) {
      if (const auto p = racePacketOf(frame.calls[i])) next = *p;
      packets[i] = next;
    }
    return packets;
  }

  // A direct packet: a race-side helper (`menu_race_helpers.h`) is drawn, counted as state or as no drawing, or counted as not drawn.
  void raceHelper(const MenuCall& c) {
    if (!art_.race.enabled) {   // not a race-side screen's layers: a direct packet is not drawn, as before the race helpers, except a helper drawn by its call alone (K8 F1: the sound page's bars)
      RaceDraw draw;
      if (!raceHelperDrawsOnMenuLayer(c.ints[0]) || !drawRaceHelper(c, art_.race, kRaceDefaultPacket, std::string(), draw)) {
        ++out_.stats.notDrawn[static_cast<std::uint8_t>(c.primitive)];
        return;
      }
      // [ours] (D1885) the bars keep their distance to the left edge with their row's mark and label (Left, as the rule makes those): by the rule alone a short bar far from its label was its own cluster
      // and centred, a long one or one touching its label left, so the rows' bars split apart on a layer wider than 640 (and 640 x 448 output is 686 wide).
      if (draw.anchor == view::MenuAnchor::Default) draw.anchor = view::MenuAnchor::Left;   // the oval places itself (Centre)
      addRaceDraw(draw, c);
      return;
    }
    switch (raceHelperKind(c.ints[0])) {
      case RaceHelperKind::Drawing: {
        RaceDraw draw;
        const std::string text = c.extra[0] != 0 ? textOf(c.extra[0]) : std::string();   // the text helper's string (kit data: the trace holds only the pointer)
        const std::uint32_t packet = exact_ ? uploads_[batchOf_[callIndex_]] : packets_[callIndex_];   // an exact frame: its batch's own upload (none after the last send)
        if (!drawRaceHelper(c, art_.race, packet, text, draw)) {
          ++out_.stats.notDrawn[static_cast<std::uint8_t>(c.primitive)];
          return;
        }
        addRaceDraw(draw, c);   // a helper that places itself (K8 R7: the oval) carries its anchor in `draw`
        return;
      }
      case RaceHelperKind::Letter: letterCallSites_.push_back(c.site); return;
      case RaceHelperKind::Switch:
      case RaceHelperKind::StateOnly: ++out_.stats.helpersStateOnly; return;
      case RaceHelperKind::NotDrawing: ++out_.stats.helpersNotDrawing; return;
      case RaceHelperKind::Unknown: unknownSites_.push_back(c.site); return;
    }
  }

  void raceScene(const view::MenuSceneRequest& request) {
    if (!art_.race.enabled) return;
    RaceDraw draw;
    const bool letter = request.kind == view::kindOf(view::MenuSceneKind::RaceLetter), strip = request.kind == view::kindOf(view::MenuSceneKind::RaceStrip);
    const bool triangle = request.kind == view::kindOf(view::MenuSceneKind::RaceTriangle);
    const bool drawn = letter ? drawRaceLetter(request, art_.race, draw) : strip ? drawRaceStrip(request, draw) : triangle && drawRaceTriangle(request, draw);
    if (!drawn) return;   // counted by `close`: the letter's call, or the strip's or triangle's packet, stays not drawn
    (letter ? drawnLetterSites_ : drawnPacketSites_).push_back(request.site);
    if (strip) draw.depth = kRaceUnderDepth;   // the sound page's panel lies under the page, as the race frames' fills do (`kRaceUnderDepth`); the arrows keep their packet's depth, over the page's fills
    callIndex_ = kNoMenuCall;
    modelKey_ = kMenuModelKeyBase | (static_cast<std::uint64_t>(request.site) << 16) | request.index;
    addRaceDraw(draw, MenuCall{});
  }

  // K8, the ending (render/menu/menu_ending_layer.h): a picture of the staff roll (`0x238578`, the game slot its picture is in in `extra[1]`), at the back of the screen, and the letterbox bars over everything (the roll's names slide
  // under their gradients: the game links the bars into the ordering table's slot after the names). A picture with no alpha draws nothing and is not a miss; one the art lacks is counted.
  void endingPictureCall(const MenuCall& c) {
    constexpr std::uint32_t kPictureDepth = 1;
    const std::uint32_t alpha = c.ints[1];
    const std::optional<Quad2d> quad = endingPicture(c.extra[view::ending_helpers::kSlotExtra], alpha, c.ints[3], c.ints[4], c.floatCount > 0 ? floatOf(c.floats[0]) : 1.0f, art_.ending);
    if (!quad) {
      if (view::ending_helpers::pictureFix(alpha) != 0) ++out_.stats.endingPicturesMissing;
      return;
    }
    const Start s = start();
    out_.layer.quads.push_back(*quad);
    MenuCall centred = c;
    centred.anchor = view::MenuAnchor::Centre;
    finish(s, centred, kPictureDepth);
  }
  // K8, the staff roll's cards, ticker, glow and beams (render/menu/menu_ending_cards.h). The game links each helper's packet into the ordering slots in call order and runs a slot's packets last link first: a card's
  // letters and glow are one packet (in that order), then its sprites, then its fade over all; the beams run before the names and under the bars. The depths below keep that order (a lower depth is drawn first).
  void endingCardCall(const MenuCall& c) {
    constexpr std::uint32_t kCardsDepth = 0x100, kBeamsDepth = 0xFFFFF0;   // over the pictures (1), under the names (0xFFFFFF)
    const MenuEndingCardsArt& art = art_.endingCards;
    const auto arg = [&](std::size_t i) { return c.ints[i]; };
    RaceDraw draw;
    std::size_t missing = 0;
    bool needsArt = true;
    switch (c.ints[0]) {
      case view::ending_helpers::kEndingLettersHelper: draw.quads = endingLetters(art, arg(2), arg(3), arg(4), &missing); draw.depth = kCardsDepth; break;
      case view::ending_helpers::kEndingGlowHelper: draw.quads = endingGlow(art); draw.depth = kCardsDepth + 1; break;
      case view::ending_helpers::kEndingFirstCardHelper: draw.quads = endingFirstCard(art, arg(2), &missing); draw.depth = kCardsDepth + 2; break;
      case view::ending_helpers::kEndingSecondCardHelper: draw.quads = endingSecondCard(art, arg(2), &missing); draw.depth = kCardsDepth + 2; break;
      case view::ending_helpers::kEndingTickerHelper: draw.quads = endingTicker(art, arg(1), &missing); draw.depth = kCardsDepth; break;
      case view::ending_helpers::kEndingFadeHelper:
        if (const auto fade = endingFade(static_cast<std::int32_t>(arg(2)))) draw.quads.push_back(*fade);
        draw.depth = kCardsDepth + 3;
        needsArt = false;
        break;
      default:   // view::ending_helpers::kEndingBeamsHelper
        draw.quads = endingBeams(arg(1));
        draw.depth = kBeamsDepth;
        needsArt = false;
        break;
    }
    if (needsArt && !art.enabled) {
      ++out_.stats.notDrawn[static_cast<std::uint8_t>(c.primitive)];
      return;
    }
    out_.stats.endingCardsMissing += missing;   // sprites whose picture the art lacks
    if (draw.quads.empty()) return;
    MenuCall centred = c;
    centred.anchor = view::MenuAnchor::Centre;
    addRaceDraw(draw, centred);
  }
  void endingBarsCall(const MenuCall& c) {
    constexpr std::uint32_t kBarsDepth = 0x1000000;   // over the text's 0xFFFFFF
    const EndingBars bars = endingBars(c.ints[0] == view::ending_helpers::kEndingWideBarsHelper);
    RaceDraw draw;
    draw.quads = bars.quads;
    draw.triangles = bars.triangles;
    draw.depth = kBarsDepth;
    MenuCall centred = c;
    centred.anchor = view::MenuAnchor::Centre;
    addRaceDraw(draw, centred);
  }

  // K8 G1: the garage's selection bar (`view::garage_bar_packet`), written inline by `0x27C248`: a five-vertex untextured strip from the tip through two corners to the right edge, its colour the packet's with
  // alpha 0x80. A piece of its call, so it keeps the game's order: over the backdrop drawn after it, under the hint's text drawn before it (equal depths: the earlier call is on top).
  void garageBar(const MenuCall& c) {
    namespace bar = view::garage_bar_packet;
    const auto at = [&](std::size_t w) { return static_cast<float>(static_cast<std::int32_t>(c.extra[w])); };
    const float x = at(bar::kTipX), y = at(bar::kY), right = 640.0f + 2.0f * at(bar::kPass);
    const Rgba colour = plainColourOf((c.extra[bar::kColour] & 0xFFFFFFu) | 0x80000000u);
    const float vx[5] = {x, x + 16.0f, x + 16.0f, right, right}, vy[5] = {y + 6.0f, y, y + 13.0f, y, y + 13.0f};
    RaceDraw draw;
    draw.depth = kGarageBarDepth;
    for (int k = 0; k + 2 < 5; ++k) {
      Triangle2d t;
      t.x0 = vx[k], t.y0 = vy[k], t.x1 = vx[k + 1], t.y1 = vy[k + 1], t.x2 = vx[k + 2], t.y2 = vy[k + 2];
      t.colour0 = t.colour1 = t.colour2 = colour;
      draw.triangles.push_back(t);
    }
    addRaceDraw(draw, c);
  }

  // K8, the controller page's glow (`view::page_fill_packet`, docs/behaviour/menus/controller1_setup.md "The glow"): one flat opaque quad of the packet's rectangle and colour at the z it writes (0xFFFFF: under every
  // other packet of the page, 0xFFFFFF, so at the bottom whatever the call order; the oval the page calls first darkens it). Anchored Centre: the page's content is the 4:3 screen's, and the oval's black closes it
  // round on a wider layer.
  void pageFill(const MenuCall& c) {
    namespace fill = view::page_fill_packet;
    const auto half = [](std::uint32_t word, int shift) { return static_cast<float>(static_cast<std::int16_t>((word >> shift) & 0xFFFFu)); };
    RaceDraw draw;
    Quad2d q;
    q.x = half(c.extra[fill::kPlace], 0), q.y = half(c.extra[fill::kPlace], 16);
    q.width = half(c.extra[fill::kSize], 0), q.height = half(c.extra[fill::kSize], 16);
    q.colour = plainColourOf(c.extra[fill::kColour]);
    q.blend = Blend2d::Opaque;
    draw.quads.push_back(q);
    draw.depth = c.extra[fill::kDepth];
    draw.anchor = view::MenuAnchor::Centre;
    addRaceDraw(draw, c);
  }

  // `0x24C208(sprite, x, y, column, row, height, colour)` (view::sprite_cell_packet): the sprite's cell `row` heights down its sheet, at (x, y) plus the sprite's offset, `height` sixty-fourths of the cell tall and
  // centred on that y (the game's half height is `(h * height / 64) / 2`, whole pixels), in the call's colour. The picture is the sprite's column of cells; a cell past it draws nothing and is counted.
  void spriteCell(const MenuCall& c) {
    namespace cell = view::sprite_cell_packet;
    const std::uint32_t id = c.extra[cell::kSprite];
    const std::uint32_t place = c.extra[cell::kPlace], which = c.extra[cell::kCell];
    const std::uint32_t column = which & 0xFFu, row = (which >> 8) & 0xFFu;
    const std::int32_t height64 = static_cast<std::int32_t>(which >> 16);
    if (id >= art_.sprites.size() || art_.sprites[id].column == kNoTexture || column != 0 || row >= static_cast<std::uint32_t>(art_.sprites[id].columnRows)) {
      ++out_.stats.spritesWithoutPicture;
      return;
    }
    const MenuSpriteArt& art = art_.sprites[id];
    const std::int32_t half = ((art.height * height64) >> 6) >> 1;
    if (half <= 0) return;   // a plate closed to nothing: the game's packet is a line of no height
    const Start s = start();
    Quad2d q;
    q.x = static_cast<float>(static_cast<std::int16_t>(place & 0xFFFFu)) + static_cast<float>(art.x) - 1.0f;
    q.y = static_cast<float>(static_cast<std::int16_t>(place >> 16)) + static_cast<float>(art.y) - static_cast<float>(half) - 1.0f;
    q.width = static_cast<float>(art.width);
    q.height = static_cast<float>(2 * half);
    const float rows = static_cast<float>(art.columnRows);
    q.v0 = static_cast<float>(row) / rows;
    q.v1 = static_cast<float>(row + 1) / rows;
    q.texture = art.column;
    q.colour = colourOf(c.extra[cell::kColour]);
    q.blend = Blend2d::Alpha;
    q.filter = Filter2d::Point;
    out_.layer.quads.push_back(q);
    finish(s, c, kSpriteCellDepth);
  }

  void addRaceDraw(const RaceDraw& draw, const MenuCall& c) {
    const Start s = start();
    if (out_.layer.triangles.size() + draw.triangles.size() > kMaxTriangles2d) {
      ++out_.stats.trianglesOverCapacity;
      return;
    }
    out_.layer.quads.insert(out_.layer.quads.end(), draw.quads.begin(), draw.quads.end());
    out_.layer.triangles.insert(out_.layer.triangles.end(), draw.triangles.begin(), draw.triangles.end());
    if (draw.anchor != view::MenuAnchor::Default) {   // the helper places itself (`RaceDraw::anchor`): its piece takes that and not the call's
      MenuCall placed = c;
      placed.anchor = draw.anchor;
      finish(s, placed, draw.depth);
    } else {
      finish(s, c, draw.depth);
    }
    if (draw.coversLaterCalls && !out_.pieces.empty() && out_.pieces.back().call == callIndex_) out_.pieces.back().coversLaterCalls = true;
  }

  struct Start {
    std::size_t quads, triangles;
  };
  Start start() const { return {out_.layer.quads.size(), out_.layer.triangles.size()}; }

  // Closes the piece begun at `s`: its box is the box of what the call made.
  void finish(const Start& s, const MenuCall& c, std::uint32_t depth) {
    MenuPiece piece;
    piece.firstQuad = s.quads;
    piece.quadCount = out_.layer.quads.size() - s.quads;
    piece.firstTriangle = s.triangles;
    piece.triangleCount = out_.layer.triangles.size() - s.triangles;
    // The opening is one 4:3 composition: the pictures, the plate and the captions stay together on a wider layer. So is the ending's staff roll: its names go with the pictures, cards, beams and bars (all Centre);
    // by the cluster rule they went Left, outside the bars' black, flipping with the lines' clusters as they scroll (the owner's 16:9 report) [ours]
    const bool oneComposition = intro_ || (c.primitive == view::MenuPrimitive::Text && view::ending_roll::isLineSite(c.site));
    piece.anchor = oneComposition ? view::MenuAnchor::Centre : c.anchor;
    piece.call = callIndex_;
    piece.chain = chainPlace_;
    piece.key =callIndex_ < frame_.calls.size() ? menuPieceKey(frame_.calls[callIndex_]) : modelKey_;
    piece.depth = depth;
    if (piece.quadCount == 0 && piece.triangleCount == 0) return;
    bool first = true;
    const auto grow = [&](float x0, float y0, float x1, float y1) {
      if (first) {
        piece.x0 = x0, piece.y0 = y0, piece.x1 = x1, piece.y1 = y1;
        first = false;
        return;
      }
      piece.x0 = std::min(piece.x0, x0), piece.y0 = std::min(piece.y0, y0), piece.x1 = std::max(piece.x1, x1), piece.y1 = std::max(piece.y1, y1);
    };
    for (std::size_t q = piece.firstQuad; q < piece.firstQuad + piece.quadCount; ++q) {
      const Quad2d& quad = out_.layer.quads[q];
      grow(std::min(quad.x, quad.x + quad.width), std::min(quad.y, quad.y + quad.height), std::max(quad.x, quad.x + quad.width), std::max(quad.y, quad.y + quad.height));
    }
    for (std::size_t t = piece.firstTriangle; t < piece.firstTriangle + piece.triangleCount; ++t) {
      const Triangle2d& tri = out_.layer.triangles[t];
      grow(std::min({tri.x0, tri.x1, tri.x2}), std::min({tri.y0, tri.y1, tri.y2}), std::max({tri.x0, tri.x1, tri.x2}), std::max({tri.y0, tri.y1, tri.y2}));
    }
    out_.pieces.push_back(piece);
  }

  // `0x24C0D8(sprite, x, y, z, flag, colour)`: the cell at the sprite's offset less one pixel each way (the packet's `x - 1 + record.x`) [observed @ 0x24C0D8]; flag 0 turns the alpha blend off. The fourth argument
  // is the vertices' depth (the packet's Z) and the sixth the colour (the packet's RGBAQ bytes: `menus.md` 4 has the two the other way round). The depth orders the piece (`orderByDepth`). `0x24C398` has made the width of this call the override.
  void sprite(const MenuCall& c) {
    const Start s = start();
    const std::uint32_t id = c.ints[0];
    std::int32_t narrowed = -1;
    if (pendingWidth_.sprite == id) narrowed = pendingWidth_.width;
    pendingWidth_ = {~0u, 0};
    if (id == art_.modePictures.sprite && id < art_.sprites.size()) {
      modePicture(s, c, art_.sprites[id]);
      return;
    }
    const TextureId picture = id >= art_.sprites.size() ? kNoTexture : exact_ ? raceSprite(id, art_.sprites[id].texture) : art_.sprites[id].texture;   // an exact race frame: what its uploads left (K8 R7)
    if (id >= art_.sprites.size() || (picture == kNoTexture && art_.sprites[id].strip == kNoTexture)) {
      ++out_.stats.spritesWithoutPicture;
      return;
    }
    const MenuSpriteArt& art = art_.sprites[id];
    Quad2d q;
    const float w = narrowed >= 0 ? static_cast<float>(narrowed) : static_cast<float>(art.width);
    q.x = shortOf(c.ints[1]) + static_cast<float>(art.x) - 1.0f;
    q.y = shortOf(c.ints[2]) + static_cast<float>(art.y) - 1.0f;
    q.width = w;
    q.height = static_cast<float>(art.height);
    q.u1 = art.width > 0 ? w / static_cast<float>(art.width) : 1.0f;   // the picture is the cell: a narrowed sprite shows the left part of it
    q.texture = picture;
    if (art.strip != kNoTexture) {   // a sprite the game shifts along its row: its picture is the strip, and `extra[0]` is the shift in pixels (0: the first cell)
      const float shift = static_cast<float>(c.extra[0]), across = static_cast<float>(art.stripWidth);
      if (art.stripWidth <= 0 || shift + w > across) {
        ++out_.stats.shiftedSpritesWithoutStrip;
        return;
      }
      q.u0 = shift / across;
      q.u1 = (shift + w) / across;
      q.texture = art.strip;
    } else if (c.extra[0] != 0) {   // a shift for a sprite that has no strip: its own cell is not the picture the game shows
      ++out_.stats.shiftedSpritesWithoutStrip;
      return;
    }
    q.colour = colourOf(c.ints[5]);
    q.blend = c.ints[4] == 0 ? Blend2d::Opaque : Blend2d::Alpha;
    q.filter = Filter2d::Point;
    out_.layer.quads.push_back(q);
    finish(s, c, c.ints[3]);
  }

  // `0x274810(x, y, size, direction, colour)`: the list's arrow, one flat triangle written as a packet (no texture, no blend: the colour as it is). Direction 0 up, 1 down, 2 left, 3 right: the tip is at 5/6 of
  // the size from (x, y) for up and down and at the whole size for left and right (integer divisions, as the routine's); the base, through (x, y), is the size across, half of it each side [observed @ 0x274810].
  // The depth is the nearest.
  void arrow(const MenuCall& c) {
    const Start s = start();
    const std::int32_t size = static_cast<std::int32_t>(c.ints[2]), direction = static_cast<std::int32_t>(c.ints[3]);
    if (size <= 0 || direction < 0 || direction > 3) {   // the routine's other directions are a degenerate packet (the tip and the base stay at the last value): nothing to draw
      ++out_.stats.notDrawn[static_cast<std::uint8_t>(c.primitive)];
      return;
    }
    const float x = shortOf(c.ints[0]), y = shortOf(c.ints[1]);
    const float tip = static_cast<float>(direction < 2 ? (direction == 0 ? -(size * 5) / 6 : (size * 5) / 6) : (direction == 2 ? -size : size));
    const float half = static_cast<float>(size / 2);
    const bool vertical = direction < 2;
    Triangle2d t;
    t.x0 = vertical ? x : x + tip;
    t.y0 = vertical ? y + tip : y;
    t.x1 = vertical ? x - half : x;
    t.y1 = vertical ? y : y - half;
    t.x2 = vertical ? x + half : x;
    t.y2 = vertical ? y : y + half;
    t.colour0 = t.colour1 = t.colour2 = plainColourOf(c.ints[4]);
    t.blend = Blend2d::Opaque;
    if (out_.layer.triangles.size() >= kMaxTriangles2d) {
      ++out_.stats.trianglesOverCapacity;
      return;
    }
    out_.layer.triangles.push_back(t);
    finish(s, c, kTextDepth);
  }

  // `0x2508A8(glyph, x, y, colour)`: one glyph of the information line, a 16 by 16 piece of the glyph sheet (the picture of the sprite table's record 0, 32 cells across: the cell is (glyph % 32, glyph / 32)) at
  // the call's x and y, tinted by the colour (its alpha byte is the glyph's), textured and alpha blended; the packet's depth is the nearest, like the text routine's [observed @ 0x2508A8].
  void infoGlyph(const MenuCall& c) {
    constexpr std::uint32_t kSheetSprite = 0;
    constexpr float kCell = 16.0f;
    const Start s = start();
    const TextureId picture = art_.sprites.size() <= kSheetSprite ? kNoTexture : exact_ ? raceSprite(kSheetSprite, art_.sprites[kSheetSprite].texture) : art_.sprites[kSheetSprite].texture;
    if (picture == kNoTexture || art_.sprites[kSheetSprite].width <= 0 || art_.sprites[kSheetSprite].height <= 0) {
      ++out_.stats.notDrawn[static_cast<std::uint8_t>(c.primitive)];
      return;
    }
    const MenuSpriteArt& sheet = art_.sprites[kSheetSprite];
    const float column = static_cast<float>(c.ints[0] % 32u), row = static_cast<float>(c.ints[0] / 32u);
    const float sheetWidth = static_cast<float>(sheet.width), sheetHeight = static_cast<float>(sheet.height);
    if ((column + 1.0f) * kCell > sheetWidth || (row + 1.0f) * kCell > sheetHeight) {   // a code past the sheet: no glyph (the packet would read whatever the memory holds there)
      ++out_.stats.glyphsOutOfRange;
      return;
    }
    Quad2d q;
    q.x = shortOf(c.ints[1]);
    q.y = shortOf(c.ints[2]);
    q.width = kCell;
    q.height = kCell;
    q.u0 = column * kCell / sheetWidth;
    q.u1 = (column + 1.0f) * kCell / sheetWidth;
    q.v0 = row * kCell / sheetHeight;
    q.v1 = (row + 1.0f) * kCell / sheetHeight;
    q.texture = picture;
    q.colour = colourOf(c.ints[3]);
    q.blend = Blend2d::Alpha;
    q.filter = Filter2d::Point;
    out_.layer.quads.push_back(q);
    finish(s, c, kTextDepth);
    // The line is typed from the left inner edge of the information box, so its glyphs' own boxes grow as it is typed and the rule would move the line from the left group to the centre one in the middle of typing. A glyph's
    // piece takes the box's whole text width (30 to 600) instead: the line is always in the centre group with the 4:3 picture, and does not move as it is typed.
    // A glyph that ends past the text area's right edge (the last one of a long line, up to 16 pixels over it) would make that box `kStretchWidth` wide: the rule would stretch this one glyph and send it to the far
    // right while the line stays centred (the owner's 16:9 report: the last letter of "...Ridge City's mai|n" far right). The box's left edge gives way instead: a glyph's box is never a stretch [ours].
    MenuPiece& glyph = out_.pieces.back();
    glyph.x1 = std::max(glyph.x1, kInfoTextRight);
    glyph.x0 = std::min(glyph.x0, kInfoTextLeft);
    if (glyph.x1 - glyph.x0 >= kStretchWidth) glyph.x0 = glyph.x1 - (kStretchWidth - 1.0f);
  }

  // The mode band: the sprite's quad over the picture `0x274428` decoded for this tick (the frame's picture request, `MenuSceneKind::Picture`: item and frame; `PictureSwizzle` follows it when the palette's red and green are
  // exchanged). Without a request, or without the picture for it, the band is empty: it is never another picture.
  void modePicture(const Start& s, const MenuCall& c, const MenuSpriteArt& art) {
    constexpr auto kPictureRequest = static_cast<std::uint16_t>(view::MenuSceneKind::Picture), kPictureSwizzle = static_cast<std::uint16_t>(view::MenuSceneKind::PictureSwizzle);   // the registry's kinds (view/menu_scene_kinds.h)
    const view::MenuSceneRequest* request = nullptr;
    bool swapped = false;
    for (const view::MenuSceneRequest& scene : frame_.scenes) {
      if (scene.kind == kPictureRequest && request == nullptr) request = &scene;
      if (scene.kind == kPictureSwizzle) swapped = true;
    }
    const TextureId texture = request == nullptr ? kNoTexture : art_.modePictures.find(request->words[0], request->words[1], swapped);
    if (texture == kNoTexture) {
      ++out_.stats.modePicturesMissing;
      return;
    }
    Quad2d q;
    q.x = shortOf(c.ints[1]) + static_cast<float>(art.x) - 1.0f;
    q.y = shortOf(c.ints[2]) + static_cast<float>(art.y) - 1.0f;
    q.width = static_cast<float>(art.width);
    q.height = static_cast<float>(art.height);
    q.texture = texture;
    q.colour = colourOf(c.ints[5]);
    q.blend = c.ints[4] == 0 ? Blend2d::Opaque : Blend2d::Alpha;
    q.filter = Filter2d::Point;
    // On a layer wider than 4:3 the band's backdrop reaches the edges and the picture keeps its own ratio in the middle (anchored Centre, so no stretch): the field the game draws is plain at its sides (the stock
    // frame crops 21 columns of it), so the first and the last texel column are carried outward, one texel stretched over the extra width. At 640 there is no extra and the band is the one quad as before. [ours]
    const float extra = width_ - static_cast<float>(kScreenWidth), left = anchorShift(view::MenuAnchor::Centre, width_), centreEnd = q.x + left + q.width;
    if (extra > 0.0f && q.width > 0.0f) {
      const float texel = 1.0f / q.width;
      Quad2d edge = q;
      edge.x = q.x - left;   // the anchor's shift puts it where the centre quad's own left edge was
      edge.width = left;
      edge.u0 = 0.0f;
      edge.u1 = texel;
      if (edge.width > 0.0f) out_.layer.quads.push_back(edge);
      Quad2d rightEdge = q;
      rightEdge.x = q.x + q.width;
      rightEdge.width = width_ - centreEnd;
      rightEdge.u0 = 1.0f - texel;
      rightEdge.u1 = 1.0f;
      out_.layer.quads.push_back(q);
      if (rightEdge.width > 0.0f) out_.layer.quads.push_back(rightEdge);
    } else {
      out_.layer.quads.push_back(q);
    }
    MenuCall centred = c;
    centred.anchor = view::MenuAnchor::Centre;
    finish(s, centred, c.ints[3]);
  }

  std::string textOf(std::uint32_t word) const { return resolveMenuText(word, frame_.textPool, lookup_); }

  // The string argument of a text call. A word in the game's scratchpad buffer (0x70000000, the opening's typed captions) is the kit's own: `extra[0]` is the tagged source text, `extra[1]` how many of its characters
  // the buffer holds, and the word's distance from the buffer's start is where the line begins (it ends at the next byte 10 or the buffer's end) [observed @ 0x24A388, U1c].
  std::string textArgumentOf(const MenuCall& c) const {
    constexpr std::size_t kTextArgument = 3;   // the string of `0x250458`
    const std::uint32_t word = c.ints[kTextArgument];
    if (!view::text_ref::isScratch(word)) return textOf(word);
    const std::string buffer = textOf(c.extra[0]).substr(0, c.extra[1]);
    const std::size_t from = word - view::text_ref::kScratchBase;
    if (from >= buffer.size()) return {};
    const std::size_t end = buffer.find('\n', from);
    return buffer.substr(from, end == std::string::npos ? std::string::npos : end - from);
  }

  // `0x250458(font, x, y, string, colour)`: one sprite a character from the cursor, advancing by the font's advance; 7 toggles the narrow form, 10 starts a line [observed @ 0x250458].
  void textRun(const MenuCall& c) {
    const Start s = start();
    const std::uint32_t number = c.ints[0];
    const bool fixed = number >= kFirstFixedPointFont;
    const std::uint32_t descriptor = fixed ? number - kFixedPointOffset : number;
    // K8: the staff roll's names draw from the ending's own letters (texture 0x39), which the game sends just before them.
    // A roll site draws from those letters only: a font they do not hold is counted, never drawn from the menus' picture of it.
    const bool rollSite = view::ending_roll::isLineSite(c.site);
    const auto roll = rollSite ? art_.rollFonts.find(descriptor) : art_.rollFonts.end();
    const bool rollFont = roll != art_.rollFonts.end() && roll->second.texture != kNoTexture;
    if ((rollSite && !rollFont) || (!rollSite && (descriptor >= art_.fonts.size() || art_.fonts[descriptor].texture == kNoTexture || art_.fonts[descriptor].cellsPerRow <= 0))) {
      ++out_.stats.notDrawn[static_cast<std::uint8_t>(MenuPrimitive::Text)];
      return;
    }
    const MenuFontArt& font = rollFont ? roll->second : art_.fonts[descriptor];
    TextureId texture = font.texture;   // a race-side frame: the grid of the batch's packet when the art has one (`MenuRaceArt::fonts`)
    if (!rollFont) {   // the roll's own grid is used whatever the race art holds
      if (exact_) {   // K8 R7: the grid the frame's uploads left, else the font's own picture
        if (descriptor < art_.race.fonts.size()) texture = resident([&](std::uint32_t u) { return u < kRacePackets ? art_.race.fonts[descriptor][u] : kNoTexture; }, font.texture);
      } else if (descriptor < art_.race.fonts.size() && callIndex_ < packets_.size() && art_.race.fonts[descriptor][packets_[callIndex_]] != kNoTexture) {
        texture = art_.race.fonts[descriptor][packets_[callIndex_]];
      }
    }
    const std::string text = textArgumentOf(c);
    if (text.empty()) {
      ++out_.stats.unresolvedText;
      return;
    }
    const float cw = static_cast<float>(font.cellWidth), ch = static_cast<float>(font.cellHeight);
    const int rows = (static_cast<int>(font.advance.size()) + font.cellsPerRow - 1) / font.cellsPerRow;
    const float gridWidth = cw * static_cast<float>(font.cellsPerRow), gridHeight = ch * static_cast<float>(rows);
    // A fixed-point position (a scrolling line moves by sixteenths) is put on the layer's grid: the nearest whole layer pixel, as the pass's own snap would (`render-layer2d.md` 2.1).
    float x = fixed ? std::floor(shortOf(c.ints[1]) / 16.0f + 0.5f) : shortOf(c.ints[1]);
    float y = fixed ? std::floor(shortOf(c.ints[2]) / 8.0f + 0.5f) : shortOf(c.ints[2]);
    const Rgba colour = colourOf(c.ints[4]);
    bool narrow = false;
    const float lineY = y;
    for (const char raw : text) {
      const std::uint8_t b = static_cast<std::uint8_t>(raw);
      if (b == kNarrowToggle) {
        narrow = !narrow;
        continue;
      }
      if (b == kNewline) {
        x = kNewlineX;
        y += ch;
        continue;
      }
      const int index = static_cast<int>(b) - kFirstCharacter;
      if (index < 0 || index >= static_cast<int>(font.advance.size())) {
        ++out_.stats.glyphsOutOfRange;
        continue;
      }
      const float advance = static_cast<float>(font.advance[static_cast<std::size_t>(index)]);
      Quad2d q;
      q.x = narrow ? x + (cw - advance) / 2.0f : x;
      q.y = y;
      q.width = cw;
      q.height = ch;
      const float column = static_cast<float>(index % font.cellsPerRow), row = static_cast<float>(index / font.cellsPerRow);
      q.u0 = column * cw / gridWidth;
      q.u1 = (column + 1.0f) * cw / gridWidth;
      q.v0 = row * ch / gridHeight;
      q.v1 = (row + 1.0f) * ch / gridHeight;
      q.texture = texture;
      q.colour = colour;
      q.blend = view::ending_roll::isLineSite(c.site) ? Blend2d::Additive : Blend2d::Alpha;   // K8: the staff roll's names add (view/ending_roll.h)
      q.filter = Filter2d::Point;
      out_.layer.quads.push_back(q);
      x += narrow ? cw - static_cast<float>(kNarrowTrim) : advance;
    }
    textEnds_.push_back({lineY, x});
    finish(s, c, kTextDepth);
  }

  // `0x2599F0(rect, colour, z, flag)`: a filled rectangle (the rectangle is the frame's `extra`: x, y, width, height); a flag of 0 turns the alpha blend off [observed @ 0x2599F0].
  void fill(const MenuCall& c) {
    if (c.extra[2] == 0 && c.extra[3] == 0) {
      ++out_.stats.fillsWithoutRectangle;
      return;
    }
    const Start s = start();
    Quad2d q;
    q.x = static_cast<float>(static_cast<std::int32_t>(c.extra[0]));
    q.y = static_cast<float>(static_cast<std::int32_t>(c.extra[1]));
    q.width = static_cast<float>(static_cast<std::int32_t>(c.extra[2]));
    q.height = static_cast<float>(static_cast<std::int32_t>(c.extra[3]));
    q.colour = plainColourOf(c.ints[1]);
    q.blend = c.ints[3] == 0 ? Blend2d::Opaque : Blend2d::Alpha;
    out_.layer.quads.push_back(q);
    finish(s, c, raceFrame_ ? kRaceUnderDepth : c.ints[2]);
  }

  void line(const MenuCall& c) {
    const float x0 = shortOf(c.ints[0]), y0 = shortOf(c.ints[1]), x1 = shortOf(c.ints[2]), y1 = shortOf(c.ints[3]);
    const float dx = x1 - x0, dy = y1 - y0, length = std::sqrt(dx * dx + dy * dy);
    if (length == 0.0f) return;
    const Start s = start();
    const float nx = -dy / length * 0.5f, ny = dx / length * 0.5f;
    const Rgba a = plainColourOf(c.ints[4]), b = plainColourOf(c.ints[5]);
    if ((y0 == y1 || x0 == x1) && c.ints[4] == c.ints[5]) {   // an axis-aligned line is a quad (so it keeps its place in the order): a line is one field line thick, which is two lines of the frame, and one pixel across
      Quad2d q;
      q.x = std::min(x0, x1), q.y = std::min(y0, y1);
      q.width = y0 == y1 ? std::fabs(dx) : kLineAcross;
      q.height = y0 == y1 ? kLineDown : std::fabs(dy);
      q.colour = a;
      q.blend = Blend2d::Alpha;
      out_.layer.quads.push_back(q);
      finish(s, c, c.ints[6]);
      return;
    }
    Triangle2d t;
    t.x0 = x0 + nx, t.y0 = y0 + ny, t.colour0 = a;
    t.x1 = x0 - nx, t.y1 = y0 - ny, t.colour1 = a;
    t.x2 = x1 + nx, t.y2 = y1 + ny, t.colour2 = b;
    out_.layer.triangles.push_back(t);
    t.x0 = x0 - nx, t.y0 = y0 - ny, t.colour0 = a;
    t.x1 = x1 - nx, t.y1 = y1 - ny, t.colour1 = b;
    t.x2 = x1 + nx, t.y2 = y1 + ny, t.colour2 = b;
    out_.layer.triangles.push_back(t);
    finish(s, c, c.ints[6]);
  }

  // One triangle of a mesh through the flat draw `0x2589B8` (MENU_LETTERS.md 4), shared by the letters and the models: a corner is `(x - y / slant, y * squeeze) / 16 * scale + (x, y)`, orthographic, in the layer's
  // own pixels (no snapping: the pass's supersampled resolve gives the edges their coverage at every render scale; the chip's edge anti-aliasing, mode bits 4 to 7, is not modelled, as for the HUD's pointer, D91).
  // A corner's colour is the table's word at its index plus `colourBase`, or `fixedWord` for all three corners when given (a model's request carries the word the kit's table held).
  // The colour table's calls of the frame, replayed in call order over the letters' copy of the table (K8 U6, closes D1883's overlap): a screen that saves an entry, fades it, draws 3D letters with it and
  // restores it inside one tick (the difficulty screen's idle names, `colourFade(0xF3, 0x7F)`) draws those letters faded, as the game does. The replay starts from the static table each frame, so a fade a
  // screen leaves standing across ticks is not carried (none known on a screen with 3D letters). The same rules as the kit's `colourFade` (`MenuKit::colourFade`, `0x257F00`). A word past the table, which only the
  // kit knows across ticks (view::menu_colour, the gearbox's AT and MT), takes the word its fade carries.
  void colourCall(const MenuCall& c) {
    const auto entry = [&](std::uint32_t id) { return id < letterColours_.size() ? &letterColours_[id] : nullptr; };
    if (c.primitive == MenuPrimitive::ColourSave) {
      if (c.ints[0] < colourSlots_.size()) colourSlots_[c.ints[0]] = entry(c.ints[1]) != nullptr ? *entry(c.ints[1]) : 0u;
    } else if (c.primitive == MenuPrimitive::ColourRestore) {
      if (c.ints[0] < colourSlots_.size() && entry(c.ints[1]) != nullptr) *entry(c.ints[1]) = colourSlots_[c.ints[0]];
    } else if (std::uint32_t* e = entry(c.ints[0]); e != nullptr && view::menu_colour::isPastTable(c.ints[0]) && view::menu_colour::carriesWord(c)) {
      *e = view::menu_colour::carriedWord(c);
    } else if (e != nullptr) {
      *e = view::menu_colour::fadeWord(*e, static_cast<int>(c.ints[1]));
    }
  }

  void addMeshTriangle(const MenuLetterTriangleArt& t, int slant, float squeeze, float x, float y, float scale, std::uint32_t colourBase, std::optional<std::uint32_t> fixedWord) {
    Triangle2d tri;
    float* const px[3] = {&tri.x0, &tri.x1, &tri.x2};
    float* const py[3] = {&tri.y0, &tri.y1, &tri.y2};
    Rgba* const pc[3] = {&tri.colour0, &tri.colour1, &tri.colour2};
    for (int k = 0; k < 3; ++k) {
      const int gx = t.x[static_cast<std::size_t>(k)], gy = t.y[static_cast<std::size_t>(k)];
      const int sx = slant != 0 ? gx - gy / slant : gx;   // C integer division
      *px[k] = static_cast<float>(sx) / 16.0f * scale + x;
      *py[k] = static_cast<float>(gy) * squeeze / 16.0f * scale + y;
      const std::size_t index = t.colourIndex[static_cast<std::size_t>(k)] + colourBase;
      if (fixedWord) {
        *pc[k] = plainColourOf(*fixedWord);
      } else if (index < letterColours_.size()) {
        *pc[k] = plainColourOf(letterColours_[index]);
      } else {   // a word past the table is the heap's (unknown): transparent, counted
        *pc[k] = Rgba{0.0f, 0.0f, 0.0f, 0.0f};
        ++out_.stats.lettersColourPastTable;
      }
    }
    tri.blend = Blend2d::Alpha;
    if (out_.layer.triangles.size() >= kMaxTriangles2d) {   // a layer over the capacity is refused whole: stop at it and count it
      ++out_.stats.trianglesOverCapacity;
      return;
    }
    out_.layer.triangles.push_back(tri);
  }

  // The opening of New Entry (`MenuSceneKind::IntroLayers` and the `IntroSlot`s beside it, docs/formats/MENU_INTRO.md): the game draws it as inline packets, so the call list has none of it. It is one 4:3
  // composition with the captions, so every piece of the frame is anchored in the middle (`finish`). The cursor sits where the caption's last line ends: the end of the last text run drawn at its line.
  void intro(const view::MenuSceneRequest& request) {
    namespace word = view::intro_word;
    IntroInput input;
    input.frame = request.words[word::kFrame];
    input.boxAlpha = static_cast<int>(request.words[word::kBoxAlpha]);
    input.cursorAlpha = static_cast<int>(request.words[word::kCursorAlpha]);
    input.cursorY = static_cast<int>(request.words[word::kCursorY]);
    input.cursorX = kIntroCursorHome;
    for (const TextEnd& end : textEnds_)
      if (end.y == static_cast<float>(input.cursorY)) input.cursorX = end.x;
    for (const view::MenuSceneRequest& other : frame_.scenes) {
      if (other.kind != view::kindOf(view::MenuSceneKind::IntroSlot)) continue;
      IntroSlotDraw slot;
      slot.picture = other.words[word::kPicture];
      slot.ratio = floatOf(other.words[word::kRatio]);
      slot.x = floatOf(other.words[word::kX]);
      slot.y = floatOf(other.words[word::kY]);
      slot.width = other.words[word::kWidth];
      slot.height = other.words[word::kHeight];
      input.slots.push_back(slot);
    }
    callIndex_ = kNoMenuCall;
    for (IntroGroup& group : buildIntroLayers(input, art_.intro)) {
      const Start s = start();
      for (const Quad2d& quad : group.quads) out_.layer.quads.push_back(quad);
      modelKey_ = kMenuModelKeyBase | kIntroKeyTag | group.depth;
      finish(s, MenuCall{}, group.depth);
    }
  }

  // A flat model (`0x24C0D0(table, index, mode)`, docs/formats/MENU_MODELS.md): the scene request of kind `MenuSceneKind::ClassMesh`. The call has no place in the call list, so the piece is made after the calls; it is
  // ordered by the flat draw's own depth (Z 0xFFFFFE: under the text's and the fades' 0xFFFFFF, over every sprite). Not drawn, and counted: an index the art has no mesh for, the rotating (mode low nibble 3)
  // and the 3D form (mode bit 0), a scale that is not above zero.
  void mesh(const view::MenuSceneRequest& request) {
    constexpr std::uint32_t kFlatDepth = 0xFFFFFE;   // the flat draw's Z [observed @ 0x2589B8, MENU_LETTERS.md 4]
    namespace word = view::class_mesh_word;
    const std::uint32_t index = request.words[word::kIndex], mode = request.words[word::kMode];
    const float x = floatOf(request.words[word::kX]), y = floatOf(request.words[word::kY]), scale = floatOf(request.words[word::kScale]);
    const std::uint32_t colour = request.words[word::kColour];
    if (index >= art_.models.meshes.size() || (mode & 1u) != 0 || (mode & 0xFu) == 3 || !(scale > 0.0f)) {
      ++out_.stats.meshesNotDrawn;
      return;
    }
    const Start s = start();
    for (const MenuLetterTriangleArt& t : art_.models.meshes[index].triangles) addMeshTriangle(t, static_cast<int>(mode & 0xFu), art_.models.verticalSqueeze, x, y, scale, 0, colour);
    MenuCall none;   // no anchor of its own: the cluster rule places it with what it touches
    callIndex_ = kNoMenuCall;
    modelKey_ = kMenuModelKeyBase | (static_cast<std::uint64_t>(request.site) << 16) | request.index;   // by the request, not by the order of the models drawn: a rejected request must not renumber the rest
    finish(s, none, kFlatDepth);
  }

  // K8 U5 (D1990): one glyph of the menus' 3D letters, font 0, under the whole pose record (`0x2B7198` through `0x2B6EE8`, the factory's number editor): the vertex (x, y, 0) is moved by the lift (0, 0, z), turned
  // about x (y' = y cos - z sin), squeezed, then scaled and placed as the letters are (sixteenths of a unit). Its colour is the call's word, not the table's. [read @ 0x2B6EE8, 0x2B71C8]
  void posedGlyph(const view::MenuSceneRequest& request) {
    namespace word = view::posed_glyph_word;
    const std::uint32_t glyph = request.words[word::kGlyph];
    const MenuLetterFontArt& font = art_.letters.fonts[0];
    const float scale = floatOf(request.words[word::kScale]);
    if (glyph >= font.glyphs.size() || !(scale > 0.0f)) {
      ++out_.stats.posedGlyphsNotDrawn;
      return;
    }
    const float x = floatOf(request.words[word::kX]), y = floatOf(request.words[word::kY]), lift = floatOf(request.words[word::kLift]);
    const float turn = floatOf(request.words[word::kTurn]);
    const float c = core::gameCos(turn), sn = core::gameSin(turn);   // the game's own (`0x2CB3D8`, `0x2CB1E8`)
    const Rgba colour = plainColourOf(request.words[word::kColour]);
    const Start st = start();
    for (const MenuLetterTriangleArt& t : font.glyphs[glyph].triangles) {
      Triangle2d tri;
      float* const px[3] = {&tri.x0, &tri.x1, &tri.x2};
      float* const py[3] = {&tri.y0, &tri.y1, &tri.y2};
      for (std::size_t k = 0; k < 3; ++k) {
        const float turned = static_cast<float>(t.y[k]) * c - lift * sn;
        *px[k] = static_cast<float>(t.x[k]) / 16.0f * scale + x;
        *py[k] = turned * art_.letters.verticalSqueeze / 16.0f * scale + y;
      }
      tri.colour0 = tri.colour1 = tri.colour2 = colour;
      tri.blend = Blend2d::Alpha;
      if (out_.layer.triangles.size() >= kMaxTriangles2d) {
        ++out_.stats.trianglesOverCapacity;
        break;
      }
      out_.layer.triangles.push_back(tri);
    }
    MenuCall none;
    callIndex_ = kNoMenuCall;
    modelKey_ = kMenuModelKeyBase | (static_cast<std::uint64_t>(request.site) << 16) | request.index;
    finish(st, none, kTextDepth);
  }

  // K8 U5 (D1990): an untextured rectangle the screen writes as its own packet (the number editor's bands and background): two triangles, the top colour on the top corners and the bottom colour on the
  // bottom ones, at the text's depth in the place its request names (the ground among the calls as the game kicks it, not under everything).
  void flatQuad(const view::MenuSceneRequest& request) {
    namespace word = view::flat_quad_word;
    const auto at = [&](std::size_t i) { return static_cast<float>(static_cast<std::int32_t>(request.words[i])); };
    const float x0 = at(word::kX0), y0 = at(word::kY0), x1 = at(word::kX1), y1 = at(word::kY1);
    const Rgba top = plainColourOf(request.words[word::kTop]), bottom = plainColourOf(request.words[word::kBottom]);
    const Start st = start();
    Triangle2d a, b;
    a.x0 = x0, a.y0 = y0, a.colour0 = top;
    a.x1 = x1, a.y1 = y0, a.colour1 = top;
    a.x2 = x0, a.y2 = y1, a.colour2 = bottom;
    b.x0 = x1, b.y0 = y0, b.colour0 = top;
    b.x1 = x1, b.y1 = y1, b.colour1 = bottom;
    b.x2 = x0, b.y2 = y1, b.colour2 = bottom;
    a.blend = b.blend = Blend2d::Alpha;
    if (out_.layer.triangles.size() + 2 > kMaxTriangles2d) {
      ++out_.stats.trianglesOverCapacity;
      return;
    }
    out_.layer.triangles.push_back(a);
    out_.layer.triangles.push_back(b);
    MenuCall none;
    // (the default anchor: a whole-width rectangle is stretched over a wider layer, `isStretch`, as the whole-screen fills are)
    callIndex_ = kNoMenuCall;
    modelKey_ = kMenuModelKeyBase | (static_cast<std::uint64_t>(request.site) << 16) | request.index;
    finish(st, none, kTextDepth);
  }

  // K8 U5 (D1990): `0x259B18(x, y, radius, colour)`: a fan of twelve segments from the centre, the rim at every 30 degrees (x + r cos, y + 0.96 r sin, each truncated as the game's), closed at (x + r, y). [read @ 0x259B18]
  void flatDisc(const view::MenuSceneRequest& request) {
    namespace word = view::flat_disc_word;
    constexpr int kSegments = 12;
    const std::int32_t cx = static_cast<std::int32_t>(request.words[word::kX]), cy = static_cast<std::int32_t>(request.words[word::kY]), r = static_cast<std::int32_t>(request.words[word::kRadius]);
    const Rgba colour = plainColourOf(request.words[word::kColour]);
    std::array<std::array<float, 2>, kSegments + 1> rim{};
    for (int i = 0; i < kSegments; ++i) {
      const float angle = static_cast<float>(i) * 30.0f * 3.14159265f / 180.0f;
      rim[static_cast<std::size_t>(i)] = {static_cast<float>(cx + static_cast<std::int32_t>(static_cast<float>(r) * core::gameCos(angle))),
                                          static_cast<float>(cy + static_cast<std::int32_t>(static_cast<float>(r * 0x60 / 100) * core::gameSin(angle)))};
    }
    rim[kSegments] = {static_cast<float>(cx + r), static_cast<float>(cy)};
    const Start st = start();
    for (int i = 0; i < kSegments; ++i) {
      if (out_.layer.triangles.size() >= kMaxTriangles2d) {
        ++out_.stats.trianglesOverCapacity;
        break;
      }
      Triangle2d t;
      t.x0 = static_cast<float>(cx), t.y0 = static_cast<float>(cy);
      t.x1 = rim[static_cast<std::size_t>(i)][0], t.y1 = rim[static_cast<std::size_t>(i)][1];
      t.x2 = rim[static_cast<std::size_t>(i + 1)][0], t.y2 = rim[static_cast<std::size_t>(i + 1)][1];
      t.colour0 = t.colour1 = t.colour2 = colour;
      t.blend = Blend2d::Alpha;
      out_.layer.triangles.push_back(t);
    }
    MenuCall none;
    callIndex_ = kNoMenuCall;
    modelKey_ = kMenuModelKeyBase | (static_cast<std::uint64_t>(request.site) << 16) | request.index;
    finish(st, none, kTextDepth);
  }

  // K8 U6: the course card's 3D view (`0x27E0B8`; course_card_view.h, docs/status/k8/u6-course-card-trail.md), in the GS's order. The tick's trail record: buffer A (page 0x15E) tinted with colour 0x5E
  // and the flagged parts drawn over it, buffer B (page 0x118) tinted with 0x5C and the route drawn over it (z tested). The screen's piece, just in front of the card's background fill (depth 1) and behind
  // everything else, centred on a wider layer (a 4:3 picture): B copied (alpha 0x80), A over it at 0x60 (`0x265BE0`), the route, then the base parts 2, 1, 0.
  void courseCard(const view::MenuSceneRequest& request) {
    constexpr std::uint32_t kCourseCardDepth = 2;
    constexpr std::uint32_t kTintA = 0x5E, kTintB = 0x5C, kRouteScale = 0x5F, kRouteBase = 0x5D;
    constexpr float kCompositeA = 96.0f / 128.0f;   // `0x265BE0(0x15E, 0x60)`; B's is 0x80
    if (art_.courseCard == nullptr) return;
    namespace word = view::course_camera_word;
    CourseCardCamera camera;
    camera.direction = static_cast<std::int32_t>(request.words[word::kDirection]);
    camera.scene = view::courseCardSlot(request.words[word::kCourse], camera.direction < 0);
    camera.pointIndex = request.words[word::kPoint];
    camera.nearCut = view::courseCardQuarters(static_cast<std::int32_t>(request.words[word::kCut]));
    camera.fade = view::courseCardQuarters(static_cast<std::int32_t>(request.words[word::kFade]));
    const auto colour = [&](std::uint32_t id) {   // as the frame fetched it; the replayed table where it did not
      const auto at = fetched_.find(id);
      if (at != fetched_.end()) return at->second;
      return id < letterColours_.size() ? letterColours_[id] : 0u;
    };
    const CourseCardRouteColours routeColours{colour(kRouteScale), colour(kRouteBase)};
    CourseCardViewMemo local;   // no memo given: the view is made for this build alone
    CourseCardViewMemo& memo = courseCardMemo_ != nullptr ? *courseCardMemo_ : local;
    const CourseCardView& view = memo.view(*art_.courseCard, camera, routeColours);
    const auto word32 = [](const CourseCardVertex2d& v) { return v.colour | static_cast<std::uint32_t>(v.alpha) << 24; };
    // A strip's triangles: the corner (i) that closes each, unless it carries ADC.
    const auto eachTriangle = [](const CourseCardStrips& strips, const auto& emit) {
      for (std::size_t s = 0; s < strips.size(); ++s) {
        const std::span<const CourseCardVertex2d> strip = strips[s];
        for (std::size_t i = 2; i < strip.size(); ++i) {
          if (strip[i].kick) emit(strip[i - 2], strip[i - 1], strip[i]);
        }
      }
    };
    const auto triangles = [](const CourseCardStrips& strips) { return strips.vertices.size() - 2 * strips.size(); };   // an upper bound (ADC corners draw none)
    CourseCardTrail& trail = out_.trail;
    trail.drawn = true;
    trail.a.tint = colour(kTintA);
    trail.b.tint = colour(kTintB);
    trail.a.triangles.reserve(triangles(view.parts));
    trail.b.triangles.reserve(triangles(view.route));
    out_.layer.triangles.reserve(out_.layer.triangles.size() + std::min<std::size_t>(triangles(view.route) + triangles(view.base), kMaxTriangles2d));
    // [ours, owner playtest 9] On a layer wider than 4:3 the buffers are the layer's width (`CourseCardTrail::width`): the 640-wide screen sits in their middle, and the composites cover the whole layer once the
    // piece is centred. The game's window (`kWindowLow` to `kWindowHigh`, course_card_view.cpp) keeps the parts and the route far past the 4:3 edges, so the sides are the course as the camera sees it.
    const float margin = anchorShift(view::MenuAnchor::Centre, width_);
    const auto toTrail = [&](CourseCardTrailBuffer& buffer) {
      return [&buffer, &word32, margin](const CourseCardVertex2d& a, const CourseCardVertex2d& b, const CourseCardVertex2d& c) {
        CourseCardTrailTriangle t;
        const CourseCardVertex2d* v[3] = {&a, &b, &c};
        for (std::size_t k = 0; k < 3; ++k) t.corners[k] = {v[k]->x + margin, v[k]->y, static_cast<std::uint32_t>(std::max(v[k]->depth, 0)), word32(*v[k])};
        buffer.triangles.push_back(t);
      };
    };
    eachTriangle(view.parts, toTrail(trail.a));
    eachTriangle(view.route, toTrail(trail.b));

    const Start s = start();
    for (const auto& [picture, alpha] : {std::pair{kBoundPicture1, 1.0f}, std::pair{kBoundPicture0, kCompositeA}}) {
      Quad2d q;
      q.x = -margin;
      q.width = width_;
      q.height = kLayer2dHeight;
      q.texture = picture;
      q.colour = {1.0f, 1.0f, 1.0f, alpha};
      q.blend = Blend2d::Alpha;
      q.filter = Filter2d::Point;
      out_.layer.quads.push_back(q);
    }
    const auto toLayer = [&](const CourseCardVertex2d& a, const CourseCardVertex2d& b, const CourseCardVertex2d& c) {
      if (out_.layer.triangles.size() >= kMaxTriangles2d) {
        ++out_.stats.trianglesOverCapacity;
        return;
      }
      Triangle2d t;
      t.x0 = a.x, t.y0 = a.y, t.x1 = b.x, t.y1 = b.y, t.x2 = c.x, t.y2 = c.y;
      t.colour0 = plainColourOf(word32(a));
      t.colour1 = plainColourOf(word32(b));
      t.colour2 = plainColourOf(word32(c));
      t.blend = Blend2d::Alpha;
      out_.layer.triangles.push_back(t);
    };
    eachTriangle(view.route, toLayer);
    eachTriangle(view.base, toLayer);
    out_.stats.courseCardStrips += view.parts.size() + view.route.size() + view.base.size();
    MenuCall none;
    none.anchor = view::MenuAnchor::Centre;
    callIndex_ = kNoMenuCall;
    modelKey_ = kMenuModelKeyBase | (static_cast<std::uint64_t>(request.site) << 16) | request.index;
    const std::size_t piecesBefore = out_.pieces.size();
    finish(s, none, kCourseCardDepth);
    if (out_.pieces.size() > piecesBefore) out_.pieces.back().stopsScreenFills = true;   // its triangles are z tested and write depth over the whole screen (`menuDrawOrder`)
  }

  // The main menu's silhouette (`0x2364F0`, menu_figure.h): the posed figure in the motion's colour at the composite's alpha, each pixel once. Its depth puts it over the dot lattice and the
  // scan lines and under the lettering, the fades' fills and every sprite and text: the chain runs the dispatcher's calls last first (K8 playtest 8, `menuDrawOrder`), so the lattice (`0x276738`, called after the
  // viewer) is drawn before it and the lettering (`0x275E78`, called before) after it, and the viewer neither tests nor writes depth (ZTE 0, ZMSK 1: `0x236998`). [observed: in the stock frame t-1064 the dots
  // under the figure take its colour: the figure is blended over them, not they over it] Centred on a wider layer, as the 4:3 picture it belongs to. [ours]
  void silhouette(const view::MenuSceneRequest& request) {
    constexpr std::uint32_t kFigureDepth = 0x10000;   // above the lattice's nearest vertex (a few hundred), below the lettering's 0xFFFFFF [ours]
    if (figure_ == nullptr) {
      ++out_.stats.figuresNotDrawn;
      return;
    }
    const float alpha = figureAlpha(static_cast<std::int32_t>(request.words[view::silhouette_word::kFade]));
    if (!(alpha > 0.0f)) return;   // the motion's first and last tick: nothing shows
    const Rgba colour{static_cast<float>(figure_->colour & 0xFF) / 255.0f, static_cast<float>((figure_->colour >> 8) & 0xFF) / 255.0f, static_cast<float>((figure_->colour >> 16) & 0xFF) / 255.0f, alpha};
    if (figure_->triangles.size() > kMaxMenuFigureTriangles) {
      out_.stats.trianglesOverCapacity += figure_->triangles.size();   // never cut: a figure over the figure pass's capacity is not drawn
      return;
    }
    if (figure_->triangles.empty()) return;
    const Start s = start();
    // The triangles go to the figure pass (they are not cut here): it draws them into a coverage picture on the layer's scale, the 640-wide screen in the middle of a wider layer, and one quad in the motion's colour
    // at the fade's alpha composites it, so a pixel the triangles cover more than once is blended once, as the game's buffer (first write wins) and its composite do. [ours]
    const float margin = anchorShift(view::MenuAnchor::Centre, width_);
    out_.figure.triangles = figure_->triangles;
    out_.figure.width = width_;
    out_.figure.offsetX = margin;
    Quad2d q;
    q.x = -margin;   // the piece is centred below: the quad then covers the whole layer, as the picture does
    q.width = width_;
    q.height = kLayer2dHeight;
    q.texture = kBoundPicture0;
    q.colour = colour;
    q.blend = Blend2d::Alpha;
    q.filter = Filter2d::Point;
    out_.layer.quads.push_back(q);
    out_.stats.figureTriangles += figure_->triangles.size();
    MenuCall none;
    none.anchor = view::MenuAnchor::Centre;
    callIndex_ = kNoMenuCall;
    modelKey_ = kMenuModelKeyBase | (static_cast<std::uint64_t>(request.site) << 16) | request.index;
    finish(s, none, kFigureDepth);
  }

  // K8 U6: the course card's 3D letters `0x2B6088(x, which)` (the round's and the course's name): each character at its own place of the name's record (entry 0x46E: x and y added to the pose's screen position,
  // x plus the call's; the scale), drawn by the flat draw `0x2589B8` (font 3, mode 0x3B300) with the pose the card wrote: turned about x by the request's angle and lifted 260 sixteenths (`pose[9]`), so a corner is
  // `(gx, gy * squeeze * cos(turn) + 260) / 16 * scale + place`, orthographic (MENU_LETTERS.md 4: squeezed, turned, then lifted). A space keeps its place and draws nothing. One colour word, as the kit's table held it.
  void courseLetters(const view::MenuSceneRequest& request) {
    constexpr std::size_t kFont = 3;
    constexpr float kLift = 260.0f, kSixteenths = 16.0f;
    constexpr std::uint32_t kLettersDepth = 0xFFFFFE;   // the flat draw's Z
    namespace word = view::course_letters_word;
    if (art_.courseCard == nullptr) return;
    const std::uint32_t which = request.words[word::kWhich];
    const MenuLetterFontArt& font = art_.letters.fonts[kFont];
    if (which >= art_.courseCard->nameLetters.size() || font.glyphs.empty()) {
      ++out_.stats.notDrawn[static_cast<std::uint8_t>(MenuPrimitive::LetterGlyph)];
      return;
    }
    const std::string name = resolveMenuText(request.words[word::kText], frame_.textPool, lookup_);
    const auto& places = art_.courseCard->nameLetters[which];
    float x0, turn;
    std::memcpy(&x0, &request.words[word::kX], sizeof x0);
    std::memcpy(&turn, &request.words[word::kTurn], sizeof turn);
    const float lean = core::gameCos(turn);   // `0x2CA7C0` turns by the game's own cosine
    const Rgba colour = plainColourOf(request.words[word::kColour]);
    const Start s = start();
    for (std::size_t k = 0; k < name.size() && k < places.size(); ++k) {
      const unsigned char ch = static_cast<unsigned char>(name[k]);
      if (ch == ' ' || ch < 0x21 || ch - 0x21u >= font.glyphs.size()) continue;
      const std::array<float, 3>& place = places[k];
      for (const MenuLetterTriangleArt& t : font.glyphs[ch - 0x21u].triangles) {
        if (out_.layer.triangles.size() >= kMaxTriangles2d) {
          ++out_.stats.trianglesOverCapacity;
          break;
        }
        Triangle2d tri;
        float* const px[3] = {&tri.x0, &tri.x1, &tri.x2};
        float* const py[3] = {&tri.y0, &tri.y1, &tri.y2};
        for (std::size_t c = 0; c < 3; ++c) {
          *px[c] = static_cast<float>(t.x[c]) / kSixteenths * place[2] + place[0] + x0;
          *py[c] = (static_cast<float>(t.y[c]) * art_.letters.verticalSqueeze * lean + kLift) / kSixteenths * place[2] + place[1];
        }
        tri.colour0 = tri.colour1 = tri.colour2 = colour;
        tri.blend = Blend2d::Alpha;
        out_.layer.triangles.push_back(tri);
      }
    }
    MenuCall none;
    none.anchor = view::MenuAnchor::Centre;
    callIndex_ = kNoMenuCall;
    modelKey_ = kMenuModelKeyBase | (static_cast<std::uint64_t>(request.site) << 16) | request.index;
    finish(s, none, kLettersDepth);
  }

  // `0x259420(string, mode)`: the 3D letters, flat on the screen (docs/formats/MENU_LETTERS.md 3 and 4): per character the glyph's triangles at the pen, then the pen moves by
  // `(advance[c] + advance[next] + 180) * scale / 32` (font 4: 18). A vertex is `(x - y / slant, y * squeeze) / 16 * scale + position`, orthographic; the colour is the table's word at the corner's index plus
  // the mode's bits 8 to 15. The pose (the position after the caller's centring and the scale: the game's record `0x368500`) is not an argument of the call: the screen writes it as floats in `extra[0..2]`
  // (x, y, scale); a call without it (zero scale) is counted and not drawn. Not drawn: the rotating form (mode low nibble 3) and the 3D draw (mode bit 0) [observed; the menus use neither].
  void letters(const MenuCall& c) {
    const std::uint32_t mode = c.ints[1];
    const std::int32_t font = static_cast<std::int32_t>(mode) >> 16;
    const float scale = floatOf(c.extra[2]);
    const bool unsupported = (mode & 1u) != 0 || (mode & 0xFu) == 3 || font < 0 || font >= static_cast<std::int32_t>(art_.letters.fonts.size());
    if (unsupported || !(scale > 0.0f)) {
      if (!unsupported) ++out_.stats.lettersWithoutPose;
      ++out_.stats.notDrawn[static_cast<std::uint8_t>(c.primitive)];
      return;
    }
    const MenuLetterFontArt& f = art_.letters.fonts[static_cast<std::size_t>(font)];
    const std::string text = textOf(c.ints[0]);
    const float constant = font == 4 ? kLetterFontFourConstant : kLetterAdvanceConstant;
    const int slant = static_cast<int>(mode & 0xFu);
    const std::uint32_t colourBase = (mode >> 8) & 0xFFu;
    const Start s = start();
    float x = floatOf(c.extra[0]);
    const float y = floatOf(c.extra[1]);
    if (c.extra[3] == 1) x += letterCentring(f, text, scale);   // the caller centres the string: `0x2596B8(string, font)` added to the pose's x
    for (std::size_t i = 0; i < text.size(); ++i) {
      const unsigned char ch = static_cast<unsigned char>(text[i]);
      if (ch < 0x20 || ch > 0x7E) {   // the routine would index past its tables
        ++out_.stats.glyphsOutOfRange;
        break;
      }
      if (ch != 0x20 && static_cast<std::size_t>(ch - 0x21) < f.glyphs.size()) {
        for (const MenuLetterTriangleArt& t : f.glyphs[static_cast<std::size_t>(ch - 0x21)].triangles) addMeshTriangle(t, slant, art_.letters.verticalSqueeze, x, y, scale, colourBase, std::nullopt);
      }
      if (i + 1 < text.size()) {
        const unsigned char next = static_cast<unsigned char>(text[i + 1]);
        if (next < 0x20 || next > 0x7E) {
          ++out_.stats.glyphsOutOfRange;
          break;
        }
        x += (f.advance[static_cast<std::size_t>(ch - 0x20)] + f.advance[static_cast<std::size_t>(next - 0x20)] + constant) * scale / 32.0f;
      }
    }
    finish(s, c, kTextDepth);   // the flat draw writes Z 0xFFFFFE (MENU_LETTERS.md 4), but with that the fade's fill (0xFFFFFF) dims the title, which the stock frame does not show (1404: 6.08 against 5.84): ordered with the text, as measured
  }

  // `0x275AA8`: the dot lattice, drawn as the game does: each cell is two textured triangles of the oval picture, tinted by the colour word, with the alpha of its vertices (the farther, the more transparent). The 4:3
  // picture sits at the right edge (the piece is anchored right: the items it belongs to are) and a layer wider than 4:3 gets more columns on the left until its left edge is covered (the game's own widescreen patch
  // draws one more copy). Its depth is its nearest vertex's: in front of the scan lines (depth 1), behind everything else. [ours]
  void dotLattice(const MenuCall& c) {
    if (lattice_ == nullptr || art_.lattice.texture == kNoTexture || art_.lattice.ovalWidth == 0 || art_.lattice.ovalHeight == 0) {
      ++out_.stats.notDrawn[static_cast<std::uint8_t>(c.primitive)];
      return;
    }
    const Start s = start();
    const float shift = anchorShift(view::MenuAnchor::Right, width_);
    std::vector<LatticeCell> cells;
    for (int extra = 0; extra <= kMaxExtraColumns; ++extra) {
      cells = latticeCells(*lattice_, art_.lattice.constants, extra);
      float left = 1e9f;
      for (const LatticeCell& cell : cells) {
        for (const LatticeVertex& v : cell.vertex) left = std::min(left, v.x);
      }
      if (left + shift <= 0.0f) break;
    }
    const float tint[3] = {static_cast<float>(lattice_->colour & 0xFF) / kFull, static_cast<float>((lattice_->colour >> 8) & 0xFF) / kFull, static_cast<float>((lattice_->colour >> 16) & 0xFF) / kFull};
    const float across = static_cast<float>(art_.lattice.ovalWidth), down = static_cast<float>(art_.lattice.ovalHeight);
    float nearest = 0;
    const auto corner = [&](Triangle2d& t, int k, const LatticeVertex& v) {
      float* const px[3] = {&t.x0, &t.x1, &t.x2};
      float* const py[3] = {&t.y0, &t.y1, &t.y2};
      float* const pu[3] = {&t.u0, &t.u1, &t.u2};
      float* const pv[3] = {&t.v0, &t.v1, &t.v2};
      Rgba* const pc[3] = {&t.colour0, &t.colour1, &t.colour2};
      *px[k] = v.x, *py[k] = v.y;
      *pu[k] = v.u / across, *pv[k] = v.v / down;
      *pc[k] = Rgba{tint[0], tint[1], tint[2], static_cast<float>(v.alpha) / kFull};   // the pass multiplies the texel by the tint and clamps, as the chip does
      nearest = std::max(nearest, v.depth);
    };
    for (const LatticeCell& cell : cells) {
      bool finite = true;
      for (const LatticeVertex& v : cell.vertex) finite = finite && std::fabs(v.x) < kLatticeLargestCoordinate && std::fabs(v.y) < kLatticeLargestCoordinate;
      if (!finite) continue;   // not finite or absurd: not drawn
      for (const std::array<int, 3>& strip : {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{1, 2, 3}}) {
        Triangle2d t;
        t.texture = art_.lattice.texture;
        t.filter = Filter2d::Linear;
        t.blend = Blend2d::Alpha;
        for (int k = 0; k < 3; ++k) corner(t, k, cell.vertex[static_cast<std::size_t>(strip[static_cast<std::size_t>(k)])]);
        if (out_.layer.triangles.size() >= kMaxTriangles2d) {
          ++out_.stats.trianglesOverCapacity;
          continue;
        }
        out_.layer.triangles.push_back(t);
      }
    }
    MenuCall right = c;
    right.anchor = view::MenuAnchor::Right;
    finish(s, right, static_cast<std::uint32_t>(nearest));
  }

  struct PendingWidth {
    std::uint32_t sprite = ~0u;
    std::int32_t width = 0;
  };

  const view::MenuCallFrame& frame_;
  const MenuLayerArt& art_;
  const MenuTextLookup& lookup_;
  MenuLayerResult& out_;
  const LatticeWords* lattice_;
  CourseCardViewMemo* courseCardMemo_;   // null: the card's view is made for this build alone
  const MenuFigureShape* figure_;         // null: no silhouette is drawn
  float width_;
  bool intro_;   // the frame holds the opening's request: every piece is anchored in the middle
  struct TextEnd {
    float y, x;   // where a text run began (its line) and where its pen ended
  };
  std::vector<TextEnd> textEnds_;
  PendingWidth pendingWidth_;
  std::uint32_t callIndex_ = 0;
  std::uint32_t chainPlace_ = 0;   // the place in the frame's chain of the call or request being built (`MenuPiece::chain`)
  std::uint64_t modelKey_ = 0;   // the key of the model piece being closed (`mesh`)
  std::vector<std::uint32_t> packets_;   // the common file's packet each call's batch is uploaded with (`packetsOf`)
  bool raceFrame_ = false;               // the frame is a race-side screen's (it holds a drawing helper call): its fills lie under the helpers' pieces
  bool exact_ = false;                   // a frame that records its sends, race-side (K8 R7) or a menus' page with the backdrops' slots (K8 U6): its batches' uploads are known (`batchesOf`)
  std::vector<std::uint32_t> uploads_;   // by batch: what its closing call uploads
  std::vector<std::uint32_t> batchOf_;   // by call: its batch
  std::vector<std::uint32_t> letterCallSites_, drawnLetterSites_, unknownSites_, drawnPacketSites_;   // paired by `close`
  std::vector<std::uint32_t> letterColours_;                 // the letters' colour table as the frame's colour calls leave it so far (`colourCall`)
  std::array<std::uint32_t, kColourSaveSlots> colourSlots_{};   // the save slots of those calls
  std::map<std::uint32_t, std::uint32_t> fetched_;            // K8 U6: each colour id the frame fetched (`0x258048`), as the replayed table held it at its last fetch (the card's view reads 0x5C to 0x5F)
  bool courseSetup_ = false;                                  // K8 U6: the frame holds the card's set-up packet `0x27DF70` (the trail's reset)
};

// What the chip's depth test makes of the call order: the piece with the larger depth ends up over the other, whichever was drawn first (equal depths: the earlier call is on top). The pieces are put in that order and their quads and triangles with them.
// [observed: every piece is ordered this way, also the ones drawn after a state that switches the depth test off (the name entry's scan-line tiles are drawn last and stay under everything; the first model, 'a state without the depth test is a barrier', laid them over the picture); the fades' fills need no rule of their own (the fill of a fade step at any alpha, the neutral 0x40 too, is drawn, and it dims what the frame drew after it)]
// The whole-screen fills cut the order into the chain's bands (`menuDrawOrder`); the pieces keep the depth their call gave.
void orderByDepth(MenuLayerResult& out) {
  const std::vector<std::size_t> order = menuDrawOrder(out.pieces);
  std::vector<Quad2d> quads;
  std::vector<Triangle2d> triangles;
  std::vector<MenuPiece> pieces;
  for (const std::size_t i : order) {
    MenuPiece piece = out.pieces[i];
    const std::size_t q = quads.size(), t = triangles.size();
    quads.insert(quads.end(), out.layer.quads.begin() + static_cast<std::ptrdiff_t>(piece.firstQuad), out.layer.quads.begin() + static_cast<std::ptrdiff_t>(piece.firstQuad + piece.quadCount));
    triangles.insert(triangles.end(), out.layer.triangles.begin() + static_cast<std::ptrdiff_t>(piece.firstTriangle), out.layer.triangles.begin() + static_cast<std::ptrdiff_t>(piece.firstTriangle + piece.triangleCount));
    for (std::size_t k = t; k < triangles.size(); ++k) triangles[k].quadsBefore = static_cast<std::uint32_t>(quads.size());   // a piece's triangles are over its own quads and under the pieces after it
    piece.firstQuad = q;
    piece.firstTriangle = t;
    pieces.push_back(piece);
  }
  out.layer.quads = std::move(quads);
  out.layer.triangles = std::move(triangles);
  out.pieces = std::move(pieces);
}

}  // namespace

std::vector<std::size_t> menuDrawOrder(const std::vector<MenuPiece>& pieces) {
  // The band of each piece: the number of fills before it in the chain. A fill shares the band of the pieces between the fill before it and itself, at that band's bottom. No bands in a frame whose fills stay
  // at their depth.
  const bool byDepthAlone = std::any_of(pieces.begin(), pieces.end(), [](const MenuPiece& p) { return p.stopsScreenFills; });
  std::vector<std::uint32_t> fills;
  if (!byDepthAlone) {
    for (const MenuPiece& p : pieces) {
      if (p.coversLaterCalls) fills.push_back(p.chain);
    }
    std::sort(fills.begin(), fills.end());
  }
  std::vector<std::uint32_t> band(pieces.size(), 0);
  for (std::size_t i = 0; i < pieces.size(); ++i) band[i] = static_cast<std::uint32_t>(std::lower_bound(fills.begin(), fills.end(), pieces[i].chain) - fills.begin());
  std::vector<std::size_t> order(pieces.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    if (band[a] != band[b]) return band[a] > band[b];   // the band after the last fill first: last in the chain, first drawn
    const bool fillA = !byDepthAlone && pieces[a].coversLaterCalls, fillB = !byDepthAlone && pieces[b].coversLaterCalls;
    if (fillA != fillB) return fillA;   // the fill at the bottom of its band: under the pieces before it in the chain
    if (pieces[a].depth != pieces[b].depth) return pieces[a].depth < pieces[b].depth;
    if (pieces[a].chain != pieces[b].chain) return pieces[a].chain > pieces[b].chain;   // equal depths: the earlier in the chain ends up on top (a label over its shadow and over the disc drawn after it)
    return a > b;   // the same place (the pieces of one call or request): the piece made first on top
  });
  return order;
}

float menuLayerWidth(std::uint32_t outputWidth, std::uint32_t outputHeight) {
  if (outputWidth == 0 || outputHeight == 0) return kLayer2dWidth;
  const float aspect = static_cast<float>(outputWidth) / static_cast<float>(outputHeight);
  const float wide = std::round(kLayer2dShownRows * aspect);
  return std::min(std::max(wide, kLayer2dWidth), kLayer2dMaxWidth);
}

MenuLayerResult buildMenuLayer(const view::MenuCallFrame& frame, const MenuLayerArt& art, const MenuTextLookup& text, float width, const LatticeWords* lattice, const MenuAnchorMemory* memory,
                               CourseCardViewMemo* courseCardMemo, const MenuFigureShape* figure) {
  MenuLayerResult out;
  out.layer.width = validLayer2dWidth(width) && width == std::floor(width) ? width : kLayer2dWidth;
  Builder builder(frame, art, text, out, lattice, out.layer.width, courseCardMemo, figure);
  std::uint32_t index = 0;
  for (const view::MenuCall& call : frame.calls) builder.call(call, index++);
  for (const view::MenuSceneRequest& scene : frame.scenes) builder.scene(scene);
  builder.close();
  orderByDepth(out);
  applyMenuAnchors(out.layer, out.pieces, memory);
  return out;
}

}  // namespace kamata::render::menu
