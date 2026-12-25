// The menus' layer builder over made-up frames (src/render/menu): what a sprite, a text run, a fill and a line make, the narrowed sprite, the text's cursor rules, and the anchors on a layer wider than 4:3.
// No byte of the game is in it; the check against the oracle's calls is `menu_layer_unit` (menu_layer_trace_test.cpp).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <exception>
#include <string>

#include "render/menu/menu_anchor.h"
#include "render/menu/menu_layer.h"
#include "view/menu_calls.h"
#include "view/menu_colour_table.h"
#include "view/menu_scene_kinds.h"

using namespace kamata;
using namespace kamata::render;
using namespace kamata::render::menu;

int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

namespace {

constexpr TextureId kSheet{0x80000001u};
constexpr std::uint32_t kWhite = 0x80808080u;

MenuLayerArt makeArt() {
  MenuLayerArt art;
  art.sprites.push_back({5, 7, 10, 4, kSheet});
  art.sprites.push_back({0, 0, 640, 448, kSheet});
  art.sprites.push_back({0, 0, 8, 8, kNoTexture});
  MenuFontArt font;
  font.cellWidth = 10;
  font.cellHeight = 12;
  font.cellsPerRow = 8;
  font.advance.fill(8);
  font.texture = kSheet;
  art.fonts.push_back(font);
  art.fonts.push_back(font);   // descriptor 1: the fixed-point form of font 101
  return art;
}

view::MenuCall call(view::MenuPrimitive p, std::initializer_list<std::uint32_t> ints) {
  view::MenuCall c;
  c.primitive = p;
  std::size_t i = 0;
  for (const std::uint32_t v : ints) c.ints[i++] = v;
  c.intCount = static_cast<std::uint8_t>(i);
  return c;
}

const MenuTextLookup kLookup = [](std::uint32_t word) { return word == 0x1000 ? std::string("AB") : word == 0x1001 ? std::string("A\nB") : word == 0x1002 ? std::string("A\x07" "B") : std::string{}; };

// The builder's result with the pieces back in the order of their calls (the builder puts them in the order the depth test gives them; the tests of one piece's own shape read them by call).
MenuLayerResult buildInCallOrder(const view::MenuCallFrame& frame, const MenuLayerArt& art, const MenuTextLookup& lookup, float width) {
  MenuLayerResult r = buildMenuLayer(frame, art, lookup, width);
  std::vector<MenuPiece> pieces = r.pieces;
  std::stable_sort(pieces.begin(), pieces.end(), [](const MenuPiece& a, const MenuPiece& b) { return a.call < b.call; });
  std::vector<Quad2d> quads;
  std::vector<Triangle2d> triangles;
  for (MenuPiece& p : pieces) {
    quads.insert(quads.end(), r.layer.quads.begin() + static_cast<std::ptrdiff_t>(p.firstQuad), r.layer.quads.begin() + static_cast<std::ptrdiff_t>(p.firstQuad + p.quadCount));
    triangles.insert(triangles.end(), r.layer.triangles.begin() + static_cast<std::ptrdiff_t>(p.firstTriangle), r.layer.triangles.begin() + static_cast<std::ptrdiff_t>(p.firstTriangle + p.triangleCount));
    p.firstQuad = quads.size() - p.quadCount;
    p.firstTriangle = triangles.size() - p.triangleCount;
  }
  r.layer.quads = std::move(quads);
  r.layer.triangles = std::move(triangles);
  r.pieces = std::move(pieces);
  return r;
}

void testSprite() {
  view::MenuCallFrame frame;
  frame.calls.push_back(call(view::MenuPrimitive::Sprite, {0, 100, 50, 0xFFFFFF, 1, 0x20404080u}));
  frame.calls.push_back(call(view::MenuPrimitive::Sprite, {0, 100, 50, 0xFFFFFF, 0, kWhite}));
  frame.calls.push_back(call(view::MenuPrimitive::Sprite, {2, 0, 0, 0, 1, kWhite}));    // no picture
  frame.calls.push_back(call(view::MenuPrimitive::Sprite, {99, 0, 0, 0, 1, kWhite}));   // not in the table
  const MenuLayerResult r = buildInCallOrder(frame, makeArt(), kLookup, 640.0f);
  CHECK(r.layer.quads.size() == 2 && r.stats.spritesWithoutPicture == 2);
  const Quad2d& q = r.layer.quads[0];
  CHECK(q.x == 104.0f && q.y == 56.0f && q.width == 10.0f && q.height == 4.0f);   // x - 1 + record
  CHECK(q.u0 == 0.0f && q.v0 == 0.0f && q.u1 == 1.0f && q.v1 == 1.0f && q.texture == kSheet && q.filter == Filter2d::Point);
  CHECK(q.colour.red == 1.0f && q.colour.green == 0.5f && q.colour.alpha == 0.25f && q.blend == Blend2d::Alpha);
  CHECK(r.layer.quads[1].blend == Blend2d::Opaque && r.layer.quads[1].colour.alpha == 1.0f);   // flag 0: no blend
  // a coordinate is a short: the register's upper half is not part of it
  view::MenuCallFrame wide;
  wide.calls.push_back(call(view::MenuPrimitive::Sprite, {0, 0xABCD0000u | 0xFFF0u, 20, 0, 1, kWhite}));
  CHECK(buildInCallOrder(wide, makeArt(), kLookup, 640.0f).layer.quads[0].x == -16.0f + 5.0f - 1.0f);
}

// The mode band: its sprite is drawn over the picture the frame's request (kind 0x20: item, frame; 0x21 the red and green exchanged) names, and is empty, never another sprite's picture, when there is none.
void testModeBand() {
  MenuLayerArt art = makeArt();
  art.sprites.push_back({0, 112, 640, 160, kSheet});   // sprite 3: has a (wrong) static picture, as the host might hold one
  art.modePictures.sprite = 3;
  art.modePictures.items = 2;
  art.modePictures.frames = 3;
  art.modePictures.textures.assign(6, kNoTexture);
  art.modePictures.swapped.assign(6, kNoTexture);
  art.modePictures.textures[1 * 3 + 2] = TextureId{0x80000010u};
  art.modePictures.swapped[0] = TextureId{0x80000011u};
  view::MenuCallFrame frame;
  frame.calls.push_back(call(view::MenuPrimitive::Sprite, {3, 0, 0, 0xFFFFFF, 1, kWhite}));
  // no request: empty, counted
  MenuLayerResult none = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(none.layer.quads.empty());
  CHECK(none.stats.modePicturesMissing == 1);
  CHECK(none.stats.spritesWithoutPicture == 0);
  view::MenuSceneRequest request;
  request.kind = static_cast<std::uint16_t>(view::MenuSceneKind::Picture);
  request.words[0] = 1;
  request.words[1] = 2;
  frame.scenes.push_back(request);
  MenuLayerResult shown = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(shown.layer.quads.size() == 1);
  CHECK(shown.layer.quads[0].texture == TextureId{0x80000010u});
  CHECK(shown.layer.quads[0].width == 640.0f && shown.layer.quads[0].height == 160.0f);
  CHECK(shown.layer.quads[0].y == 111.0f);
  // a picture the host did not make for this frame: empty, and not the static picture of the sprite
  frame.scenes[0].words[1] = 1;
  MenuLayerResult missing = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(missing.layer.quads.empty());
  CHECK(missing.stats.modePicturesMissing == 1);
  // an item or frame past the table is empty too
  frame.scenes[0].words[0] = 9;
  CHECK(buildInCallOrder(frame, art, kLookup, 640.0f).layer.quads.empty());
  // the exit row: a 0x21 request after the picture's picks the exchanged palette's picture
  frame.scenes[0].words[0] = 0;
  frame.scenes[0].words[1] = 0;
  view::MenuSceneRequest swizzle;
  swizzle.kind = static_cast<std::uint16_t>(view::MenuSceneKind::PictureSwizzle);
  frame.scenes.push_back(swizzle);
  const MenuLayerResult swapped = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(swapped.layer.quads.size() == 1 && swapped.layer.quads[0].texture == TextureId{0x80000011u});
  // a wide layer: the picture keeps its size in the middle, and its first and last texel column are carried to the edges (the arrows and the title are other pieces)
  const MenuLayerResult wide = buildInCallOrder(frame, art, kLookup, 853.0f);   // extra 213: 106 on the left, 107 on the right
  CHECK(wide.layer.quads.size() == 3);
  if (wide.layer.quads.size() == 3) {
    const Quad2d& l = wide.layer.quads[0];
    const Quad2d& m = wide.layer.quads[1];
    const Quad2d& r = wide.layer.quads[2];
    CHECK(m.width == 640.0f && m.x == -1.0f + 106.0f && m.u0 == 0.0f && m.u1 == 1.0f);   // the sprite's own place less one pixel, shifted to the middle, not stretched
    CHECK(l.x == -1.0f && l.x + l.width == m.x && l.u0 == 0.0f && l.u1 == 1.0f / 640.0f && l.texture == m.texture);
    CHECK(r.x == m.x + m.width && r.x + r.width == 853.0f && r.u0 == 1.0f - 1.0f / 640.0f && r.u1 == 1.0f);
    CHECK(wide.pieces[0].anchor == view::MenuAnchor::Centre);
  }
  CHECK(buildInCallOrder(frame, art, kLookup, 640.0f).layer.quads.size() == 1);   // at 4:3 the band is the one quad, as before
  // a frame with no mode sprite in the art draws sprite 3 as a plain sprite
  art.modePictures.sprite = ~0u;
  CHECK(buildInCallOrder(frame, art, kLookup, 640.0f).layer.quads[0].texture == kSheet);
}

// The information line's glyphs (a 16 by 16 cell of sprite 0's picture, 32 across): a short line (two glyphs) moves with the centre group on a wide layer, like a long one, so a line does not jump as it is typed.
void testInfoGlyphs() {
  MenuLayerArt art = makeArt();
  art.sprites[0] = {0, 0, 512, 304, kSheet};   // the glyph sheet
  view::MenuCallFrame frame;
  frame.calls.push_back(call(view::MenuPrimitive::InfoGlyph, {0x41, 30, 374, 0x7F000000u}));   // cell (1, 2)
  frame.calls.push_back(call(view::MenuPrimitive::InfoGlyph, {0x42, 41, 374, 0x7F000000u}));
  view::MenuCall centre = call(view::MenuPrimitive::Fill, {0, 0x80808080u, 1, 1});   // a piece touching the line, mid-screen: the rule centres it
  centre.extra = {200, 350, 240, 30};
  frame.calls.push_back(centre);
  const MenuLayerResult r = buildInCallOrder(frame, art, kLookup, 853.0f);
  CHECK(r.layer.quads.size() == 3);
  if (r.layer.quads.size() != 3) return;
  const Quad2d& g = r.layer.quads[0];  CHECK(g.x == 30.0f + 106.0f && g.y == 374.0f && g.width == 16.0f && g.height == 16.0f);
  CHECK(g.u0 == 1.0f * 16.0f / 512.0f && g.u1 == 2.0f * 16.0f / 512.0f && g.v0 == 2.0f * 16.0f / 304.0f);
  // the line takes the box's whole text width as its extent, so it is in the centre group whatever its length: every glyph moves by the same 106
  CHECK(r.layer.quads[1].x == 41.0f + 106.0f);
  CHECK(r.layer.quads[2].x == 200.0f + 106.0f);
  // a code past the sheet draws nothing
  view::MenuCallFrame past;
  past.calls.push_back(call(view::MenuPrimitive::InfoGlyph, {32 * 19, 30, 374, 0x7F000000u}));
  CHECK(buildInCallOrder(past, art, kLookup, 640.0f).layer.quads.empty());
}

// K8, the information line at 16:9: a glyph that ends past the text area's right edge (600) made its box 30 to 606 or more, as wide as a stretched piece, so the rule stretched that one glyph and sent it to the far
// right ("...trophies and medals yo" and a lone "u"). Every glyph of one line, whatever its end, takes the line's anchor.
void testInfoLineOneAnchor() {
  MenuLayerArt art = makeArt();
  art.sprites[0] = {0, 0, 512, 304, kSheet};
  view::MenuCallFrame frame;
  const std::uint32_t xs[] = {30, 300, 570, 586, 592, 600};   // the last three end at 602, 608 and 616
  for (const std::uint32_t x : xs) frame.calls.push_back(call(view::MenuPrimitive::InfoGlyph, {0x41, x, 374, 0x7F000000u}));
  const MenuLayerResult r = buildInCallOrder(frame, art, kLookup, 853.0f);
  CHECK(r.pieces.size() == 6 && r.layer.quads.size() == 6);
  if (r.pieces.size() != 6 || r.layer.quads.size() != 6) return;
  for (std::size_t i = 0; i < 6; ++i) {
    CHECK(r.pieces[i].anchor == view::MenuAnchor::Centre);
    CHECK(r.layer.quads[i].x == static_cast<float>(xs[i]) + 106.0f && r.layer.quads[i].width == 16.0f);
  }
}

// The list's arrow: a flat triangle, tip at 5/6 of the size for up and down, the whole size for left and right, the base size across.
void testArrow() {
  MenuLayerArt art = makeArt();
  view::MenuCallFrame frame;
  frame.calls.push_back(call(view::MenuPrimitive::Unnamed274810, {0x56, 0xC2, 28, 2, 0x80000000u}));
  const MenuLayerResult left = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(left.layer.triangles.size() == 1);
  if (left.layer.triangles.size() != 1) return;
  const Triangle2d& t = left.layer.triangles[0];
  CHECK(t.x0 == 86.0f - 28.0f && t.y0 == 194.0f && t.x1 == 86.0f && t.y1 == 194.0f - 14.0f && t.x2 == 86.0f && t.y2 == 194.0f + 14.0f);
  CHECK(t.blend == Blend2d::Opaque && t.colour0.alpha == 1.0f && t.colour0.red == 0.0f);
  frame.calls[0] = call(view::MenuPrimitive::Unnamed274810, {100, 100, 28, 0, 0x80000000u});   // up: tip 28 * 5 / 6 = 23 above
  const MenuLayerResult upResult = buildInCallOrder(frame, art, kLookup, 640.0f);
  const Triangle2d& up = upResult.layer.triangles[0];
  CHECK(up.x0 == 100.0f && up.y0 == 100.0f - 23.0f && up.x1 == 86.0f && up.x2 == 114.0f && up.y1 == 100.0f);
  frame.calls[0] = call(view::MenuPrimitive::Unnamed274810, {100, 100, 28, 7, 0x80000000u});   // a direction the routine has no case for: not drawn, counted
  const MenuLayerResult bad = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(bad.layer.triangles.empty() && bad.stats.notDrawn.size() == 1);
}

// A sprite call with a frame shift (`extra[0]`, pixels along the row: the class and round screen's words) shows that cell of the strip; without a strip it is not drawn, never the sprite's own cell.
void testShiftedSprite() {
  MenuLayerArt art = makeArt();   // sprite 0: 10 by 4
  view::MenuCallFrame frame;
  view::MenuCall shifted = call(view::MenuPrimitive::Sprite, {0, 100, 50, 0xFFFFFF, 1, kWhite});
  shifted.extra[0] = 20;
  frame.calls.push_back(shifted);
  const MenuLayerResult none = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(none.layer.quads.empty() && none.stats.shiftedSpritesWithoutStrip == 1);
  art.sprites[0].strip = TextureId{0x80000020u};
  art.sprites[0].stripWidth = 40;
  const MenuLayerResult shown = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(shown.layer.quads.size() == 1);
  if (shown.layer.quads.size() != 1) return;
  CHECK(shown.layer.quads[0].texture == TextureId{0x80000020u} && shown.layer.quads[0].u0 == 0.5f && shown.layer.quads[0].u1 == 0.75f && shown.layer.quads[0].width == 10.0f);
  frame.calls[0].extra[0] = 36;   // past the end of the strip
  CHECK(buildInCallOrder(frame, art, kLookup, 640.0f).layer.quads.empty());
  frame.calls[0].extra[0] = 0;    // no shift: the strip's first cell
  const MenuLayerResult first = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(first.layer.quads.size() == 1 && first.layer.quads[0].texture == TextureId{0x80000020u} && first.layer.quads[0].u0 == 0.0f && first.layer.quads[0].u1 == 0.25f);
  art.sprites[0].texture = kNoTexture;   // a sprite with only a strip (the shifted sprite has no static picture) draws from it
  CHECK(buildInCallOrder(frame, art, kLookup, 640.0f).layer.quads.size() == 1);
  art.sprites[0].strip = kNoTexture;     // and with neither picture, nothing
  CHECK(buildInCallOrder(frame, art, kLookup, 640.0f).layer.quads.empty());
  art.sprites[0].texture = kSheet;       // no strip, no shift: the sprite's own cell
  CHECK(buildInCallOrder(frame, art, kLookup, 640.0f).layer.quads[0].texture == kSheet);
}

// Pieces of one row within `kJoinGap` of each other move together (the hint strip's glyph, divider and label): alone the first would stay at the left edge and the second be centred, and the gap between them would grow.
void testJoinGap() {
  MenuLayerArt art = makeArt();
  view::MenuCallFrame frame;
  view::MenuCall a = call(view::MenuPrimitive::Fill, {0, 0x80808080u, 1, 1});
  a.extra = {100, 400, 100, 20};   // 100..200: centre 150, alone Left
  view::MenuCall b = call(view::MenuPrimitive::Fill, {0, 0x80808080u, 1, 1});
  b.extra = {210, 400, 190, 20};   // 210..400: centre 305, alone Centre; 10 apart from a
  frame.calls.push_back(a);
  frame.calls.push_back(b);
  const MenuLayerResult joined = buildInCallOrder(frame, art, kLookup, 853.0f);
  CHECK(joined.layer.quads.size() == 2 && joined.layer.quads[1].x - joined.layer.quads[0].x == 110.0f);   // the 4:3 distance is kept
  frame.calls[1].extra[0] = 230;   // 30 apart: two groups
  const MenuLayerResult split = buildInCallOrder(frame, art, kLookup, 853.0f);
  CHECK(split.layer.quads.size() == 2 && split.layer.quads[0].x == 100.0f && split.layer.quads[1].x == 230.0f + 106.0f);
}

// A composition that runs across the middle of the screen stays one group, centred, wherever its centre falls (the class and round screen: ring 28 to 213, list to 382, centre 205): sliding its left part
// a few pixels must not move the group from one side to the other. A cluster that only just reaches the middle stays at its edge.
void testStraddlingCluster() {
  const MenuLayerArt art = makeArt();
  const auto compose = [&](std::uint32_t ringLeft, std::uint32_t rightEdge) {
    view::MenuCallFrame frame;
    view::MenuCall a = call(view::MenuPrimitive::Fill, {0, 0x80808080u, 1, 1});
    a.extra = {ringLeft, 100, 185, 20};
    view::MenuCall b = call(view::MenuPrimitive::Fill, {0, 0x80808080u, 1, 1});
    b.extra = {215, 100, rightEdge - 215, 20};   // 2 pixels from a: one cluster
    frame.calls = {a, b};
    return buildInCallOrder(frame, art, kLookup, 853.0f);
  };
  for (const std::uint32_t ringLeft : {28u, 36u, 46u, 60u}) {   // the centre crosses the band's edge between 36 and 46
    const MenuLayerResult r = compose(ringLeft, 382);
    CHECK(r.pieces[0].anchor == view::MenuAnchor::Centre && r.pieces[1].anchor == view::MenuAnchor::Centre);
  }
  const MenuLayerResult edge = compose(28, 325);   // reaches 5 pixels past the middle: not across it
  CHECK(edge.pieces[0].anchor == view::MenuAnchor::Left && edge.pieces[1].anchor == view::MenuAnchor::Left);
}

// What an information box holds is one cluster, whatever it holds this tick (D1448): a hint strip of three entries one tick and two the next keeps its anchor, and the arrow marks at the bar's ends keep theirs (Left
// and Right: they are not content). A thin line that starts at an edge stretches at every length; one that does not touch an edge is placed like any piece.
void testPanelAndLines() {
  const MenuLayerArt art = makeArt();
  const auto fill = [](std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) {
    view::MenuCall c = call(view::MenuPrimitive::Fill, {0, 0x80808080u, 1, 1});
    c.extra = {x, y, w, h};
    return c;
  };
  const auto strip = [&](bool third) {
    view::MenuCallFrame frame;
    frame.calls = {fill(0, 336, 640, 112), fill(30, 374, 570, 16), fill(45, 422, 14, 14), fill(96, 424, 68, 16), fill(192, 424, 98, 16), fill(26, 398, 5, 4), fill(610, 398, 5, 4)};
    if (third) frame.calls.push_back(fill(326, 424, 134, 16));
    return buildInCallOrder(frame, art, kLookup, 853.0f);
  };
  const MenuLayerResult three = strip(true), two = strip(false);
  const auto anchorAt = [](const MenuLayerResult& r, std::uint32_t call) {
    for (const MenuPiece& p : r.pieces) {
      if (p.call == call) return p.anchor;
    }
    return view::MenuAnchor::Default;
  };
  CHECK(anchorAt(three, 0) == view::MenuAnchor::Stretch);
  for (std::uint32_t c : {1u, 2u, 3u, 4u}) CHECK(anchorAt(three, c) == view::MenuAnchor::Centre && anchorAt(two, c) == view::MenuAnchor::Centre);
  CHECK(anchorAt(two, 5) == view::MenuAnchor::Left && anchorAt(two, 6) == view::MenuAnchor::Right);   // the arrow marks: not content
  view::MenuCallFrame lines;
  lines.calls = {fill(0, 176, 260, 2), fill(380, 206, 260, 2), fill(50, 50, 540, 2), fill(0, 176, 260, 20)};
  const MenuLayerResult l = buildInCallOrder(lines, art, kLookup, 853.0f);
  CHECK(anchorAt(l, 0) == view::MenuAnchor::Stretch && anchorAt(l, 1) == view::MenuAnchor::Stretch);
  CHECK(anchorAt(l, 2) == view::MenuAnchor::Centre);   // 50 to 590: centred, not at an edge
  CHECK(anchorAt(l, 3) != view::MenuAnchor::Stretch);  // thick: a block, placed like one
}

// A piece whose anchor changes moves toward the new shift by `kEaseStep` of the extra width a tick, from the memory of the tick before; a piece the memory does not hold, or that has moved far, takes its anchor's
// shift at once; at 640 nothing moves.
void testEasing() {
  const MenuLayerArt art = makeArt();
  view::MenuCallFrame frame;
  view::MenuCall a = call(view::MenuPrimitive::Fill, {0, 0x80808080u, 1, 1});
  a.extra = {28, 100, 40, 20};   // a lone piece at the left: Left
  frame.calls = {a};
  const MenuLayerResult plain = buildMenuLayer(frame, art, kLookup, 853.0f);
  CHECK(plain.pieces.size() == 1 && plain.pieces[0].anchor == view::MenuAnchor::Left && plain.pieces[0].fraction == 0.0f);
  const float x = plain.layer.quads[0].x;
  MenuAnchorMemory memory;
  memory.pieces[plain.pieces[0].key] = {1.0f, plain.pieces[0].x0, plain.pieces[0].y0};   // last tick it was at the right edge
  const MenuLayerResult eased = buildMenuLayer(frame, art, kLookup, 853.0f, nullptr, &memory);
  CHECK(eased.pieces[0].fraction == 1.0f - kEaseStep);
  CHECK(eased.layer.quads[0].x == x + std::floor((1.0f - kEaseStep) * 213.0f));
  const MenuLayerResult next = buildMenuLayer(frame, art, kLookup, 853.0f, nullptr, &(memory = rememberMenuAnchors(eased.pieces, 0)));
  CHECK(std::fabs(next.pieces[0].fraction - (1.0f - 2.0f * kEaseStep)) < 1e-6f);
  memory.pieces[plain.pieces[0].key].x0 += 100.0f;   // moved far since: another thing in the slot
  CHECK(buildMenuLayer(frame, art, kLookup, 853.0f, nullptr, &memory).pieces[0].fraction == 0.0f);
  memory.pieces.clear();
  CHECK(buildMenuLayer(frame, art, kLookup, 853.0f, nullptr, &memory).pieces[0].fraction == 0.0f);
  memory.pieces[plain.pieces[0].key] = {1.0f, plain.pieces[0].x0, plain.pieces[0].y0};
  CHECK(buildMenuLayer(frame, art, kLookup, 640.0f, nullptr, &memory).layer.quads[0].x == x);   // at 4:3 nothing moves
}

void testNarrowedSprite() {
  view::MenuCallFrame frame;
  frame.calls.push_back(call(view::MenuPrimitive::SpriteWidth, {0, 0, 0, 4}));
  frame.calls.push_back(call(view::MenuPrimitive::Sprite, {0, 0, 0, 0, 1, kWhite}));
  frame.calls.push_back(call(view::MenuPrimitive::Sprite, {0, 0, 0, 0, 1, kWhite}));   // the override lasts one call
  const MenuLayerResult r = buildInCallOrder(frame, makeArt(), kLookup, 640.0f);
  CHECK(r.layer.quads.size() == 2);
  CHECK(r.layer.quads[0].width == 4.0f && r.layer.quads[0].u1 == 0.4f);
  CHECK(r.layer.quads[1].width == 10.0f && r.layer.quads[1].u1 == 1.0f);
}

// K8, the ending at 16:9: the staff roll's names (the text sites of view::ending_roll) go Centre with the bars, as one 4:3 composition; the cluster rule would put a name near the left edge Left. A text call at another
// site keeps the rule's anchor.
void testEndingRollAnchor() {
  MenuLayerArt art = makeArt();
  art.rollFonts[0] = art.fonts[0];   // descriptor 0 is the roll's font in this made-up art
  constexpr std::uint32_t kRollSite = 0x247608, kOtherSite = 0x24760C;
  view::MenuCallFrame frame;
  view::MenuCall bars = call(view::MenuPrimitive::DirectPacket, {0x238E48});
  frame.calls.push_back(bars);
  view::MenuCall roll = call(view::MenuPrimitive::Text, {0, 40, 100, 0x1000, kWhite});
  roll.site = kRollSite;
  frame.calls.push_back(roll);
  view::MenuCall other = call(view::MenuPrimitive::Text, {0, 40, 200, 0x1000, kWhite});
  other.site = kOtherSite;
  frame.calls.push_back(other);
  const MenuLayerResult r = buildInCallOrder(frame, art, kLookup, 853.0f);
  CHECK(r.pieces.size() == 3);
  if (r.pieces.size() != 3) return;
  const MenuPiece &barsPiece = r.pieces[0], &rollPiece = r.pieces[1], &otherPiece = r.pieces[2];
  CHECK(barsPiece.anchor == view::MenuAnchor::Centre && rollPiece.anchor == view::MenuAnchor::Centre);
  CHECK(otherPiece.anchor == view::MenuAnchor::Left);   // the rule's: near the left edge
  const float centreShift = anchorShift(view::MenuAnchor::Centre, 853.0f);
  CHECK(centreShift == 106.0f);
  CHECK(r.layer.quads[rollPiece.firstQuad].x == 40.0f + centreShift && r.layer.quads[rollPiece.firstQuad + 1].x == 48.0f + centreShift);
  CHECK(r.layer.quads[otherPiece.firstQuad].x == 40.0f);
}

void testText() {
  const MenuLayerArt art = makeArt();
  view::MenuCallFrame frame;
  frame.calls.push_back(call(view::MenuPrimitive::Text, {0, 20, 30, 0x1000, kWhite}));
  MenuLayerResult r = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(r.layer.quads.size() == 2 && r.stats.unresolvedText == 0);
  // 'A' is character 0x41: index 33, column 1, row 4 of a grid 8 cells across and 12 rows down
  CHECK(r.layer.quads[0].x == 20.0f && r.layer.quads[0].y == 30.0f && r.layer.quads[0].width == 10.0f && r.layer.quads[0].height == 12.0f);
  CHECK(r.layer.quads[0].u0 == 1.0f / 8.0f && r.layer.quads[0].u1 == 2.0f / 8.0f && r.layer.quads[0].v0 == 4.0f / 12.0f && r.layer.quads[0].v1 == 5.0f / 12.0f);
  CHECK(r.layer.quads[1].x == 28.0f);   // the advance
  // a newline goes to x 100 and down by the cell's height
  frame.calls[0].ints[3] = 0x1001;
  r = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(r.layer.quads.size() == 2 && r.layer.quads[1].x == 100.0f && r.layer.quads[1].y == 42.0f);
  // the narrow toggle (7): a glyph after it is moved half the cell's excess over its advance to the right, and the cursor then steps the cell less 4
  frame.calls[0].ints[3] = 0x1002;
  r = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(r.layer.quads.size() == 2 && r.layer.quads[0].x == 20.0f && r.layer.quads[1].x == 28.0f + 1.0f);
  frame.calls[0].ints[3] = 0x1000;
  // the fixed-point form of the font (100 + 1: the routine's plain form runs to font 100): x in sixteenths, y in eighths
  frame.calls[0].ints[0] = 101;
  frame.calls[0].ints[1] = 20 * 16;
  frame.calls[0].ints[2] = 30 * 8;
  r = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(r.layer.quads.size() == 2 && r.layer.quads[0].x == 20.0f && r.layer.quads[0].y == 30.0f);
  frame.calls[0].ints[1] = 20 * 16 + 7;   // a fraction of a pixel goes to the nearest whole pixel (7/16 down, 4/8 up)
  frame.calls[0].ints[2] = 30 * 8 + 4;
  r = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(r.layer.quads[0].x == 20.0f && r.layer.quads[0].y == 31.0f);
  // runtime text comes from the frame's pool
  view::MenuCallFrame pooled;
  pooled.textPool = {'X', 'Y', 'Z', 0};
  pooled.calls.push_back(call(view::MenuPrimitive::Text, {0, 0, 0, view::text_ref::runtime(1), kWhite}));
  CHECK(buildInCallOrder(pooled, art, kLookup, 640.0f).layer.quads.size() == 2);
  // an unknown string is counted; a font with no picture draws nothing and is counted
  frame.calls[0] = call(view::MenuPrimitive::Text, {0, 0, 0, 0x2000, kWhite});
  r = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(r.layer.quads.empty() && r.stats.unresolvedText == 1);
  frame.calls[0] = call(view::MenuPrimitive::Text, {7, 0, 0, 0x1000, kWhite});
  r = buildInCallOrder(frame, art, kLookup, 640.0f);
  CHECK(r.layer.quads.empty() && r.stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::Text)) == 1);
}

void testFillAndLine() {
  view::MenuCallFrame frame;
  view::MenuCall fill = call(view::MenuPrimitive::Fill, {0, 0x40CCCCCCu, 0, 1});
  frame.calls.push_back(fill);   // no rectangle
  fill.extra = {10, 20, 30, 40};
  frame.calls.push_back(fill);
  frame.calls.push_back(call(view::MenuPrimitive::GradientLine, {10, 10, 50, 10, 0x80CCCCCCu, 0x80000000u, 0}));   // a horizontal line: a quad two lines of the frame thick
  frame.calls.push_back(call(view::MenuPrimitive::LinePacket, {7, 10, 7, 60, kWhite, kWhite, 1}));                   // a vertical one: a pixel across
  frame.calls.push_back(call(view::MenuPrimitive::GradientLine, {0, 0, 10, 10, kWhite, kWhite, 0}));                  // a slanted one: two triangles
  frame.calls.push_back(call(view::MenuPrimitive::GradientLine, {5, 5, 5, 5, kWhite, kWhite, 0}));                   // empty
  const MenuLayerResult r = buildInCallOrder(frame, makeArt(), kLookup, 640.0f);
  CHECK(r.stats.fillsWithoutRectangle == 1 && r.layer.quads.size() == 2 && r.layer.triangles.size() == 4);
  CHECK(r.layer.quads[0].x == 10.0f && r.layer.quads[0].height == 40.0f && r.layer.quads[0].colour.alpha == 0.5f && r.layer.quads[0].texture == kNoTexture);
  CHECK(r.layer.quads[0].colour.red == 0xCC / 255.0f);   // an untextured colour is 8-bit: 0xCC is 0.8, not 1.6
  // the horizontal line shaded from one colour to another is two triangles (a quad has one colour); the vertical line of one colour is a quad a pixel across
  CHECK(r.layer.quads[1].x == 7.0f && r.layer.quads[1].width == 1.0f && r.layer.quads[1].height == 50.0f);
  frame.calls.clear();
  frame.calls.push_back(call(view::MenuPrimitive::GradientLine, {10, 10, 50, 10, kWhite, kWhite, 0}));
  const MenuLayerResult flat = buildInCallOrder(frame, makeArt(), kLookup, 640.0f);
  CHECK(flat.layer.quads.size() == 1 && flat.layer.quads[0].x == 10.0f && flat.layer.quads[0].width == 40.0f && flat.layer.quads[0].height == 2.0f);
}

// What the chip's depth test makes of the call order: the larger depth ends over the smaller, the earlier call over the later at equal depth, whatever state the call was made in (a state without the depth test is no barrier), and a fade's fill is drawn at any alpha.
void testDepthOrder() {
  view::MenuCallFrame frame;
  const auto rect = [&](std::uint32_t colour, std::uint32_t depth, std::uint32_t x) {
    view::MenuCall c = call(view::MenuPrimitive::Fill, {0, colour, depth, 1});
    c.extra = {x, 0, 10, 10};
    frame.calls.push_back(c);
  };
  frame.calls.push_back(call(view::MenuPrimitive::DrawState, {1, 6, 0x40, 1, 0, 0, 1, 2}));   // alpha test GREATER 0x40, depth test on
  rect(0x80000000u, 5, 0);       // x 0: depth 5, first
  rect(0x80000000u, 9, 100);     // x 100: depth 9
  rect(0x80000000u, 5, 200);     // x 200: depth 5, later than x 0
  rect(0x40000000u, 5, 300);     // x 300: depth 5, latest
  frame.calls.push_back(call(view::MenuPrimitive::DrawState, {0, 0, 0, 0, 0, 0, 0, 0}));     // no depth test: ordered all the same
  rect(0x80000000u, 1, 400);     // x 400: depth 1
  const MenuLayerResult r = buildMenuLayer(frame, makeArt(), kLookup, 640.0f);
  CHECK(r.layer.quads.size() == 5);
  if (r.layer.quads.size() != 5) return;
  // painted first to last: depth 1, depth 5 from the latest call to the earliest, then depth 9
  CHECK(r.layer.quads[0].x == 400.0f && r.layer.quads[1].x == 300.0f && r.layer.quads[2].x == 200.0f && r.layer.quads[3].x == 0.0f && r.layer.quads[4].x == 100.0f);
  std::size_t quads = 0;
  for (const MenuPiece& p : r.pieces) quads += p.quadCount;
  CHECK(quads == r.layer.quads.size());   // no quad is lost in the reordering
  // a fade's fill at the alpha test's reference is drawn like any other
  view::MenuCallFrame fade;
  fade.calls.push_back(call(view::MenuPrimitive::DrawState, {1, 6, 0x40, 1, 0, 0, 1, 2}));
  view::MenuCall f = call(view::MenuPrimitive::Fill, {0, 0x40000000u, 0xFFFFFF, 1});
  f.extra = {0, 0, 640, 448};
  f.site = 0x259F64;
  fade.calls.push_back(f);
  CHECK(buildMenuLayer(fade, makeArt(), kLookup, 640.0f).layer.quads.size() == 1);
}

// The pool's records: a plain string, a format record (text and number arguments) and a join of an executable word and a format record; a record naming itself ends.
void testPoolText() {
  std::vector<char> pool;
  const auto put32 = [&](std::uint32_t v) {
    for (int s = 0; s < 32; s += 8) pool.push_back(static_cast<char>((v >> s) & 0xFF));
  };
  const auto text = [](std::uint32_t word) { return word == 0x2000 ? std::string("TEAM %s %02d %c") : word == 0x2001 ? std::string("ab") : std::string{}; };
  pool.insert(pool.end(), {'H', 'I', '\0'});   // offset 0: a plain string
  const std::uint32_t format = static_cast<std::uint32_t>(pool.size());
  pool.push_back(1);                           // a format record: "TEAM %s %02d %c" with "ab", 7, 'x'
  put32(0x2000);
  pool.push_back(3);
  pool.push_back('s'), put32(0x2001);
  pool.push_back('d'), put32(7);
  pool.push_back('d'), put32('x');
  const std::uint32_t join = static_cast<std::uint32_t>(pool.size());
  pool.push_back(2);                           // a join: the executable's "ab", then the format record, then the plain string
  pool.push_back(3);
  put32(0x2001), put32(0x40000000u | format), put32(0x40000000u | 0);
  const std::uint32_t loop = static_cast<std::uint32_t>(pool.size());
  pool.push_back(2);                           // a join that names itself
  pool.push_back(1);
  put32(0x40000000u | loop);
  CHECK(resolveMenuText(0x40000000u, pool, text) == "HI");
  CHECK(resolveMenuText(0x40000000u | format, pool, text) == "TEAM ab 07 x");
  CHECK(resolveMenuText(0x40000000u | join, pool, text) == "abTEAM ab 07 xHI");
  CHECK(resolveMenuText(0x40000000u | loop, pool, text).empty());
  CHECK(resolveMenuText(0x40000000u | 9999u, pool, text).empty() && resolveMenuText(0x2001, pool, text) == "ab");
  // K8 R7: a float argument (tag 'f') with a precision: "%3.3f" of 2.5 and of the largest float over 5280 (the results' speed of a race of no time)
  const auto real = [&](float v) {
    const std::uint32_t at = static_cast<std::uint32_t>(pool.size());
    std::uint32_t bits;
    std::memcpy(&bits, &v, sizeof bits);
    pool.push_back(1);
    put32(0x2002);
    pool.push_back(1);
    pool.push_back('f'), put32(bits);
    return at;
  };
  const auto textF = [&](std::uint32_t word) { return word == 0x2002 ? std::string("v %3.3f.") : text(word); };
  CHECK(resolveMenuText(0x40000000u | real(2.5f), pool, textF) == "v 2.500.");
  CHECK(resolveMenuText(0x40000000u | real(3.4028235e38f / 5280.0f), pool, textF).rfind("v 64447415936725068", 0) == 0);
}

// The 3D letters: one glyph (`A`, a triangle), advance 20 for `A` and `B` (`B` has no glyph here), pose x 100, y 50, scale 2: the triangle's corners are `(x, y * squeeze) / 16 * scale + pose`, the colour is the table's
// word at the corner's index plus the mode's bits 8 to 15 (8-bit red, alpha 0x80 opaque), the pen moves `(20 + 20 + 180) * 2 / 32`, the triangles are placed over the quads that came before them, a call without a pose is counted.
void testLetters() {
  MenuLayerArt art = makeArt();
  MenuLetterFontArt& font = art.letters.fonts[0];
  font.glyphs.resize(0x5E);
  MenuLetterTriangleArt tri;
  tri.x = {0, 16, 0};
  tri.y = {0, 0, 32};
  tri.colourIndex = {1, 1, 1};
  font.glyphs[0x41 - 0x21].triangles.push_back(tri);
  font.advance.fill(20.0f);
  art.letters.verticalSqueeze = 0.5f;
  art.letters.colours = {0, 0, 0x800000FFu, 0x80FF0000u};   // index 2: red; index 3: blue
  const auto bits = [](float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
  };
  view::MenuCallFrame frame;
  frame.textPool = {'A', 'A', 'B', 0};
  view::MenuCall below = call(view::MenuPrimitive::Fill, {0, 0x80000000u, 1, 1});   // a quad that sorts under the letters
  below.extra = {0, 0, 10, 10};
  frame.calls.push_back(below);
  view::MenuCall letters = call(view::MenuPrimitive::Letters3d, {view::text_ref::runtime(0), 0x00000100u});   // font 0, colour base 1: index 1 + 1 = 2
  letters.extra = {bits(100.0f), bits(50.0f), bits(2.0f), 0};
  frame.calls.push_back(letters);
  view::MenuCall noPose = call(view::MenuPrimitive::Letters3d, {view::text_ref::runtime(0), 0x00000100u});
  frame.calls.push_back(noPose);
  const MenuLayerResult r = buildMenuLayer(frame, art, kLookup, 640.0f);
  CHECK(r.stats.lettersWithoutPose == 1 && r.layer.triangles.size() == 2);
  if (r.layer.triangles.size() != 2) return;
  const Triangle2d& a = r.layer.triangles[0];
  const float step = (20.0f + 20.0f + 180.0f) * 2.0f / 32.0f;   // the second `A` starts a step on
  CHECK(a.x0 == 100.0f && a.y0 == 50.0f && a.x1 == 100.0f + 2.0f && a.x2 == 100.0f && a.y2 == 50.0f + 32.0f * 0.5f / 16.0f * 2.0f);
  CHECK(a.colour0.red == 1.0f && a.colour0.alpha == 1.0f && a.colour0.blue == 0.0f);
  CHECK(r.layer.triangles[1].x0 == 100.0f + step);
  CHECK(a.quadsBefore == 1 && r.layer.triangles[1].quadsBefore == 1);   // both over the one quad that sorts under them

  // extra[3] == 1: the caller centres the string, `0x2596B8`: x less half the width, (advance + 90) * scale / 16 for each character after the first and the terminator (terminator advance 0 here):
  // (20 + 90) * 2 / 16 + 90 * 2 / 16 = 25, so x is 100 - 12.5
  view::MenuCallFrame centred;
  centred.textPool = {'A', 'A', 0};
  view::MenuCall centredCall = call(view::MenuPrimitive::Letters3d, {view::text_ref::runtime(0), 0x00000100u});
  centredCall.extra = {bits(100.0f), bits(50.0f), bits(2.0f), 1};
  centred.calls.push_back(centredCall);
  const MenuLayerResult c = buildMenuLayer(centred, art, kLookup, 640.0f);
  CHECK(c.layer.triangles.size() == 2 && c.layer.triangles[0].x0 == 87.5f);
  view::MenuCall finalX = centredCall;   // extra[3] == 0: x is final
  finalX.extra[3] = 0;
  centred.calls[0] = finalX;
  CHECK(buildMenuLayer(centred, art, kLookup, 640.0f).layer.triangles[0].x0 == 100.0f);

  // K8 U6 (D1883): the frame's colour calls replayed in order over the letters' table, as the difficulty screen draws an idle name: save entry 2 in slot 0, fade it by 0x7F (alpha 0x80 to 1), draw, restore,
  // draw again: the first letters are nearly transparent, the second opaque; a fade past zero clamps to 0, and the static table is untouched for the next frame.
  view::MenuCallFrame faded;
  faded.textPool = {'A', 0};
  view::MenuCall one = centredCall;
  one.extra[3] = 0;
  faded.calls.push_back(call(view::MenuPrimitive::ColourSave, {0, 2}));
  faded.calls.push_back(call(view::MenuPrimitive::ColourFade, {2, 0x7F}));
  faded.calls.push_back(one);
  faded.calls.push_back(call(view::MenuPrimitive::ColourRestore, {0, 2}));
  faded.calls.push_back(one);
  faded.calls.push_back(call(view::MenuPrimitive::ColourFade, {2, 0x90}));
  faded.calls.push_back(one);
  const MenuLayerResult f = buildMenuLayer(faded, art, kLookup, 640.0f);
  CHECK(f.layer.triangles.size() == 3);
  if (f.layer.triangles.size() == 3) {   // the layer orders its pieces by depth, not by call: compare the set of alphas
    std::vector<float> alphas;
    for (const Triangle2d& t : f.layer.triangles) {
      alphas.push_back(t.colour0.alpha);
      CHECK(t.colour0.red == 1.0f);
    }
    std::sort(alphas.begin(), alphas.end());
    CHECK(alphas[0] == 0.0f && alphas[1] == 1.0f / 128.0f && alphas[2] == 1.0f);
  }
  CHECK(buildMenuLayer(centred, art, kLookup, 640.0f).layer.triangles[0].colour0.alpha == 1.0f);

  // Playtest 3.1, the gearbox's AT and MT: letters whose colour word is past the table (index 1 + 0xFF = 0x100) are transparent unless the frame's fade of that word carries it (the kit's word after the fade);
  // the save and restore around them replay as before. Before the fix the fade carried nothing and the letters drew transparent.
  view::MenuCallFrame past;
  past.textPool = {'A', 0};
  view::MenuCall pastLetters = one;
  pastLetters.ints[1] = 0x0000FF00u;   // font 0, colour base 0xFF
  view::MenuCall carry = call(view::MenuPrimitive::ColourFade, {0x100, 0x50});
  view::menu_colour::carryWord(carry, 0x300000FFu);
  past.calls = {call(view::MenuPrimitive::ColourSave, {0, 2}), carry, pastLetters, call(view::MenuPrimitive::ColourRestore, {0, 0x100})};
  const MenuLayerResult p = buildMenuLayer(past, art, kLookup, 640.0f);
  CHECK(p.layer.triangles.size() == 1 && p.stats.lettersColourPastTable == 0);
  if (p.layer.triangles.size() == 1) CHECK(p.layer.triangles[0].colour0.red == 1.0f && p.layer.triangles[0].colour0.alpha == 0.375f);   // 0x30 / 0x80
  view::MenuCallFrame unknown = past;
  unknown.calls[1].extra = {};   // no word carried: the heap's word, unknown, transparent
  const MenuLayerResult u = buildMenuLayer(unknown, art, kLookup, 640.0f);
  CHECK(u.layer.triangles.size() == 1 && u.layer.triangles[0].colour0.alpha == 0.0f);
}

// A flat model (`0x24C0D0`): the request of kind `ClassMesh` draws the art's mesh at the pose through the letters' vertex rule (squeeze, then `/ 16 * scale + position`) in the request's colour word, over the
// sprites and fills (the flat draw's Z 0xFFFFFE) and under text (0xFFFFFF); a request the art cannot answer, or in a form the menus never use, is counted and draws nothing; a request of another kind is not one.
void testMeshRequests() {
  MenuLayerArt art = makeArt();
  MenuLetterTriangleArt tri;
  tri.x = {-32, 32, 0};
  tri.y = {0, 0, 64};
  tri.colourIndex = {64, 64, 64};
  art.models.meshes.resize(4);
  art.models.meshes[3].triangles = {tri, tri};
  art.models.verticalSqueeze = 0.5f;   // the models' own: the letters' art (default 1.0 here, not loaded) does not matter
  const auto bits = [](float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
  };
  const auto request = [&](std::uint32_t mesh, std::uint32_t mode, float x, float y, float scale, std::uint32_t colour, std::uint16_t kind = view::kindOf(view::MenuSceneKind::ClassMesh)) {
    view::MenuSceneRequest r;
    r.kind = kind;
    r.site = 0x264ACC;
    r.words = {mesh, mode, bits(x), bits(y), bits(scale), colour, 0, 0};
    return r;
  };
  view::MenuCallFrame frame;
  view::MenuCall fill = call(view::MenuPrimitive::Fill, {0, 0x80000000u, 0xFFFFFFu, 1});   // a fill at the text's depth: over the mesh
  fill.extra = {0, 0, 10, 10};
  frame.calls.push_back(fill);
  frame.scenes.push_back(request(3, 0xB310, 100.0f, 50.0f, 2.0f, 0x800080FFu));   // red 255, green 128, blue 0
  frame.scenes.push_back(request(9, 0xB300, 0, 0, 1.0f, 0));          // no such mesh
  frame.scenes.push_back(request(3, 0xB301, 0, 0, 1.0f, 0));          // the 3D form
  frame.scenes.push_back(request(3, 0xB303, 0, 0, 1.0f, 0));          // the rotating form
  frame.scenes.push_back(request(3, 0xB300, 0, 0, 0.0f, 0));          // no scale
  frame.scenes.push_back(request(3, 0xB300, 0, 0, 1.0f, 0, view::kindOf(view::MenuSceneKind::CarCamera)));    // a car-select camera, not a model
  const MenuLayerResult r = buildMenuLayer(frame, art, kLookup, 640.0f);
  CHECK(r.stats.meshesNotDrawn == 4 && r.layer.triangles.size() == 2 && r.layer.quads.size() == 1);
  if (r.layer.triangles.size() != 2) return;
  const Triangle2d& t = r.layer.triangles[0];
  CHECK(t.x0 == 100.0f - 4.0f && t.x1 == 100.0f + 4.0f && t.x2 == 100.0f && t.y0 == 50.0f && t.y2 == 50.0f + 64.0f * 0.5f / 16.0f * 2.0f);
  CHECK(t.colour0.red == 1.0f && t.colour0.green == 128.0f / 255.0f && t.colour0.alpha == 1.0f && t.blend == Blend2d::Alpha);
  CHECK(t.quadsBefore == 0);   // under the fill that has the larger depth
  // the model is a piece of its own (the cluster rule places it with what it touches), next to the fill's
  CHECK(r.pieces.size() == 2);

  // The round list's wait (`select_class_round.cpp`, owner playtest 8): the name (a text at 0xFFFFFF) and the roll's model (requested at 0x264BCC's place, 0xFFFFFE) are made before the fade's fill `0x264BE0`, a
  // slot's model and a text after it. The fill lies over the later two and under the earlier two, the model too though its depth is below the later text's (the chain's order, `menuDrawOrder`).
  view::MenuCallFrame wait;
  view::MenuCall name = call(view::MenuPrimitive::Fill, {0, 0x80000000u, 0xFFFFFFu, 1});
  name.extra = {200, 0, 10, 10};
  view::MenuCall after = name;
  after.extra = {300, 0, 10, 10};
  wait.calls = {name, call(view::MenuPrimitive::DirectPacket, {0x259D98, 0x80000000u, 1}), after};   // the fill `0x259D98(colour, blend)`
  view::MenuSceneRequest roll = request(3, 0xB300, 100.0f, 50.0f, 2.0f, 0x800080FFu), slot = request(3, 0xB300, 400.0f, 50.0f, 2.0f, 0x800080FFu);
  roll.callsBefore = 1;   // after the name, before the fill
  slot.callsBefore = 2;   // after the fill
  wait.scenes = {roll, slot};
  const MenuLayerResult w = buildMenuLayer(wait, art, kLookup, 640.0f);
  CHECK(w.pieces.size() == 5);
  if (w.pieces.size() == 5) {
    CHECK(w.pieces[0].chain == 4 && w.pieces[1].call == 2 && w.pieces[2].coversLaterCalls && w.pieces[3].chain == 2 && w.pieces[4].call == 0);   // slot, later text, fill, roll, name
    CHECK(w.pieces[3].depth == 0xFFFFFEu && w.pieces[1].depth == 0xFFFFFFu);
  }
}

void testNotDrawn() {
  view::MenuCallFrame frame;
  for (const view::MenuPrimitive p : {view::MenuPrimitive::DotLattice, view::MenuPrimitive::DotLattice, view::MenuPrimitive::Letters3d, view::MenuPrimitive::ColourFetch, view::MenuPrimitive::Gauge}) frame.calls.push_back(call(p, {}));
  const MenuLayerResult r = buildInCallOrder(frame, makeArt(), kLookup, 640.0f);
  CHECK(r.layer.quads.empty() && r.stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DotLattice)) == 2 && r.stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::Letters3d)) == 1 && r.stats.notDrawn.size() == 2);
}

// The race-side helpers (K8 R6, menu_race_helpers.h) over made-up art: each helper's packet, the batch rule for the pictures, the stats, the race frame's fills under the helpers, the letter request.
constexpr TextureId kPacket2{0x80000102u}, kPacket4{0x80000104u}, kSheetPacket2{0x80000202u};
view::MenuCall helperCall(std::uint32_t address, std::initializer_list<std::uint32_t> args) {
  view::MenuCall c = call(view::MenuPrimitive::DirectPacket, {address});
  std::size_t i = 1;
  for (const std::uint32_t v : args) c.ints[i++] = v;
  c.intCount = static_cast<std::uint8_t>(i);
  return c;
}
// K8 F1 (D1884, D1885): on layers without race art (the menus') the level bars `0x25B730` are drawn by their call alone, anchored Left; the car select's `0x21E968` fill stays not drawn.
void testBarsWithoutRaceArt() {
  view::MenuCallFrame frame;
  frame.calls.push_back(helperCall(0x25B730, {3, 0, 0x80FFFFFFu, 0xE1, 0x89}));
  frame.calls.push_back(helperCall(0x21E968, {0, 0, 0, 0x80}));
  const MenuLayerResult r = buildMenuLayer(frame, makeArt(), kLookup, 853.0f);
  CHECK(r.layer.quads.size() == 3 && r.layer.quads[0].x == 225.0f && r.layer.quads[2].x == 225.0f + 36.0f && r.layer.quads[0].width == 14.0f);   // Left: no shift on the wide layer
  CHECK(r.pieces.size() == 1 && r.pieces[0].anchor == view::MenuAnchor::Left);
  CHECK(r.stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DirectPacket)) == 1);   // the fill
}

// K8 playtest 8: the whole-screen fill `0x259D98` covers what its frame called after it and lies under what it called before (the chain is last in, first out), whatever the depths; with nothing after it, it is
// under everything; a request's piece takes the place in the chain it was made at, and a whole-screen piece that writes depth (the course card's view) orders the frame by depth alone.
void testScreenFillOrder() {
  const auto rect = [](std::uint32_t depth, std::uint32_t x) {
    view::MenuCall c = call(view::MenuPrimitive::Fill, {0, 0x80000000u, depth, 1});
    c.extra = {x, 0, 10, 10};
    return c;
  };
  const view::MenuCall fill = helperCall(0x259D98, {0x80000000u, 1});
  constexpr float kFillX = -2.0f * 640.0f;
  {   // called before at depth 12, after at depths 9 and 3: painted 3, 9, the fill, 12; the fill's piece keeps its call's depth
    view::MenuCallFrame frame;
    frame.calls = {rect(12, 0), fill, rect(9, 100), rect(3, 200)};
    const MenuLayerResult r = buildMenuLayer(frame, makeArt(), kLookup, 640.0f);
    CHECK(r.layer.quads.size() == 4);
    if (r.layer.quads.size() == 4) CHECK(r.layer.quads[0].x == 200.0f && r.layer.quads[1].x == 100.0f && r.layer.quads[2].x == kFillX && r.layer.quads[3].x == 0.0f);
    const auto piece = std::find_if(r.pieces.begin(), r.pieces.end(), [](const MenuPiece& p) { return p.coversLaterCalls; });
    CHECK(piece != r.pieces.end() && piece->depth == 1u);
  }
  {   // nothing called after it: depth 1, under everything
    view::MenuCallFrame frame;
    frame.calls = {rect(12, 0), fill};
    const MenuLayerResult r = buildMenuLayer(frame, makeArt(), kLookup, 640.0f);
    CHECK(r.layer.quads.size() == 2 && r.layer.quads[0].x == kFillX);
  }
  {   // the draw order: the fill cuts the chain in two bands (after it: drawn first, by depth; before it: over it, by depth), whatever the depths; a request's piece takes its place in the chain; a piece that
      // stops the fills orders the frame by depth alone
    std::vector<MenuPiece> pieces(4);
    pieces[0].call = 0, pieces[0].chain = 1, pieces[0].depth = 12;
    pieces[1].call = 1, pieces[1].chain = 3, pieces[1].depth = 1, pieces[1].coversLaterCalls = true;
    pieces[2].call = 2, pieces[2].chain = 5, pieces[2].depth = 9;
    pieces[3].call = kNoMenuCall, pieces[3].chain = 6, pieces[3].depth = 0xFFFFFE;   // a request made after the three calls
    CHECK((menuDrawOrder(pieces) == std::vector<std::size_t>{2, 3, 1, 0}));
    pieces[3].chain = 2;   // the same request made between the first call and the fill: over the fill
    CHECK((menuDrawOrder(pieces) == std::vector<std::size_t>{2, 1, 0, 3}));
    pieces[0].depth = 0xFFFFFF;   // a piece before the fill keeps its depth order with the others of its band only
    CHECK((menuDrawOrder(pieces) == std::vector<std::size_t>{2, 1, 3, 0}));
    pieces[0].depth = 12;
    pieces[3].chain = 6;
    pieces[3].stopsScreenFills = true;
    CHECK((menuDrawOrder(pieces) == std::vector<std::size_t>{1, 2, 0, 3}));
    std::vector<MenuPiece> two(5);   // two fills: three bands, the last drawn first
    for (std::uint32_t i = 0; i < 5; ++i) two[i].call = i, two[i].chain = 2 * i + 1, two[i].depth = 0xFFFFFF;
    two[1].coversLaterCalls = two[3].coversLaterCalls = true;
    two[1].depth = two[3].depth = 1;
    CHECK((menuDrawOrder(two) == std::vector<std::size_t>{4, 3, 2, 1, 0}));
    std::vector<MenuPiece> tie(3);   // equal depths: the earlier in the chain on top, a request's piece (made after the calls, last in the vector) by its place; one place: the piece made first on top
    tie[0].call = 0, tie[0].chain = 1, tie[0].depth = 0xFFFFFF;
    tie[1].call = 1, tie[1].chain = 3, tie[1].depth = 0xFFFFFF;
    tie[2].call = kNoMenuCall, tie[2].chain = 2, tie[2].depth = 0xFFFFFF;   // requested between the two calls
    CHECK((menuDrawOrder(tie) == std::vector<std::size_t>{1, 2, 0}));
    tie[2].chain = 1, tie[2].call = 0;   // a second piece of call 0
    CHECK((menuDrawOrder(tie) == std::vector<std::size_t>{1, 2, 0}));
  }
}

MenuLayerArt raceArt() {
  MenuLayerArt art;
  art.race.enabled = true;
  MenuRaceCellArt row;
  row.x = 100, row.y = 50, row.width = 40, row.height = 20;
  row.byPacket[2] = kPacket2;
  row.byPacket[4] = kPacket4;
  art.race.sprites = {row};
  art.race.sheet.width = 240, art.race.sheet.height = 213;
  art.race.sheet.byPacket[2] = kSheetPacket2;
  art.race.glyphAdvances.assign(68, 15);
  art.race.ringCosines.assign(360, 4096);   // every cosine one: the ring collapses to one point per radius, enough to count and colour its triangles
  art.race.colours.assign(256, 0x80102030u);
  MenuLetterGlyphArt glyph;
  glyph.triangles.push_back({{0, 160, 0}, {0, 0, -160}, {64, 64, 64}});
  art.race.letters = {glyph};
  return art;
}

// The whole-screen fills of a built layer (its pieces are in draw order), each checked against the chain (`menuDrawOrder`): every piece before it in the chain is drawn after it (over it), every piece after it
// before it (under it). Returns the number of fills.
std::size_t fadeSplitsTheChain(const MenuLayerResult& r) {
  std::size_t fills = 0;
  for (std::size_t f = 0; f < r.pieces.size(); ++f) {
    if (!r.pieces[f].coversLaterCalls) continue;
    ++fills;
    for (std::size_t i = 0; i < r.pieces.size(); ++i) {
      if (r.pieces[i].chain < r.pieces[f].chain) CHECK(i > f);
      if (r.pieces[i].chain > r.pieces[f].chain) CHECK(i < f);
    }
  }
  return fills;
}

void testRaceHelpers() {
  const MenuTextLookup text = [](std::uint32_t word) { return word == 0x2000 ? std::string("A1") : std::string{}; };
  {   // the batch rule: a sprite takes the packet of the next switch; after the last switch, packet 4
    view::MenuCallFrame frame;
    frame.calls = {helperCall(0x25B868, {0, 10, 20, kWhite}), helperCall(0x2583A0, {2}), helperCall(0x25B868, {0, 30, 40, kWhite})};
    const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(r.layer.quads.size() == 2 && r.stats.helpersStateOnly == 1 && r.stats.notDrawn.empty());
    const auto at = [&](float x) { return std::find_if(r.layer.quads.begin(), r.layer.quads.end(), [&](const Quad2d& q) { return q.x == x; }); };
    CHECK(at(10.0f) != r.layer.quads.end() && at(10.0f)->texture == kPacket2 && at(10.0f)->y == 20.0f && at(10.0f)->width == 40.0f && at(10.0f)->height == 20.0f);
    CHECK(at(30.0f) != r.layer.quads.end() && at(30.0f)->texture == kPacket4);
  }
  {   // the panel scaled about its cell's centre, at the row's offset less one; a packet with no picture is not drawn and counted
    view::MenuCallFrame frame;
    view::MenuCall panel = helperCall(0x25B028, {0, kWhite});
    const float half = 0.5f;
    std::memcpy(&panel.floats[0], &half, sizeof half);
    panel.floatCount = 1;
    frame.calls = {panel, helperCall(0x2583A0, {3}), panel};
    const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(r.layer.quads.size() == 1 && r.layer.quads[0].x == 100.0f + 10.0f - 1.0f && r.layer.quads[0].y == 50.0f + 5.0f - 1.0f && r.layer.quads[0].width == 20.0f && r.layer.quads[0].height == 10.0f);
    CHECK(r.pieces.size() == 1 && r.pieces[0].depth == 0xFFFFFCu);
    CHECK(r.stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DirectPacket)) == 1);
  }
  {   // the ring: two triangles a degree from 360 down to the start; alpha 0 at the start; the fade only above alpha 0; the bars; the digits of 12
    view::MenuCallFrame frame;
    frame.calls = {helperCall(0x25FFF0, {300, 0x74, 4}), helperCall(0x21E968, {0, 0, 0, 0}), helperCall(0x21E968, {0, 0, 0, 0x40}), helperCall(0x25B730, {3, 1, kWhite, 0xF0, 0xAC}),
                   helperCall(0x25B588, {12}), helperCall(0x2583A0, {2})};
    const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(r.layer.triangles.size() == 120 && r.stats.notDrawn.empty());
    CHECK(std::any_of(r.layer.triangles.begin(), r.layer.triangles.end(), [](const Triangle2d& t) { return t.colour2.alpha == 0.0f; }));
    const auto fade = std::find_if(r.layer.quads.begin(), r.layer.quads.end(), [](const Quad2d& q) { return q.width == 640.0f && q.height == 448.0f; });
    CHECK(fade != r.layer.quads.end() && fade->colour.alpha == 0.5f);
    CHECK(std::count_if(r.layer.quads.begin(), r.layer.quads.end(), [](const Quad2d& q) { return q.width == 14.0f && q.y == 0xAC + 18.0f; }) == 3);
    const auto digit = [&](float x) { return std::find_if(r.layer.quads.begin(), r.layer.quads.end(), [&](const Quad2d& q) { return q.x == x && q.texture == kSheetPacket2; }); };
    CHECK(digit(154.0f) != r.layer.quads.end() && digit(154.0f)->u0 == 20.0f / 240.0f && digit(174.0f) != r.layer.quads.end() && digit(174.0f)->u0 == 40.0f / 240.0f);
    // The fade lies in the list as `0x259D98`'s fill does (K8 results scenes): its own depth the lowest, over what its frame called after it (the bars, the digits, the layer's call: the ring before it is over it).
    CHECK(fadeSplitsTheChain(r) == 1);
  }
  {   // the order of the fade (K8 results scenes): a fade called after a piece lies under it, one called before a piece covers it (the chain is drawn last in, first out)
    view::MenuCallFrame frame;
    frame.calls = {helperCall(0x25B730, {1, 0, kWhite, 0x10, 0x10}), helperCall(0x21E968, {0, 0, 0, 0x40}), helperCall(0x25B730, {1, 0, kWhite, 0x40, 0x40})};
    const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(r.pieces.size() == 3 && fadeSplitsTheChain(r) == 1);
    if (r.pieces.size() == 3) CHECK(r.pieces[0].call == 2 && r.pieces[1].call == 1 && r.pieces[2].call == 0);   // drawn: the square after, the fade, the square before
  }
  {   // the results' box `0x252CC0(0x10B, ..)` with no plate (a lost Duel's "SORRY, YOU LOSE"): its HUD row's cell from the batch's packet, at (x + row.x + 1, y + row.y + 1); a row the art lacks draws nothing
    MenuLayerArt art = raceArt();
    MenuRaceCellArt lose;
    lose.x = -2, lose.y = 3, lose.width = 120, lose.height = 16;
    lose.byPacket[4] = kPacket4;
    art.race.resultBoxRows = {{0x10B, lose}};
    view::MenuCallFrame frame;
    frame.calls = {helperCall(0x252CC0, {0x10B, 0x11A, 0xBE, 0, 0, kWhite}), helperCall(0x252CC0, {0x10C, 0xA8, 0xBE, 0, 0, kWhite})};
    const MenuLayerResult r = buildMenuLayer(frame, art, text, 640.0f);
    CHECK(r.layer.quads.size() == 1 && r.stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DirectPacket)) == 1);
    if (r.layer.quads.size() == 1) CHECK(r.layer.quads[0].x == 0x11A - 2 + 1 && r.layer.quads[0].y == 0xBE + 3 + 1 && r.layer.quads[0].width == 120.0f && r.layer.quads[0].texture == kPacket4);
  }
  {   // an award page's order (`0x26D358` state 0xC, results-scenes.md 6.2): the class box's panel (depth 0xFFFFFC) and the list's bar called before the fade, the box's bar (depth 0xFFFFFF) after it. Both earlier
      // pieces stay over the fade whatever their depth (the panel lies below the later bar's depth, where a depth rule would have put the fade over it), the later one is under it.
    view::MenuCall panel = helperCall(0x25B028, {0, kWhite});
    const float half = 0.5f;
    std::memcpy(&panel.floats[0], &half, sizeof half);
    panel.floatCount = 1;
    view::MenuCallFrame frame;
    frame.calls = {panel, helperCall(0x25B730, {1, 0, kWhite, 0x10, 0x10}), helperCall(0x21E968, {0, 0, 0, 0x40}), helperCall(0x25B730, {1, 0, kWhite, 0x40, 0x40})};
    const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(r.pieces.size() == 4 && fadeSplitsTheChain(r) == 1);
    if (r.pieces.size() == 4) {
      CHECK(r.pieces[0].call == 3 && r.pieces[1].call == 2);   // the later bar, then the fade
      const auto panelAt = std::find_if(r.pieces.begin(), r.pieces.end(), [](const MenuPiece& p) { return p.call == 0; });
      CHECK(panelAt != r.pieces.end() && panelAt->depth == 0xFFFFFCu && panelAt - r.pieces.begin() > 1);
    }
  }
  {   // the pause's closing frame (`stepPauseGame` state closing, pause_game.cpp): the fade first, then the turning letters (a scene request made after it, depth 0xFFFFFE) and the list: all of them under it
    view::MenuCallFrame frame;
    frame.calls = {helperCall(0x21E968, {0, 0, 0, 0x40}), helperCall(0x258CD8, {1, 0, 0xA300}), helperCall(0x25B730, {1, 0, kWhite, 0x40, 0x40})};
    view::MenuSceneRequest letter;
    letter.kind = view::kindOf(view::MenuSceneKind::RaceLetter);
    letter.callsBefore = 2;   // made after the fade and the letter's call, before the list
    const auto bits = [](float f) { std::uint32_t u; std::memcpy(&u, &f, sizeof u); return u; };
    letter.words = {0, 0xA300, bits(310.0f), bits(212.0f), bits(2.0f), 0x80FFFFFFu, bits(0.0f), bits(16.0f)};
    frame.scenes.push_back(letter);
    const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(r.pieces.size() == 3 && fadeSplitsTheChain(r) == 1);
    if (r.pieces.size() == 3) {
      CHECK(r.pieces[2].coversLaterCalls);   // drawn last: over the letter and the list
      const auto letterAt = std::find_if(r.pieces.begin(), r.pieces.end(), [](const MenuPiece& p) { return p.call == kNoMenuCall; });
      CHECK(letterAt != r.pieces.end() && letterAt->depth == 0xFFFFFEu && letterAt->chain == 4u);
    }
    frame.scenes[0].callsBefore = 0;   // the same letter requested before the fade: over it
    const MenuLayerResult before = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(before.pieces.size() == 3 && fadeSplitsTheChain(before) == 1 && before.pieces[2].call == kNoMenuCall);
  }
  {   // the line: the middle point runs from the first end to the second (t below 64) and back (t from 64); alpha 0x80 at the middle, 0 at the ends; a ring starting at 360 draws nothing and is not counted
    const auto middleX = [&](std::uint32_t t) {
      view::MenuCallFrame frame;
      frame.calls = {helperCall(0x25B960, {0, 100, 64, 100, t, kWhite}), helperCall(0x25FFF0, {360, 0x74, 4})};
      const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
      CHECK(r.stats.notDrawn.empty() && r.layer.triangles.size() == 4 && r.layer.triangles[0].colour0.alpha == 0.0f && r.layer.triangles[0].colour1.alpha == 1.0f);
      return r.layer.triangles.size() == 4 ? r.layer.triangles[0].x1 : -1.0f;
    };
    CHECK(middleX(16) == 16.0f && middleX(80) == 48.0f && middleX(128 + 16) == 16.0f);
  }
  {   // the strip request lies under the race frame's pieces and pairs with its packet by site; without race art a direct packet is not drawn and fills keep their depth (the car select's 0x21E968 fills)
    view::MenuCallFrame frame;
    view::MenuCall tail = call(view::MenuPrimitive::DirectPacket, {0x8004});
    tail.site = 0x25C718;
    frame.calls = {helperCall(0x25B868, {0, 10, 20, kWhite}), tail};
    view::MenuSceneRequest strip;
    strip.kind = view::kindOf(view::MenuSceneKind::RaceStrip);
    strip.site = 0x25C718;
    strip.words = {0x79, 0xA3, 0x208, 0xF5, 0x80400000u};
    frame.scenes.push_back(strip);
    const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(r.stats.notDrawn.empty() && r.pieces.size() == 2 && r.layer.quads[0].width == 0x208 - 0x79 && r.pieces[0].depth < r.pieces[1].depth);
    strip.site = 0x123;   // another site's request: the packet stays not drawn
    frame.scenes = {strip};
    CHECK(buildMenuLayer(frame, raceArt(), text, 640.0f).stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DirectPacket)) == 1);
    view::MenuCallFrame front;
    view::MenuCall fill = call(view::MenuPrimitive::Fill, {0, kWhite, 0x500, 1});
    fill.extra = {0, 0, 10, 10};
    view::MenuCall carFill = call(view::MenuPrimitive::DirectPacket, {0x21E968});
    carFill.extra = {1, 2, 3, 4};
    front.calls = {carFill, fill};
    const MenuLayerResult f = buildMenuLayer(front, makeArt(), text, 640.0f);
    CHECK(f.stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DirectPacket)) == 1 && f.pieces.size() == 1 && f.pieces[0].depth == 0x500u);
  }
  {   // K10, the retire page's arrows: a triangle request pairs with the 0x8003 packet of its site, keeps the packet's depth (over the page's fills called after it: not laid under as the strip is),
      // and the earlier request (pass 2, the dark inner arrow) ends up over the later; a triangle of no area draws nothing and its packet stays not drawn
    view::MenuCallFrame frame;
    view::MenuCall arrow = call(view::MenuPrimitive::DirectPacket, {0x8003});
    arrow.site = 0x25EF1C;
    view::MenuCall fill = call(view::MenuPrimitive::Fill, {0, kWhite, 0xFFFFFF, 0});
    fill.extra = {0, 0x1C0, 640, static_cast<std::uint32_t>(-0xA4)};
    frame.calls = {arrow, arrow, fill};
    view::MenuSceneRequest inner, outer;
    inner.kind = outer.kind = view::kindOf(view::MenuSceneKind::RaceTriangle);
    inner.site = outer.site = 0x25EF1C;
    inner.callsBefore = 1;
    outer.callsBefore = 2;
    inner.words = {576, 400, 576, 404, 586, 402, 0x80000000u};
    outer.words = {574, 398, 574, 406, 588, 402, 0x80FFFFFFu};
    frame.scenes = {inner, outer};
    const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(r.stats.notDrawn.empty() && r.layer.triangles.size() == 2 && r.pieces.size() == 3);
    if (r.layer.triangles.size() == 2) {
      CHECK(r.layer.triangles[1].x0 == 576.0f && r.layer.triangles[1].colour0.red == 0.0f && r.layer.triangles[0].x2 == 588.0f && r.layer.triangles[0].colour0.red == 1.0f);   // inner over outer
      CHECK(r.layer.triangles[0].blend == Blend2d::Alpha && r.pieces.back().depth == 0xFFFFFFu);
    }
    inner.words = {576, 402, 586, 402, 596, 402, 0x80000000u};   // a pulse's flat moment: a line of no area
    frame.scenes = {inner, outer};
    const MenuLayerResult flat = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(flat.layer.triangles.size() == 1 && flat.stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DirectPacket)) == 1);
  }
  {   // the scrolling text: "A1" from x 110: the A is cut at 124, the 1 follows 18 further
    view::MenuCallFrame frame;
    view::MenuCall scroll = helperCall(0x25B2F8, {0x1E2F550, 110});
    scroll.extra[0] = 0x2000;
    frame.calls = {scroll, helperCall(0x2583A0, {2})};
    const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(r.layer.quads.size() == 2);
    CHECK(r.layer.quads.size() == 2 && r.layer.quads[0].x == 124.0f && r.layer.quads[0].width == 6.0f && r.layer.quads[1].x == 128.0f && r.layer.quads[1].width == 20.0f);
  }
  {   // the stats: state only, not drawing, unknown, a letter with no request; a race frame's fill lies under the helpers
    view::MenuCallFrame frame;
    view::MenuCall fill = call(view::MenuPrimitive::Fill, {0, kWhite, 0xFFFFFF, 1});
    fill.extra = {0, 0, 640, 448};
    frame.calls = {helperCall(0x25B868, {0, 10, 20, kWhite}), helperCall(0x2581B8, {0, 1, 0, 1, 0}), helperCall(0x2993E0, {0, 1}), helperCall(0x123456, {}), helperCall(0x258CD8, {1, 0, 0xA300}), fill};
    const MenuLayerResult r = buildMenuLayer(frame, raceArt(), text, 640.0f);
    CHECK(r.stats.helpersStateOnly == 1 && r.stats.helpersNotDrawing == 1 && r.stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DirectPacket)) == 2);
    CHECK(r.pieces.size() == 2 && r.pieces[0].depth < r.pieces[1].depth && r.layer.quads[0].width == 640.0f);
  }
  {   // the letter request: squeezed, lifted, turned, scaled and placed; it pairs with its call
    view::MenuCallFrame frame;
    frame.calls = {helperCall(0x258CD8, {1, 0, 0xA300})};
    view::MenuSceneRequest letter;
    letter.kind = view::kindOf(view::MenuSceneKind::RaceLetter);
    const auto bits = [](float f) { std::uint32_t u; std::memcpy(&u, &f, sizeof u); return u; };
    letter.words = {0, 0xA300, bits(310.0f), bits(212.0f), bits(2.0f), 0x80FFFFFFu, bits(0.0f), bits(16.0f)};
    frame.scenes.push_back(letter);
    MenuLayerArt art = raceArt();
    art.race.letterSqueeze = 1.0f;
    const MenuLayerResult r = buildMenuLayer(frame, art, text, 640.0f);
    CHECK(r.stats.notDrawn.empty() && r.layer.triangles.size() == 1);
    // corner 1: (160, 0) / 16 = (10, 0), lifted by 16 / 16 = 1, times 2, plus (310, 212)
    CHECK(r.layer.triangles.size() == 1 && std::fabs(r.layer.triangles[0].x1 - 330.0f) < 1e-3f && std::fabs(r.layer.triangles[0].y1 - 214.0f) < 1e-3f && r.pieces[0].depth == 0xFFFFFEu);
  }
}

// K8 R7 (docs/status/k8/r7.md 2): a frame that records its sends; the box over its title plate; the oval.
void testRaceSends() {
  constexpr TextureId kMenus{0x80000301u}, kCommon0{0x80000310u}, kCommon3{0x80000313u}, kCourse2{0x80000322u}, kPlate5{0x80000405u}, kInfo{0x80000500u};
  constexpr std::uint32_t kSend = 0x21F980, kPacket0 = 0x1E30AE8;
  const MenuTextLookup text = [](std::uint32_t) { return std::string{}; };
  MenuLayerArt art = raceArt();
  art.sprites.push_back({0, 0, 20, 10, kMenus});   // sprite 0: the menus' picture
  art.sprites.push_back({0, 0, 20, 10, kMenus});   // sprite 1
  art.race.menuSprites.assign(2, MenuRaceCellArt{}.byPacket);
  art.race.menuSprites[0][0] = kCommon0;
  art.race.menuSprites[1][3] = kCommon3;
  art.race.infoSheetSprites = {kInfo, kNoTexture};
  art.race.courseSprite = 1;
  art.race.courses = {kCourse2};   // course 0 shows sprite 1 + 0 % 7
  art.race.box.width = 396, art.race.box.height = 24;
  art.race.boxPlates.assign(8, kNoTexture);
  art.race.boxPlates[5] = kPlate5;
  const auto sprite = [](std::uint32_t id, std::uint32_t x) { return call(view::MenuPrimitive::Sprite, {id, x, 0, 0xFFFFFF, 1, kWhite}); };
  const auto send = [&](std::uint32_t slot, std::uint32_t extra = 0) {
    view::MenuCall c = helperCall(kSend, {slot});
    c.extra[0] = extra;
    return c;
  };
  const auto textureAt = [](const MenuLayerResult& r, float x) {
    const auto q = std::find_if(r.layer.quads.begin(), r.layer.quads.end(), [&](const Quad2d& quad) { return quad.x == x - 1.0f; });
    return q == r.layer.quads.end() ? TextureId{0} : q->texture;
  };
  {   // each batch takes its own send's upload; else the frame's other uploads, the batches before first; else the menus' picture; a batch after the last send has none of its own
    view::MenuCallFrame frame;
    frame.calls = {sprite(1, 10), send(kPacket0 + 12), sprite(0, 20), sprite(1, 30), send(kPacket0), sprite(0, 40), sprite(1, 50)};
    const MenuLayerResult r = buildMenuLayer(frame, art, text, 640.0f);
    CHECK(textureAt(r, 10) == kCommon3);    // its own batch: packet 3
    CHECK(textureAt(r, 20) == kCommon0);    // its batch's packet 0
    CHECK(textureAt(r, 30) == kCommon3);    // packet 0 does not write it; the batch before: packet 3
    CHECK(textureAt(r, 40) == kCommon0);    // after the last send: the uploads before, the last first
    CHECK(textureAt(r, 50) == kCommon3);
    CHECK(r.stats.helpersStateOnly == 2);
  }
  {   // the course file's upload shows the course sprite of its course; the information sheet's upload its own pictures; a frame with no send keeps the menus' pictures (R6)
    view::MenuCallFrame frame;
    frame.calls = {sprite(1, 10), send(0x1E30798 + 4 * 7, 1), sprite(0, 20), send(0xFFFFA998)};
    const MenuLayerResult r = buildMenuLayer(frame, art, text, 640.0f);
    CHECK(textureAt(r, 10) == kCourse2 && textureAt(r, 20) == kInfo);
    view::MenuCallFrame plain;
    plain.calls = {sprite(1, 10), helperCall(0x2583A0, {3})};
    CHECK(textureAt(buildMenuLayer(plain, art, text, 640.0f), 10) == kMenus);
  }
  {   // Slot 2 belongs to the current course on results pages, and to the backdrop on ordinary menus.
    MenuLayerArt results = art;
    results.race.courseNameSprite = 1;
    results.race.courseNames = {kCourse2, kPlate5};
    results.backdropSlots.assign(2, {});
    for (auto& slots : results.backdropSlots) slots.fill(kNoTexture);
    results.backdropSlots[1][2] = kCommon3;
    view::MenuCallFrame frame;
    frame.calls = {sprite(1, 10), send(0x1E307A0, 1), sprite(1, 20), send(0x1E307A0, 2), sprite(1, 30), send(0x1E307A0)};
    const MenuLayerResult r = buildMenuLayer(frame, results, text, 640.0f);
    CHECK(textureAt(r, 10) == kCourse2 && textureAt(r, 20) == kPlate5 && textureAt(r, 30) == kCommon3);
  }
  {   // K8 U6: a menus' own page (no race art) with the menus' slots: each sprite takes the section its batch's send uploaded (slot 7 + n the course n, 14 + n the time of day n), whatever the course art says
    constexpr TextureId kSlot8{0x80000608u}, kSlot15{0x80000615u};
    MenuLayerArt menus = art;
    menus.race.enabled = false;
    menus.backdropSlots.assign(2, {});
    for (auto& slots : menus.backdropSlots) slots.fill(kNoTexture);
    menus.backdropSlots[1][8] = kSlot8;
    menus.backdropSlots[0][15] = kSlot15;
    view::MenuCallFrame frame;
    frame.calls = {sprite(1, 10), send(0x1E30798 + 4 * 8, 2), sprite(0, 20), send(0x1E30798 + 4 * 15, 2), sprite(1, 30), send(0x1E30798 + 4 * 15, 2)};
    const MenuLayerResult r = buildMenuLayer(frame, menus, text, 640.0f);
    CHECK(textureAt(r, 10) == kSlot8 && textureAt(r, 20) == kSlot15);
    CHECK(textureAt(r, 30) == kSlot8);   // slot 15 does not write sprite 1: the batch before's slot 8 does
    menus.backdropSlots.clear();         // no slots: the menus' pictures, sends or not
    CHECK(textureAt(buildMenuLayer(frame, menus, text, 640.0f), 10) == kMenus);
  }
  {   // the box: the plate the call names (extra plate + 1) at (x + 1, y + 1), the cell (0, 0) only; no plate: not drawn
    view::MenuCallFrame frame;
    view::MenuCall box = helperCall(0x252CC0, {0x10F, 0x78, 10, 0, 0, kWhite});
    box.extra[0] = 6;
    frame.calls = {box};
    const MenuLayerResult r = buildMenuLayer(frame, art, text, 640.0f);
    CHECK(r.layer.quads.size() == 1 && r.layer.quads[0].x == 0x79 && r.layer.quads[0].y == 11.0f && r.layer.quads[0].width == 396.0f && r.layer.quads[0].texture == kPlate5 && r.stats.notDrawn.empty());
    box.extra[0] = 1;
    frame.calls = {box};
    CHECK(buildMenuLayer(frame, art, text, 640.0f).stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DirectPacket)) == 1);
  }
  {   // the oval: three bands of 24 steps (two of 48 triangles, a fan of 24), opaque black outside, alpha 0x28 inside, anchored Centre on a wide layer
    view::MenuCallFrame frame;
    frame.calls = {helperCall(0x25A110, {0xF6, 0xA8, 0x1A3, 0xCE})};
    const MenuLayerResult r = buildMenuLayer(frame, art, text, 853.0f);
    CHECK(r.layer.triangles.size() == 120 && r.pieces.size() == 1 && r.pieces[0].anchor == view::MenuAnchor::Centre);
    CHECK(std::all_of(r.layer.triangles.begin(), r.layer.triangles.end(), [](const Triangle2d& t) { return t.colour0.red == 0.0f && t.colour0.alpha >= 0.3125f - 1e-6f; }));
  }
  {   // the controller page's own sprite packet (`view::page_fill_packet`, kind 0x2BAEF8): one opaque flat quad of the packet's rectangle and colour (100, 132, 121), centred on a wide layer, at the z it writes (0xFFFFF), so it ends up under the
      // oval and the page's other packets (z 0xFFFFFF) whatever the call order
    view::MenuCallFrame frame;
    namespace fill = view::page_fill_packet;
    view::MenuCall teal = call(view::MenuPrimitive::DirectPacket, {fill::kKind});
    teal.extra[fill::kPlace] = 0u | 44u << 16, teal.extra[fill::kSize] = 640u | 360u << 16, teal.extra[fill::kColour] = 0x80798464u, teal.extra[fill::kDepth] = 0xFFFFFu;
    frame.calls = {helperCall(0x25A110, {0x140, 0xB4, 0x140, 0xE0}), teal};   // the oval first, as the page calls it: the teal is the last call and still ends up at the bottom
    const MenuLayerResult r = buildMenuLayer(frame, art, text, 853.0f);
    CHECK(r.stats.notDrawn.empty() && r.pieces.size() == 2 && r.layer.triangles.size() == 120);
    CHECK(r.layer.quads.size() >= 1);
    const auto fillAt = std::find_if(r.pieces.begin(), r.pieces.end(), [](const MenuPiece& p) { return p.depth == 0xFFFFFu; });
    CHECK(fillAt != r.pieces.end() && fillAt->quadCount == 1 && fillAt->anchor == view::MenuAnchor::Centre && fillAt == r.pieces.begin());   // the first drawn: the bottom
    if (fillAt != r.pieces.end() && fillAt->quadCount == 1) {
      const Quad2d& q = r.layer.quads[fillAt->firstQuad];
      CHECK(q.width == 640.0f && q.height == 360.0f && q.blend == Blend2d::Opaque);
      CHECK(q.y == 44.0f && std::fabs(q.colour.red - 100.0f / 255.0f) < 1e-6f && std::fabs(q.colour.green - 132.0f / 255.0f) < 1e-6f && std::fabs(q.colour.blue - 121.0f / 255.0f) < 1e-6f && q.colour.alpha == 1.0f);
    }
  }
  {   // a helper recorded in the wrong shape (the arguments in `extra`, no integers after the address: the status report's glow once was) draws nothing and counts as not drawn
    view::MenuCallFrame frame;
    view::MenuCall wrong = helperCall(0x25A110, {});
    wrong.extra = {0x104, 0x8C, 0x140, 0xB0};
    frame.calls = {wrong};
    const MenuLayerResult r = buildMenuLayer(frame, art, text, 853.0f);
    CHECK(r.layer.triangles.empty() && r.layer.quads.empty() && r.stats.notDrawn.size() == 1);
  }
  {   // playtest 3.2: the oval closed (a = b = 0, the pick panel's first tick) is drawn, as the game draws it: the outer band closes on the centre, opaque, so the 4:3 screen is black (it drew nothing before)
    view::MenuCallFrame frame;
    frame.calls = {helperCall(0x25A110, {0, 0, 0x1A3, 0xCE})};
    const MenuLayerResult r = buildMenuLayer(frame, art, text, 640.0f);
    CHECK(r.stats.notDrawn.empty() && r.layer.triangles.size() == 120 && r.pieces.size() == 1);
    if (r.layer.triangles.size() == 120) {   // the outer band's first 48: an edge on the screen's ellipse, the other corner on the centre, opaque
      bool closed = true;
      for (std::size_t i = 0; i < 48; ++i) {
        const Triangle2d& t = r.layer.triangles[i];
        const float xs[3] = {t.x0, t.x1, t.x2}, ys[3] = {t.y0, t.y1, t.y2};
        const float alphas[3] = {t.colour0.alpha, t.colour1.alpha, t.colour2.alpha};
        int atCentre = 0;
        for (int k = 0; k < 3; ++k) {
          if (xs[k] == 419.0f && ys[k] == 206.0f) ++atCentre;
          if (alphas[k] != 1.0f) closed = false;
        }
        if (atCentre == 0) closed = false;
      }
      CHECK(closed);
    }
  }
  {   // K8 music player: a box row of the player (`0x252CC0` with no plate) takes its picture from the file the writer `0x258350(n)` closing its batch sends (slot n, the art's file n - first slot), at
      // (x + row.x + 1, y + row.y + 1); a slot whose file does not write the row, and a row the art lacks, draw nothing; the filter `0x258298` is a register write
    constexpr TextureId kFile8{0x80000708u};
    MenuLayerArt player = raceArt();
    player.race.writerFirstSlot = 8;
    MenuRaceArt::WriterCell tile;
    tile.x = 2, tile.y = 3, tile.width = 64, tile.height = 64;
    tile.byFile[0] = kFile8;
    player.race.writerBoxRows = {{0x11E, tile}};
    const auto boxAt = [](std::uint32_t row, std::uint32_t x, std::uint32_t y) { return helperCall(0x252CC0, {row, x, y, 0, 0, kWhite}); };
    const auto writer = [](std::uint32_t n) {   // as the kit records it: n in `extra[0]` (`view::packet_writer`)
      view::MenuCall c = call(view::MenuPrimitive::DirectPacket, {0x258350});
      c.extra[0] = n;
      return c;
    };
    view::MenuCallFrame frame;
    frame.calls = {helperCall(0x258298, {1}), boxAt(0x11E, 100, 50), boxAt(0x11F, 200, 50), writer(8), boxAt(0x11E, 300, 50), writer(9), helperCall(0x258298, {0})};
    const MenuLayerResult r = buildMenuLayer(frame, player, text, 640.0f);
    CHECK(r.layer.quads.size() == 1 && r.stats.helpersStateOnly == 4 && r.stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DirectPacket)) == 2);
    if (r.layer.quads.size() == 1) CHECK(r.layer.quads[0].x == 103.0f && r.layer.quads[0].y == 54.0f && r.layer.quads[0].width == 64.0f && r.layer.quads[0].texture == kFile8);
    MenuLayerArt menus = player;   // a menus' own page (no race art): the writer is no batch boundary there and the box row is not drawn
    menus.race.enabled = false;
    CHECK(buildMenuLayer(frame, menus, text, 640.0f).layer.quads.empty());
    // A race-side frame whose writer sends another slot (0x14, as the options' pages do) batches as before: the sprite takes the packet of the switch after it, not the writer's
    view::MenuCallFrame other;
    other.calls = {helperCall(0x25B868, {0, 10, 20, kWhite}), writer(0x14), helperCall(0x2583A0, {2})};
    const MenuLayerResult o = buildMenuLayer(other, player, text, 640.0f);
    CHECK(o.layer.quads.size() == 1 && o.layer.quads[0].texture == kPacket2);
  }
  {   // K8 music player: the help's arrow `0x2A5450(x, y, size, direction, colour)`: one flat triangle written twice, alpha blended, depth 0xFFFFFF; the tip 5 size / 6 above (0) or below (1), size left (2) or
      // right (3), the base size across through the point; another direction draws nothing
    const auto arrow = [&](std::uint32_t direction) {
      view::MenuCallFrame frame;
      frame.calls = {helperCall(0x2A5450, {320, 200, 12, direction, 0x40FFFFFFu})};
      return buildMenuLayer(frame, art, text, 640.0f);
    };
    const MenuLayerResult left = arrow(2);
    CHECK(left.stats.notDrawn.empty() && left.layer.triangles.size() == 2 && left.pieces.size() == 1 && left.pieces[0].depth == 0xFFFFFFu);
    if (left.layer.triangles.size() == 2) {
      const Triangle2d& t = left.layer.triangles[0];
      CHECK(t.x0 == 308.0f && t.y0 == 200.0f && t.x1 == 320.0f && t.y1 == 194.0f && t.x2 == 320.0f && t.y2 == 206.0f && t.blend == Blend2d::Alpha && t.colour0.alpha == 0.5f);
    }
    const MenuLayerResult up = arrow(0);
    CHECK(up.layer.triangles.size() == 2 && up.layer.triangles[0].y0 == 190.0f && up.layer.triangles[0].x1 == 314.0f && up.layer.triangles[0].x2 == 326.0f);
    const MenuLayerResult down = arrow(1), right = arrow(3);
    CHECK(down.layer.triangles.size() == 2 && down.layer.triangles[0].y0 == 210.0f && down.layer.triangles[0].y1 == 200.0f);
    CHECK(right.layer.triangles.size() == 2 && right.layer.triangles[0].x0 == 332.0f && right.layer.triangles[0].y1 == 194.0f && right.layer.triangles[0].y2 == 206.0f);
    CHECK(arrow(4).layer.triangles.empty() && arrow(4).stats.notDrawn.at(static_cast<std::uint8_t>(view::MenuPrimitive::DirectPacket)) == 1);
  }
}

// Pieces at the left, the middle and the right, a cover, and a pair that touch and are centred together.
view::MenuCallFrame anchorFrame() {
  view::MenuCallFrame frame;
  const auto fill = [&](std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h, view::MenuAnchor anchor = view::MenuAnchor::Default) {
    view::MenuCall c = call(view::MenuPrimitive::Fill, {0, kWhite, 0, 1});
    c.extra = {x, y, w, h};
    c.anchor = anchor;
    frame.calls.push_back(c);
  };
  fill(0, 0, 640, 448);      // a cover: stretches
  fill(10, 10, 40, 20);      // left
  fill(590, 10, 40, 20);     // right
  fill(300, 100, 40, 20);    // centre
  fill(100, 200, 100, 20);   // these two touch and their centre, 215, is within 107 of 320: centred
  fill(200, 200, 130, 20);
  fill(20, 300, 40, 20, view::MenuAnchor::Right);   // its own anchor wins
  return frame;
}

void testAnchors() {
  const MenuLayerResult narrow = buildInCallOrder(anchorFrame(), makeArt(), kLookup, 640.0f);
  CHECK(narrow.layer.quads.size() == 7 && narrow.layer.quads[1].x == 10.0f && narrow.layer.quads[0].width == 640.0f);
  const MenuLayerResult wide = buildInCallOrder(anchorFrame(), makeArt(), kLookup, 853.0f);
  CHECK(wide.layer.width == 853.0f && wide.layer.quads.size() == 7);
  CHECK(wide.pieces[0].anchor == view::MenuAnchor::Stretch && wide.layer.quads[0].x == 0.0f && wide.layer.quads[0].width == 853.0f);
  CHECK(wide.pieces[1].anchor == view::MenuAnchor::Left && wide.layer.quads[1].x == 10.0f);
  CHECK(wide.pieces[2].anchor == view::MenuAnchor::Right && wide.layer.quads[2].x == 590.0f + 213.0f);
  CHECK(wide.pieces[3].anchor == view::MenuAnchor::Centre && wide.layer.quads[3].x == 300.0f + 106.0f);
  CHECK(wide.pieces[4].anchor == view::MenuAnchor::Centre && wide.pieces[5].anchor == view::MenuAnchor::Centre && wide.layer.quads[4].x == 100.0f + 106.0f && wide.layer.quads[5].x == 200.0f + 106.0f);
  CHECK(wide.pieces[6].anchor == view::MenuAnchor::Right && wide.layer.quads[6].x == 20.0f + 213.0f);
  // the pieces keep their 4:3 boxes for the test to read
  CHECK(wide.pieces[2].x0 == 590.0f && wide.pieces[2].x1 == 630.0f);
  // a width that is not whole, or under 640, is made 640
  CHECK(buildInCallOrder(anchorFrame(), makeArt(), kLookup, 853.5f).layer.width == 640.0f && buildInCallOrder(anchorFrame(), makeArt(), kLookup, 600.0f).layer.width == 640.0f);
}

// Anchoring cannot push two pieces into each other: A and C touch and are centred together, B is a separate piece at the left whose own centre would leave it at the edge, so A would slide over it.
void testAnchorsKeepApart() {
  view::MenuCallFrame frame;
  const auto fill = [&](std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) {
    view::MenuCall c = call(view::MenuPrimitive::Fill, {0, kWhite, 0, 1});
    c.extra = {x, y, w, h};
    frame.calls.push_back(c);
  };
  fill(100, 0, 50, 12);    // A
  fill(140, 12, 420, 8);   // C touches A: the cluster {A, C} is centred
  fill(160, 0, 40, 10);    // B touches neither
  const MenuLayerResult r = buildInCallOrder(frame, makeArt(), kLookup, 768.0f);
  const Quad2d& a = r.layer.quads[0];
  const Quad2d& b = r.layer.quads[2];
  CHECK(a.x + a.width <= b.x || b.x + b.width <= a.x);   // they did not overlap at 4:3 and do not now
}

void testWidth() {
  CHECK(menuLayerWidth(597, 448) == 640.0f && menuLayerWidth(1280, 960) == 640.0f && menuLayerWidth(800, 1000) == 640.0f);
  CHECK(menuLayerWidth(1920, 1080) == 853.0f && menuLayerWidth(2560, 1080) == 1138.0f && menuLayerWidth(3840, 1080) == 1707.0f);
  CHECK(menuLayerWidth(0, 0) == 640.0f && menuLayerWidth(100000, 100) == kLayer2dMaxWidth);
}

}  // namespace

// The main menu's silhouette (`Silhouette` with the host's posed figure): the triangles handed to the figure pass as they are, one quad that composites its picture (one alpha, no second darkening where triangles overlap), the request's fade as the alpha, the motion's colour as
// the pixel's bytes, a depth over the lattice's and under the lettering's, centred on a wider layer, and nothing drawn (counted) without a figure.
void testSilhouette() {
  // Three triangles, the third overlapping the first two (a square from (10, 10) to (30, 30) cut on its diagonal, and a triangle over its middle).
  const std::vector<std::array<float, 6>> triangles = {{10, 10, 30, 10, 10, 30}, {30, 10, 30, 30, 10, 30}, {15, 12, 28, 12, 20, 28}};
  CHECK(figureAlpha(0) == 0.0f && figureAlpha(48) == 0.5625f && figureAlpha(24) == 0.28125f && figureAlpha(60) == 0.5625f);

  MenuFigureShape figure;
  figure.triangles = triangles;
  figure.colour = 0x5B8600;   // (0, 134, 91)
  view::MenuCallFrame frame;
  const auto rect = [&](std::uint32_t depth, std::uint32_t x) {
    view::MenuCall c = call(view::MenuPrimitive::Fill, {0, 0x80000000u, depth, 1});
    c.extra = {x, 0, 10, 10};
    frame.calls.push_back(c);
  };
  rect(0xFFFFFF, 200);   // the lettering (called before the viewer, nearest)
  rect(0x15C, 300);      // the lattice's nearest vertex (called after)
  view::MenuSceneRequest request;
  request.kind = view::kindOf(view::MenuSceneKind::Silhouette);
  request.site = 0x24F270;
  request.words[view::silhouette_word::kFade] = 48;
  frame.scenes.push_back(request);
  const MenuLayerResult r = buildMenuLayer(frame, makeArt(), kLookup, 640.0f, nullptr, nullptr, nullptr, &figure);
  CHECK(r.stats.figureTriangles == 3 && r.stats.figuresNotDrawn == 0 && r.layer.quads.size() == 3 && r.layer.triangles.empty() && r.pieces.size() == 3);
  CHECK(r.figure.triangles == triangles && r.figure.width == 640.0f && r.figure.offsetX == 0.0f);   // the triangles go to the figure pass as they are
  if (r.pieces.size() == 3 && r.layer.quads.size() == 3) {
    CHECK(r.pieces[0].depth == 0x15C && r.pieces[1].quadCount == 1 && r.pieces[2].depth == 0xFFFFFF);   // painted: the lattice, the figure, the lettering
    CHECK(r.pieces[1].anchor == view::MenuAnchor::Centre);
    const Quad2d& q = r.layer.quads[r.pieces[1].firstQuad];
    CHECK(q.texture == kBoundPicture0 && q.blend == Blend2d::Alpha && q.filter == Filter2d::Point && q.x == 0.0f && q.width == 640.0f && q.height == kLayer2dHeight);   // the coverage picture, over the whole layer
    CHECK(q.colour.red == 0.0f && q.colour.green == 134.0f / 255.0f && q.colour.blue == 91.0f / 255.0f && q.colour.alpha == 0.5625f);   // the motion's colour at the fade's alpha
    CHECK(r.pieces[0].firstQuad < r.pieces[1].firstQuad && r.pieces[1].firstQuad < r.pieces[2].firstQuad);   // between the lattice's quad and the lettering's
  }
  const MenuLayerResult wide = buildMenuLayer(frame, makeArt(), kLookup, 853.0f, nullptr, nullptr, nullptr, &figure);
  CHECK(wide.figure.width == 853.0f && wide.figure.offsetX == 106.0f);   // the 4:3 picture centred in the layer
  if (wide.pieces.size() == 3) CHECK(wide.layer.quads[wide.pieces[1].firstQuad].width == 853.0f && wide.layer.quads[wide.pieces[1].firstQuad].x == 0.0f);   // -106, then the piece's centring
  // No figure lent: counted, nothing drawn; a fade of 0 (a motion's first or last tick): nothing drawn.
  const MenuLayerResult none = buildMenuLayer(frame, makeArt(), kLookup, 640.0f);
  CHECK(none.stats.figuresNotDrawn == 1 && none.layer.quads.size() == 2 && none.figure.triangles.empty());
  frame.scenes[0].words[view::silhouette_word::kFade] = 0;
  const MenuLayerResult faded = buildMenuLayer(frame, makeArt(), kLookup, 640.0f, nullptr, nullptr, nullptr, &figure);
  CHECK(faded.layer.quads.size() == 2 && faded.figure.triangles.empty());
}

// K8 U5: the factory's own packets. The place a request is made at among the frame's calls (the calls made before it: `MenuSceneRequest::callsBefore`, as `MenuKit::sceneRequest` records it); the checks
// below read the draw order, not the mechanism.
void placeAt(view::MenuSceneRequest& request, std::uint32_t callsBefore) { request.callsBefore = callsBefore; }

std::uint32_t floatBits(float f) {
  std::uint32_t u;
  std::memcpy(&u, &f, 4);
  return u;
}

// A FlatQuad made between two calls is drawn in that place: at the text's depth, under the call made before it and over the calls made after it (equal depths: the earlier on top); made after every call it
// lies under them all. Its two triangles carry the top colour on the top corners.
void testFlatQuadPlace() {
  for (const std::uint32_t place : {1u, 3u}) {
    view::MenuCallFrame frame;
    for (const std::uint32_t x : {0u, 100u, 200u}) frame.calls.push_back(call(view::MenuPrimitive::Sprite, {0, x, 50, 0xFFFFFF, 1, kWhite}));
    view::MenuSceneRequest quad;
    quad.kind = view::kindOf(view::MenuSceneKind::FlatQuad);
    quad.words[view::flat_quad_word::kX0] = 10;
    quad.words[view::flat_quad_word::kY0] = 20;
    quad.words[view::flat_quad_word::kX1] = 110;
    quad.words[view::flat_quad_word::kY1] = 60;
    quad.words[view::flat_quad_word::kTop] = 0x800000FFu;      // red (a plain colour: 8-bit channels)
    quad.words[view::flat_quad_word::kBottom] = 0x80FF0000u;   // blue
    placeAt(quad, place);
    frame.scenes.push_back(quad);
    const MenuLayerResult r = buildMenuLayer(frame, makeArt(), kLookup, 640.0f);
    CHECK(r.layer.quads.size() == 3 && r.layer.triangles.size() == 2);
    if (r.layer.quads.size() != 3 || r.layer.triangles.size() != 2) continue;
    // painted first to last: the sprites from the latest call to the earliest (x 200, 100, 0: the sheet's record adds 4)
    CHECK(r.layer.quads[0].x == 204.0f && r.layer.quads[1].x == 104.0f && r.layer.quads[2].x == 4.0f);
    const std::uint32_t under = place == 1 ? 2u : 0u;   // between calls 0 and 1: over the two later sprites, under the first; after them all: under every sprite
    for (const Triangle2d& t : r.layer.triangles) CHECK(t.quadsBefore == under);
    const Triangle2d& a = r.layer.triangles[0];
    CHECK(a.x0 == 10.0f && a.y0 == 20.0f && a.x2 == 10.0f && a.y2 == 60.0f && a.colour0.red == 1.0f && a.colour2.blue == 1.0f && a.colour2.red == 0.0f);
  }
}

// A FlatDisc (`0x259B18`) is a fan of twelve triangles from the centre, its rim closing at (x + r, y); a PosedGlyph with no glyph in font 0 (or no scale) draws nothing and is counted.
void testFlatDiscAndPosedGlyph() {
  view::MenuCallFrame frame;
  view::MenuSceneRequest disc;
  disc.kind = view::kindOf(view::MenuSceneKind::FlatDisc);
  disc.words[view::flat_disc_word::kX] = 100;
  disc.words[view::flat_disc_word::kY] = 50;
  disc.words[view::flat_disc_word::kRadius] = 20;
  disc.words[view::flat_disc_word::kColour] = kWhite;
  placeAt(disc, 0);
  frame.scenes.push_back(disc);
  const MenuLayerResult r = buildMenuLayer(frame, makeArt(), kLookup, 640.0f);
  CHECK(r.layer.triangles.size() == 12);
  if (r.layer.triangles.size() == 12) {
    for (const Triangle2d& t : r.layer.triangles) CHECK(t.x0 == 100.0f && t.y0 == 50.0f);
    CHECK(r.layer.triangles[11].x2 == 120.0f && r.layer.triangles[11].y2 == 50.0f);   // the rim closes at (x + r, y)
    CHECK(std::fabs(r.layer.triangles[0].x1 - 120.0f) <= 1.0f && std::fabs(r.layer.triangles[0].y1 - 50.0f) <= 1.0f);   // and starts there (each point truncated as the game's)
    for (std::size_t i = 0; i + 1 < 12; ++i) CHECK(r.layer.triangles[i].x2 == r.layer.triangles[i + 1].x1 && r.layer.triangles[i].y2 == r.layer.triangles[i + 1].y1);   // a closed fan
  }

  view::MenuCallFrame glyphs;
  view::MenuSceneRequest glyph;
  glyph.kind = view::kindOf(view::MenuSceneKind::PosedGlyph);
  glyph.words[view::posed_glyph_word::kGlyph] = 0x10;   // the art's font 0 holds no glyphs
  glyph.words[view::posed_glyph_word::kColour] = kWhite;
  glyph.words[view::posed_glyph_word::kScale] = floatBits(1.0f);
  placeAt(glyph, 0);
  glyphs.scenes.push_back(glyph);
  MenuLayerArt art = makeArt();
  MenuLayerResult none = buildMenuLayer(glyphs, art, kLookup, 640.0f);
  CHECK(none.stats.posedGlyphsNotDrawn == 1 && none.layer.triangles.empty() && none.pieces.empty());
  // with the glyph in the font it is drawn; with no scale it is not
  MenuLetterTriangleArt tri;
  tri.x = {0, 16, 0};
  tri.y = {0, 0, 32};
  art.letters.fonts[0].glyphs.resize(0x11);
  art.letters.fonts[0].glyphs[0x10].triangles.push_back(tri);
  art.letters.verticalSqueeze = 1.0f;
  const MenuLayerResult drawn = buildMenuLayer(glyphs, art, kLookup, 640.0f);
  CHECK(drawn.stats.posedGlyphsNotDrawn == 0 && drawn.layer.triangles.size() == 1);
  glyphs.scenes[0].words[view::posed_glyph_word::kScale] = 0;
  CHECK(buildMenuLayer(glyphs, art, kLookup, 640.0f).stats.posedGlyphsNotDrawn == 1);
}

int main() {
  testSilhouette();
  try {
  testSprite();
  testNarrowedSprite();
  testModeBand();
  testShiftedSprite();
  testJoinGap();
  testInfoGlyphs();
  testInfoLineOneAnchor();
  testArrow();
  testText();
  testEndingRollAnchor();
  testFillAndLine();
  testDepthOrder();
  testFlatQuadPlace();
  testFlatDiscAndPosedGlyph();
  testPoolText();
  testLetters();
  testMeshRequests();
  testStraddlingCluster();
  testPanelAndLines();
  testEasing();
  testNotDrawn();
  testBarsWithoutRaceArt();
  testScreenFillOrder();
  testRaceHelpers();
  testRaceSends();
  testAnchors();
  testAnchorsKeepApart();
  testWidth();
  } catch (const std::exception& e) {
    std::printf("FAIL exception: %s\n", e.what());
    return 1;
  }
  if (g_failures != 0) std::printf("%d check(s) failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
