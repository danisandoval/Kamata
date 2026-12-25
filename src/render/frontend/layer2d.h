#pragma once
// The 2D layer's slot (docs/behaviour/render-layer2d.md; K3 plan section 4, R3 and R5): the interface between the piece that decides what a flat
// picture on the screen is (the HUD, later the menus) and the frontend that carries it to the picture. A producer fills a `Layer2d` (a list of quads and a list of triangles
// in a fixed virtual space, back to front, each triangle over the quads before it, by default all of them); the frontend copies it into the frame's command stream untouched and hashes it with the rest; the
// executor draws it after the upscaler, on a target of its own (the HUD is never jittered, upscaled or smeared by the temporal history).
//
// FROZEN with version 1 on the day this header merges (version 2 added the triangles, 3 the width, 4 textured triangles placed among the quads) (docs/status/k3-r3.md): no field is removed, retyped or reordered. An addition, a larger
// capacity or a new blend mode bumps `kLayer2dVersion`, goes into `hashLayer2d` in the same change (the hasher unpacks every struct by structured
// binding, so a member added without it stops the build) and is announced to the producers before it merges.
//
// Plain data: no graphics API type, no pointer, no descriptor slot. A texture is a logical id (below); the executor maps ids to resources.
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "render/frontend/texture_id.h"

#include "render/frontend/game_screen.h"

namespace kamata::render {

// Version 7 (K8, the gauges): a quad's alpha test (`Quad2d::alphaTest`, `alphaRef`), the chip's "alpha at most the reference" with the failing pixels discarded, and `Blend2d::AddColour`; a layer whose quads leave
// the test off and use no new blend hashes as before but for the version (the two members are mixed in only when the test is on).
// Version 6 (K8, the ending): `Blend2d::Scale`, a blend that multiplies what lies under (the graphics chip's `Cd * As` blend: the staff roll's lit grid and the beams' brightening); a layer without it hashes as before
// but for the version.
// Version 5 (K8 U6): a quad or triangle may name a bound picture (`kBoundPicture0`, `kBoundPicture1`, texture_id.h), a picture another pass drew this frame and handed to the HUD pass (the course card's
// trail buffers; only the menus' recorder binds them), and `kMaxTriangles2d` is 16,384 (2,048 before). Version 4 (K8 U0b): textured triangles and triangles between the quads (`Triangle2d::texture`, its corners' texture coordinates, `filter` and `quadsBefore`); version 3 (K3 R5, k3-hud2):
// `Layer2d::width`, the virtual space's width (the producer builds the layer for the output's aspect); version 2 added the triangle list (below), drawn after the quads; version 1 had quads only.
constexpr std::uint32_t kLayer2dVersion = 7;

// The virtual space the quads are placed in (render-layer2d.md 2): the game's own screen (a Fukami frame and the K3 plan's `--shot` are 640 x 448) at its height, and a width the
// producer chooses (`Layer2d::width`: 640 for the 4:3 screen, 480 times the aspect for a wider output, so that an element keeps the original's size and its margin to the edge it is
// anchored to, docs/behaviour/hud.md 9.12). The origin is the top left corner, x grows to the right and y downwards, one unit is one pixel of that screen. The HUD pass
// (`render::HudPass`) scales the space so that its height is the output's height and its width `width / kLayer2dShownRows` of that (the screen's pixels are not square: Fukami's frames are 597 x 448 for
// 640 x 448), centred horizontally: a width built for the output's aspect fills the output, a 640 layer on a wider output is shown 4:3 in the middle. An output narrower than 4:3 shows the
// layer whole, at the output's width, with bars above and below (K10 B6, D202: letterbox, not a crop; `hudShownHeight`).
constexpr float kLayer2dWidth = static_cast<float>(kGameScreenColumns);
constexpr float kLayer2dHeight = static_cast<float>(kGameScreenRows);
// The 640-wide screen is shown 4:3: one unit of the layer's width is `1 / kLayer2dShownRows` of the output's height on the output (a layer of width `kLayer2dShownRows * aspect` fills a screen of that aspect).
constexpr float kLayer2dShownRows = static_cast<float>(kGameScreenShownRows);
// The widest layer (an output of aspect 6.67, wider than 32:9) and the test every producer and the pass share: a width of at least 640, at most this, and finite.
constexpr float kLayer2dMaxWidth = 3200.0f;
constexpr bool validLayer2dWidth(float width) { return width >= kLayer2dWidth && width <= kLayer2dMaxWidth; }   // false for a NaN

// How a quad meets what is under it. The texture is RGBA8 with straight (not premultiplied) alpha, 1.0 opaque, and the quad's colour multiplies it
// (a texture-less quad is its colour).
enum class Blend2d : std::uint8_t {
  Opaque,    // replaces: the alpha is ignored
  Alpha,     // source over destination: colour * a + under * (1 - a)
  Additive,  // colour * a + under (glows, flashes)
  Scale,     // version 6: under * (2 * a), `a` the quad's alpha times the texture's: 0.5 leaves what lies under as it is, 0 blacks it, 1 doubles it (a factor above 2 is two draws); the colour is not read and
             // the alpha channel under is left as it was (the chip's `Cd * As`, K8 ending)
  AddColour, // version 7: colour + under, the alpha not read by the blend (the chip's `Cs * 0x80 / 128 + Cd`, a fixed factor of one): the sweep gauges' lit arc, whose palette alpha is only the alpha test's
};

// The graphics chip's alpha test on a quad's pixels (version 7, K8 gauges: the palette-sweep tachometers draw their lit arc with "alpha at most the reference", the reference growing with the revs).
// The pixel's alpha is the quad's colour alpha times the texture's, counted in the chip's steps (`round(alpha * 128)`, 0x80 opaque); a pixel that fails is discarded (nothing is written, the chip's
// "fail: keep"). A quad with the test off draws every pixel, as before.
enum class AlphaTest2d : std::uint8_t {
  Off,
  LessEqual,   // keeps the pixels whose alpha is at most `Quad2d::alphaRef`
};

struct Rgba {
  bool operator==(const Rgba&) const = default;
  float red = 1.0f, green = 1.0f, blue = 1.0f, alpha = 1.0f;
};

// How the texture is sampled: bilinear, or the nearest texel (pixel fonts and sharp art).
enum class Filter2d : std::uint8_t {
  Linear,
  Point,
};

// One rectangle of the layer (render-layer2d.md 3). The quad covers x to x + width and y to y + height; its corner (x, y) takes the texture's (u0, v0)
// and the corner (x + width, y + height) takes (u1, v1), 0 to 1 across the whole texture, clamped at the edges, so a negative width or height extends
// the quad to the left or upwards of (x, y) and the texture reads the same way round from the corner it is given at. The quad is then turned by
// `angle` radians, clockwise on the screen, about the point (`pivotX`, `pivotY`) of the virtual space (a needle turns about its hub; 0 leaves the quad
// as it is and the pivot is not read).
struct Quad2d {
  bool operator==(const Quad2d&) const = default;
  float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
  float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
  float angle = 0.0f, pivotX = 0.0f, pivotY = 0.0f;
  TextureId texture = kNoTexture;
  Rgba colour;
  Blend2d blend = Blend2d::Alpha;
  Filter2d filter = Filter2d::Linear;
  AlphaTest2d alphaTest = AlphaTest2d::Off;   // version 7
  std::uint8_t alphaRef = 0;                  // version 7: the reference of `alphaTest`, in the chip's alpha steps (0x80 is opaque); not read while the test is off
};

// `Triangle2d::quadsBefore` of a triangle drawn after every quad of its layer (the default, and the only rule before version 4).
constexpr std::uint32_t kAfterAllQuads = 0xFFFFFFFFu;

// One triangle with a colour at each corner, shaded across it (the pointer's mesh and the slanted corners of the HUD's bands; the course map's car markers are planned). The corners are in
// the virtual space as the quads' are; the order of the three decides nothing (no face is culled); the colours blend as `blend` says.
// Version 4 adds the rest: a triangle may be textured (`texture`, sampled by `filter` at the per-corner coordinates (u0, v0) to (u2, v2), 0 to 1 across the texture, clamped, interpolated
// across the triangle; the sampled RGBA8, straight alpha, is multiplied by the interpolated corner colour, as a quad's texture is by its colour; `kNoTexture` leaves the corner colours alone and the
// coordinates and the filter unread), and may be drawn between the quads: `quadsBefore` is the number of the layer's quads drawn before it (0 under every quad; `kAfterAllQuads`, the default,
// after every quad, as before version 4). The members after `blend` are version 4's, appended so that a producer of version 3 builds the same triangle.
struct Triangle2d {
  bool operator==(const Triangle2d&) const = default;
  float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
  Rgba colour0, colour1, colour2;
  Blend2d blend = Blend2d::Alpha;
  Filter2d filter = Filter2d::Linear;                                        // version 4
  TextureId texture = kNoTexture;                                            // version 4
  float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f, u2 = 0.0f, v2 = 0.0f;    // version 4: corner 0's, 1's and 2's texture coordinates
  std::uint32_t quadsBefore = kAfterAllQuads;                                // version 4
};

// The layer: its quads, drawn in order, the first at the back, and its triangles in order, each placed among the quads by its `quadsBefore` (version 4): the pass draws quads 0 to k - 1, then the
// triangles whose `quadsBefore` is k, then the next quads, and the triangles of `kAfterAllQuads` (or the quad count) over every quad. So `quadsBefore` must not decrease along the list
// (`trianglesInOrder`; a producer that cannot promise it sorts its triangles first, stably). The order is the producer's and is part of the value (hashed as it is); a producer that builds a list
// from a container with no stable order sorts it first.
struct Layer2d {
  bool operator==(const Layer2d&) const = default;
  float width = kLayer2dWidth;   // the virtual space's width (version 3): 640 or wider, hashed
  std::vector<Quad2d> quads;
  std::vector<Triangle2d> triangles;
};

// The most quads and triangles a frame may carry (the executor's buffers are sized by them). A layer over it is refused, never cut: `buildFrame` returns an error for it
// (render-layer2d.md 5), and `hashLayer2d` asserts it.
constexpr std::size_t kMaxQuads2d = 8192;
constexpr std::size_t kMaxTriangles2d = 16384;   // K8 U6: 2048 before; the course card's 3D view sends about 10,000 (112 bytes each on the GPU, one instance each)
constexpr bool withinCapacity(const Layer2d& layer) { return layer.quads.size() <= kMaxQuads2d && layer.triangles.size() <= kMaxTriangles2d; }

// The triangles' place among the quads is well formed (version 4): each `quadsBefore` is `kAfterAllQuads` or at most the quad count (a larger number names quads the layer lacks and is
// refused, not clamped), and the list never goes back (each is at least the one before it, `kAfterAllQuads` counting as the largest). A layer that breaks it is refused as an over-capacity one is:
// `buildFrame` and `HudPass::record` return an error, and `hashLayer2d` asserts it.
constexpr bool trianglesInOrder(const Layer2d& layer) {
  std::uint32_t last = 0;
  for (const Triangle2d& triangle : layer.triangles) {
    if (triangle.quadsBefore != kAfterAllQuads && triangle.quadsBefore > layer.quads.size()) return false;
    if (triangle.quadsBefore < last) return false;
    last = triangle.quadsBefore;
  }
  return true;
}

// The layer names a bound picture (version 5): only a pass that is handed the pictures may draw it (the race's frame builder refuses it).
constexpr bool namesBoundPicture(const Layer2d& layer) {
  for (const Quad2d& quad : layer.quads) {
    if (isBoundPicture(quad.texture)) return true;
  }
  for (const Triangle2d& triangle : layer.triangles) {
    if (isBoundPicture(triangle.texture)) return true;
  }
  return false;
}

// The value-by-value hash (version first, then the quads in order, then the triangles in order, every field of each by value; the counts are mixed in, never the capacity).
std::uint64_t hashLayer2d(const Layer2d& layer);

static_assert(std::is_trivially_copyable_v<Quad2d>, "a quad is plain data");
static_assert(std::is_trivially_copyable_v<Triangle2d>, "a triangle is plain data");

}  // namespace kamata::render
