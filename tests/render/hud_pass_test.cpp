// The pass that draws the 2D layer (src/render/hud_pass) on the GPU, on every hardware adapter, with the D3D12 debug layer on: a layer drawn into the HUD target and read back, checked
// at hand-chosen pixels: the target is cleared to transparent, a flat quad is premultiplied, a textured quad samples its sheet at the texels the corners name (point filter), a
// quad turns about its pivot clockwise, quads blend in order, and a layer or a quad the pass cannot take is refused. Offscreen. Exit codes: 0 passed, 1 a check failed or the
// device was lost, 77 nothing could run (as the executor's test).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "assets/hud/hud_art.h"
#include "render/execute/readback.h"
#include "render/hud_pass/hud_pass.h"
#include "render/hud_pass/scale/hud_scale.h"
#include "render/post/hud_target.h"
#include "rhi/error.h"

using namespace kamata::render;
namespace rhi = kamata::rhi;
namespace assets = kamata::assets;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      std::printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                   \
    }                                                                 \
  } while (0)

// The target is 4:3 (the layer's 640 x 448 screen is shown 4:3, render-layer2d.md 2): 448 x 336, so the layer's x is scaled by 0.7 and its y by 0.75.
constexpr std::uint32_t kWidth = 448, kHeight = 336;

struct Pixel {
  int r, g, b, a;
};

Pixel at(const std::vector<std::uint8_t>& image, std::uint32_t x, std::uint32_t y, std::uint32_t width = kWidth) {
  const std::size_t i = (std::size_t{y} * width + x) * 4;
  return {image[i], image[i + 1], image[i + 2], image[i + 3]};
}
bool near(int a, int b, int tolerance = 2) { return std::abs(a - b) <= tolerance; }
bool is(const Pixel& p, int r, int g, int b, int a, int tolerance = 2) { return near(p.r, r, tolerance) && near(p.g, g, tolerance) && near(p.b, b, tolerance) && near(p.a, a, tolerance); }

Quad2d flat(float x, float y, float w, float h, Rgba colour, Blend2d blend = Blend2d::Alpha) {
  Quad2d q;
  q.x = x;
  q.y = y;
  q.width = w;
  q.height = h;
  q.colour = colour;
  q.blend = blend;
  q.texture = kNoTexture;
  return q;
}

std::vector<std::uint8_t> draw(rhi::Device& device, HudPass& pass, const Layer2d& layer, std::uint32_t width = kWidth, std::uint32_t frame = 0, std::uint32_t height = kHeight) {
  const auto target = makeHudTarget(device, width, height);
  rhi::CommandList* cl = device.begin();
  const kamata::core::Status status = pass.record(*cl, *target, layer, frame);
  CHECK(status.ok());
  device.wait(device.submit(cl));
  return readTexture(device, *target);
}

assets::HudSheet solid(std::uint8_t r, std::uint8_t g, std::uint8_t b) {   // one texel
  assets::HudSheet sheet;
  sheet.width = sheet.height = 1;
  sheet.rgba = {r, g, b, 255};
  return sheet;
}

// The sweep's ticks in miniature: 4 x 1 texels, clear (alpha 0), a white tick whose palette alpha is 100 of 128, clear, a white tick whose alpha is 40 of 128.
assets::HudSheet ticks() {
  assets::HudSheet sheet;
  sheet.width = 4;
  sheet.height = 1;
  sheet.rgba = {0, 0, 0, 0, 255, 255, 255, 199, 0, 0, 0, 0, 255, 255, 255, 80};
  return sheet;
}

assets::HudSheet checker() {   // 2 x 2 texels: red, green / blue, white
  assets::HudSheet sheet;
  sheet.width = sheet.height = 2;
  sheet.rgba = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
  return sheet;
}

// The layer's pieces reach an output whose ratio to the 640 x 448 grid is not a whole number without a seam (hud_scale.h): at every size of the owner's list (the oracle's 597 x 448, 640 x 448, 1280 x 960,
// 1920 x 1080, 2560 x 1080, 3440 x 1440, 3840 x 2160) a layer of a green piece and a red piece that touch at a place that is not a whole output pixel, and two one-pixel rules at places that are not whole
// either, comes out with every pixel on the blend line of the colours it can have (no third colour, no gap between the touching pieces) and the rules' coverage is the same on every row and column
// (a line dropped or doubled by the resample would change it).
void seamsAt(rhi::Device& device, HudPass& pass, std::uint32_t width, std::uint32_t height) {
  const float aspect = static_cast<float>(width) / static_cast<float>(height);
  Layer2d layer;
  layer.width = std::max(640.0f, kLayer2dShownRows * aspect);
  const float middle = layer.width * 0.5f;
  layer.quads.push_back(flat(40.0f, 100.0f, middle - 40.0f + 0.4f, 200.0f, {0, 1, 0, 1}));      // green, then red from a fractional layer position on: the two touch
  layer.quads.push_back(flat(middle + 0.4f, 100.0f, middle - 40.0f - 0.4f, 200.0f, {1, 0, 0, 1}));
  layer.quads.push_back(flat(30.3f, 20.0f, 1.0f, 60.0f, {1, 1, 1, 1}));                      // a white rule one layer pixel wide, upright
  layer.quads.push_back(flat(400.0f, 330.6f, 120.0f, 1.0f, {1, 1, 1, 1}));                     // and one across
  Quad2d cell = flat(150.0f, 330.3f, 40.0f, 40.0f, {1, 1, 1, 1});                            // the checker sheet's red cell, point-sampled: the green, blue and white beside it must not show
  cell.texture = kFirstHudTexture;
  cell.filter = Filter2d::Point;
  cell.u1 = cell.v1 = 0.5f;
  layer.quads.push_back(cell);
  const auto image = draw(device, pass, layer, width, 0, height);
  const float acrossRatio = static_cast<float>(height) / kLayer2dShownRows;                    // output pixels to a layer unit
  const float downRatio = static_cast<float>(height) / kLayer2dHeight;
  const auto pixel = [&](std::uint32_t x, std::uint32_t y) { return at(image, x, y, width); };
  const std::uint32_t top = static_cast<std::uint32_t>(std::ceil(105.0f * downRatio)) + 1, bottom = static_cast<std::uint32_t>(std::floor(295.0f * downRatio)) - 1;
  int bad = 0, blended = 0;
  for (std::uint32_t y = top; y <= bottom; y += (bottom - top) / 7 + 1) {
    for (std::uint32_t x = static_cast<std::uint32_t>(45.0f * acrossRatio) + 2; x + 2 < static_cast<std::uint32_t>((layer.width - 40.0f) * acrossRatio); ++x) {
      const Pixel p = pixel(x, y);
      const bool onTheLine = p.a >= 253 && p.b <= 2 && std::abs(p.r + p.g - 255) <= 3;   // opaque green, opaque red or a mix of them
      if (!onTheLine) ++bad;
      if (p.r > 3 && p.g > 3) ++blended;
    }
  }
  CHECK(bad == 0);                                      // not a gap, not a third colour
  CHECK(blended <= 8 * 1);                              // at most one mixed pixel on each of the eight rows
  // The upright rule: its coverage (the sum of alpha across a row) is one layer pixel in output pixels, on every row of it; the horizontal rule's, down a column.
  double worstAcross = 0.0, worstDown = 0.0;
  for (std::uint32_t y = static_cast<std::uint32_t>(std::ceil(22.0f * downRatio)); y < static_cast<std::uint32_t>(78.0f * downRatio); y += 3) {
    double sum = 0.0;
    for (std::uint32_t x = static_cast<std::uint32_t>(26.0f * acrossRatio); x < static_cast<std::uint32_t>(36.0f * acrossRatio); ++x) sum += pixel(x, y).a / 255.0;
    worstAcross = std::max(worstAcross, std::abs(sum - acrossRatio));
  }
  for (std::uint32_t x = static_cast<std::uint32_t>(std::ceil(410.0f * acrossRatio)); x < static_cast<std::uint32_t>(510.0f * acrossRatio); x += 5) {
    double sum = 0.0;
    for (std::uint32_t y = static_cast<std::uint32_t>(326.0f * downRatio); y < static_cast<std::uint32_t>(336.0f * downRatio); ++y) sum += pixel(x, y).a / 255.0;
    worstDown = std::max(worstDown, std::abs(sum - downRatio));
  }
  std::printf("    seams %ux%u: bad %d, mixed %d, rule coverage error across %.3f down %.3f\n", width, height, bad, blended, worstAcross, worstDown);
  CHECK(worstAcross < 0.05 && worstDown < 0.05);
  // The shader's weights are the pure function's: the rule's alpha in every output column is `hudBoxTaps` over the picture pixels of its block (layer pixel 30, k pixels each).
  const std::uint32_t k = hudLayerScale(height);
  const float step = kLayer2dShownRows * static_cast<float>(k) / static_cast<float>(height);
  const float origin = (static_cast<float>(width) - static_cast<float>(height) * layer.width / kLayer2dShownRows) * 0.5f;   // the layer is centred in the target (a 640 one in a 597 wide target hangs over a third of a pixel)
  int off = 0;
  const std::uint32_t row = static_cast<std::uint32_t>(50.0f * downRatio);
  for (std::uint32_t x = static_cast<std::uint32_t>(28.0f * acrossRatio); x < static_cast<std::uint32_t>(33.0f * acrossRatio); ++x) {
    const BoxTaps taps = hudBoxTaps((static_cast<float>(x) - origin) * step, step, layer.width * static_cast<float>(k));
    float alpha = 0.0f;
    for (std::uint32_t i = 0; i < taps.count; ++i) {
      const std::int32_t source = taps.first + static_cast<std::int32_t>(i);
      if (source >= static_cast<std::int32_t>(30 * k) && source < static_cast<std::int32_t>(31 * k)) alpha += taps.weight[i];
    }
    if (std::abs(pixel(x, row).a - static_cast<int>(std::lround(alpha * 255.0f))) > 2) ++off;
  }
  CHECK(off == 0);
  // The cell: inside it only red (and the blend towards the transparent around it), at any scale.
  int foreign = 0;
  for (std::uint32_t y = static_cast<std::uint32_t>(333.0f * downRatio); y < static_cast<std::uint32_t>(367.0f * downRatio); y += 3) {
    for (std::uint32_t x = static_cast<std::uint32_t>(153.0f * acrossRatio); x < static_cast<std::uint32_t>(187.0f * acrossRatio); ++x) {
      const Pixel p = pixel(x, y);
      if (p.g > 2 || p.b > 2 || p.a < 253) ++foreign;
    }
  }
  CHECK(foreign == 0);
}

// A layer built for the output's aspect is whole units wide (853 for the 853.33 of a 16:9 output) and is shown at the output's width (hud_scale.h, `hudShownWidth`; the shader repeats it): one opaque quad across
// the whole layer covers the first and last output columns entirely, on every row (before, they were covered by 62.5 % of a pixel: alpha 159 at 1920 x 1080 and 1280 x 720).
void edgeColumnsAreCovered(rhi::Device& device, HudPass& pass) {
  for (const auto& size : {std::pair<std::uint32_t, std::uint32_t>{1920, 1080}, {1280, 720}}) {
    Layer2d layer;
    layer.width = 853.0f;
    layer.quads.push_back(flat(0.0f, 0.0f, layer.width, 448.0f, {1, 0, 0, 1}, Blend2d::Opaque));
    const auto image = draw(device, pass, layer, size.first, 0, size.second);
    int thin = 0;
    for (std::uint32_t y = 0; y < size.second; ++y) {
      if (at(image, 0, y, size.first).a < 255 || at(image, size.first - 1, y, size.first).a < 255) ++thin;
    }
    std::printf("    edge columns %ux%u: %d of %u rows not fully covered\n", size.first, size.second, thin, size.second);
    CHECK(thin == 0);
  }
}

// The resample by row bands (`hudResolveBands`) gives the whole resample's picture byte for byte: the demo's two bars (and a third, translucent one in the middle), at
// sizes whose layer is wider than 4:3 and letterboxed, drawn once as they are (banded) and once with a transparent turned quad added, which forces the whole resample and changes no
// pixel of the layer picture (alpha blending of a colour of alpha 0 leaves what lies under it as it is).
void bandsEqualTheWholeResample(rhi::Device& device, HudPass& pass) {
  for (const auto& size : {std::pair<std::uint32_t, std::uint32_t>{3024, 1964}, {1920, 1080}, {3840, 2160}, {1280, 960}}) {
    const float aspect = static_cast<float>(size.first) / static_cast<float>(size.second);
    Layer2d bars;
    bars.width = std::max(640.0f, kLayer2dShownRows * aspect);
    bars.quads.push_back(flat(0.0f, -36.1346f, bars.width, 53.1202f, {0, 0, 0, 1}));
    bars.quads.push_back(flat(0.0f, 432.709f, bars.width, 48.501f, {0, 0, 0, 1}));
    bars.quads.push_back(flat(100.3f, 200.4f, 300.0f, 7.3f, {1, 0.5f, 0.25f, 0.6f}));
    Layer2d whole = bars;
    Quad2d nothing = flat(0.0f, 0.0f, bars.width, 448.0f, {0, 0, 0, 0});
    nothing.angle = 0.5f;
    whole.quads.push_back(nothing);
    const auto banded = draw(device, pass, bars, size.first, 0, size.second);
    const auto full = draw(device, pass, whole, size.first, 1, size.second);
    std::size_t differing = 0, drawn = 0;
    for (std::size_t i = 0; i < banded.size(); i += 4) {
      if (banded[i] != full[i] || banded[i + 1] != full[i + 1] || banded[i + 2] != full[i + 2] || banded[i + 3] != full[i + 3]) ++differing;
      if (full[i + 3] != 0) ++drawn;
    }
    std::printf("    bands %ux%u: %zu of %zu pixels differ from the whole resample (%zu drawn)\n", size.first, size.second, differing, banded.size() / 4, drawn);
    CHECK(banded.size() == full.size() && differing == 0 && drawn > 0);
  }
}

void run(rhi::Device& device) {
  const std::vector<assets::HudSheet> sheets = {checker(), solid(0, 255, 0), ticks()};
  HudPass pass(device, sheets, 2);

  bandsEqualTheWholeResample(device, pass);

  // Nothing to draw: the target is cleared to transparent black.
  const auto empty = draw(device, pass, Layer2d{});
  CHECK(is(at(empty, 3, 3), 0, 0, 0, 0) && is(at(empty, 300, 200), 0, 0, 0, 0));

  // Two views of one frame in one list (a split frame: the whole picture's HUD at slot 0 and the rear mirror's empty one at slot 1, of another size): each slot keeps its own layer picture, so the
  // second view does not remake the picture the first view's commands, still unsubmitted, read. Before, the shared picture was retired under the list and the device was lost at 1920 x 1080 (playtest 6).
  {
    const auto whole = makeHudTarget(device, 1920, 1080);
    const auto inset = makeHudTarget(device, 720, 144);
    Layer2d hud;
    hud.quads.push_back(flat(40, 40, 80, 80, {1, 0, 0, 1}));
    rhi::CommandList* cl = device.begin();
    CHECK(pass.record(*cl, *whole, hud, 0).ok() && pass.record(*cl, *inset, hud, 1).ok());
    const auto fence = device.submit(cl);
    pass.releaseLayerPictures();   // a scene drop while both slots may still be in flight
    device.wait(fence);
    CHECK(device.removedReason() == 0);
    const auto wholeImage = readTexture(device, *whole);
    const auto insetImage = readTexture(device, *inset);
    CHECK(is(at(wholeImage, 381, 193, 1920), 255, 0, 0, 255, 8) && is(at(insetImage, 360, 72, 720), 0, 0, 0, 0));
    CHECK(draw(device, pass, hud, 1920, 0, 1080) == wholeImage);
  }

  // Both an empty layer and one wholly above the visible rows must clear an earlier picture.
  {
    const auto target = makeHudTarget(device, kWidth, kHeight);
    Layer2d visible;
    visible.quads.push_back(flat(40, 40, 80, 80, {1, 0, 0, 1}));
    Layer2d outside;
    outside.quads.push_back(flat(40, -200, 80, 80, {1, 0, 0, 1}));
    const auto record = [&](const Layer2d& layer) {
      auto* cl = device.begin();
      CHECK(pass.record(*cl, *target, layer, 0).ok());
      device.wait(device.submit(cl));
    };
    for (const Layer2d& blank : {Layer2d{}, outside}) {
      record(visible);
      record(blank);
      const auto image = readTexture(device, *target);
      CHECK(std::all_of(image.begin(), image.end(), [](std::uint8_t channel) { return channel == 0; }));
    }
  }

  // A flat opaque-alpha quad: the layer's (40, 40) to (120, 120) is the target's (28, 30) to (84, 90).
  Layer2d layer;
  layer.quads.push_back(flat(40, 40, 80, 80, {1, 0, 0, 1}));
  const auto one = draw(device, pass, layer);
  CHECK(is(at(one, 50, 60), 255, 0, 0, 255) && is(at(one, 5, 5), 0, 0, 0, 0) && is(at(one, 20, 20), 0, 0, 0, 0));

  // Half-transparent white over it: the target is premultiplied, so the colour already holds its alpha; over the red the result is 50 % white over red.
  layer.quads.push_back(flat(80, 80, 80, 80, {1, 1, 1, 0.5f}));
  const auto two = draw(device, pass, layer);
  CHECK(is(at(two, 98, 105), 128, 128, 128, 128, 3));        // alone: premultiplied half white
  CHECK(is(at(two, 70, 75), 255, 128, 128, 255, 3));        // over the red: red and a half of white, opaque

  // An additive quad adds its colour (by its alpha) and leaves the alpha alone.
  Layer2d glow;
  glow.quads.push_back(flat(40, 40, 80, 80, {0.25f, 0.0f, 0.0f, 1}, Blend2d::Opaque));
  glow.quads.push_back(flat(40, 40, 80, 80, {0.0f, 0.5f, 0.0f, 1}, Blend2d::Additive));
  const auto added = draw(device, pass, glow);
  CHECK(is(added.empty() ? Pixel{} : at(added, 50, 60), 64, 128, 0, 255, 3));

  // A scale quad (version 6) multiplies what is under it by twice its alpha and leaves the alpha channel: over (64, 128, 192, 255), alpha 0.5 changes nothing, 0.25 halves, 1 doubles (the blue 192 clamps at 255).
  Layer2d scaled;
  scaled.quads.push_back(flat(0, 0, 80, 80, {0.25f, 0.5f, 0.75f, 1}, Blend2d::Opaque));
  scaled.quads.push_back(flat(80, 0, 80, 80, {0.25f, 0.5f, 0.75f, 1}, Blend2d::Opaque));
  scaled.quads.push_back(flat(160, 0, 80, 80, {0.25f, 0.5f, 0.75f, 1}, Blend2d::Opaque));
  scaled.quads.push_back(flat(0, 0, 80, 80, {0, 0, 0, 0.5f}, Blend2d::Scale));
  scaled.quads.push_back(flat(80, 0, 80, 80, {0, 0, 0, 0.25f}, Blend2d::Scale));
  scaled.quads.push_back(flat(160, 0, 80, 80, {0, 0, 0, 1.0f}, Blend2d::Scale));
  const auto scales = draw(device, pass, scaled);
  if (!scales.empty()) {
    CHECK(is(at(scales, 20, 20), 64, 128, 191, 255, 3));    // factor 1: as it was
    CHECK(is(at(scales, 70, 20), 32, 64, 96, 255, 3));      // factor 0.5
    CHECK(is(at(scales, 130, 20), 128, 255, 255, 255, 3));  // factor 2, clamped
  }

  // The alpha test (layer version 7): "alpha at most the reference" in the chip's steps; the pixels that fail are discarded (opaque quads, so the result is the colour or nothing).
  Layer2d tested;
  const auto testedQuad = [&](float x, float alpha, std::uint8_t ref) {
    Quad2d q = flat(x, 0, 80, 80, {1, 0, 0, alpha}, Blend2d::Opaque);
    q.alphaTest = AlphaTest2d::LessEqual;
    q.alphaRef = ref;
    tested.quads.push_back(q);
  };
  testedQuad(0, 0.5f, 64);     // alpha 64 against 64: kept
  testedQuad(80, 0.75f, 64);   // 96 against 64: discarded
  testedQuad(160, 0.75f, 96);  // 96 against 96: kept
  testedQuad(240, 1.0f, 127);  // 128 against 127: discarded
  tested.quads.push_back(flat(320, 0, 80, 80, {1, 0, 0, 1}, Blend2d::Opaque));   // no test: drawn
  const auto kept = draw(device, pass, tested);
  if (!kept.empty()) {
    CHECK(is(at(kept, 20, 20), 255, 0, 0, 255));
    CHECK(is(at(kept, 70, 20), 0, 0, 0, 0));
    CHECK(is(at(kept, 130, 20), 255, 0, 0, 255));
    CHECK(is(at(kept, 190, 20), 0, 0, 0, 0));
    CHECK(is(at(kept, 240, 20), 255, 0, 0, 255));
  }

  // The sweep sprite's texels (the point filter, the additive colour, the test "at most 64 of 128"): a tick whose alpha is over the reference is discarded whole, with a clear texel on each side, so no dim
  // sliver is left at its edge (the oracle's 597-wide frames show one because its renderer mixes the texels under an output pixel before the test; the game's own size has none); a tick at or under it is drawn.
  Layer2d sweep;
  Quad2d tickQuad = flat(0, 0, 80, 80, {1, 1, 1, 1}, Blend2d::AddColour);
  tickQuad.texture = TextureId{static_cast<std::uint32_t>(kFirstHudTexture) + 2u};
  tickQuad.filter = Filter2d::Point;
  tickQuad.u1 = 1.0f, tickQuad.v1 = 1.0f;
  tickQuad.alphaTest = AlphaTest2d::LessEqual;
  tickQuad.alphaRef = 64;
  sweep.quads.push_back(tickQuad);   // 20 layer units to a texel (14 pixels at the target's 0.7): pixels 0 to 13 clear, 14 to 27 the tick over the reference, 28 to 41 clear, 42 to 55 the tick under it
  const auto ticksDrawn = draw(device, pass, sweep);
  if (!ticksDrawn.empty()) {
    CHECK(is(at(ticksDrawn, 13, 40), 0, 0, 0, 0) && is(at(ticksDrawn, 14, 40), 0, 0, 0, 0) && is(at(ticksDrawn, 27, 40), 0, 0, 0, 0) && is(at(ticksDrawn, 28, 40), 0, 0, 0, 0));   // none at the edge of the tick that fails
    CHECK(at(ticksDrawn, 55, 40).r == 255 && at(ticksDrawn, 43, 40).r == 255 && at(ticksDrawn, 41, 40).r == 0);                                          // the tick that passes, whole, and its clear neighbour
  }

  // Blend2d::AddColour: the colour is added to what lies under whatever the alpha (an opaque grey 0.25 under a quad of colour (0.5, 0.25, 0, alpha 0.5): 0.25 + 0.5 = 0.75, 0.25 + 0.25, 0.25).
  Layer2d colourAdded;
  colourAdded.quads.push_back(flat(0, 0, 80, 80, {0.25f, 0.25f, 0.25f, 1}, Blend2d::Opaque));
  colourAdded.quads.push_back(flat(0, 0, 80, 80, {0.5f, 0.25f, 0, 0.5f}, Blend2d::AddColour));
  const auto sums = draw(device, pass, colourAdded);
  if (!sums.empty()) CHECK(is(at(sums, 20, 20), 191, 128, 64, 255, 3));

  // A textured quad over the whole layer samples the four texels at its quarters (point filter).
  Layer2d textured;
  Quad2d full = flat(0, 0, 640, 448, {1, 1, 1, 1});
  full.texture = kFirstHudTexture;
  full.filter = Filter2d::Point;
  textured.quads.push_back(full);
  const auto picture = draw(device, pass, textured);
  CHECK(is(at(picture, 50, 40), 255, 0, 0, 255) && is(at(picture, 400, 40), 0, 255, 0, 255) && is(at(picture, 50, 300), 0, 0, 255, 255) && is(at(picture, 400, 300), 255, 255, 255, 255));
  // A colour multiplies the texture.
  textured.quads[0].colour = {0.5f, 1, 1, 1};
  const auto tinted = draw(device, pass, textured);
  CHECK(is(at(tinted, 50, 40), 128, 0, 0, 255, 3) && is(at(tinted, 400, 300), 128, 255, 255, 255, 3));

  // A quad turns about its pivot clockwise on the screen: a bar from (80, 200) to the right, turned a quarter turn about (80, 208), hangs down from there.
  Layer2d turned;
  Quad2d bar = flat(80, 200, 160, 16, {1, 0, 0, 1});
  bar.angle = 1.5707964f;
  bar.pivotX = 80;
  bar.pivotY = 208;
  turned.quads.push_back(bar);
  const auto quarter = draw(device, pass, turned);
  CHECK(is(at(quarter, 56, 216), 255, 0, 0, 255) && is(at(quarter, 100, 200), 0, 0, 0, 0) && is(at(quarter, 56, 100), 0, 0, 0, 0));

  // Opaque ignores the source alpha and writes alpha 1; additive over the cleared target adds the colour by the alpha and keeps the alpha at what it was (0).
  Layer2d modes;
  modes.quads.push_back(flat(0, 0, 80, 80, {0.0f, 0.0f, 1.0f, 0.25f}, Blend2d::Opaque));
  modes.quads.push_back(flat(320, 0, 80, 80, {0.5f, 0.0f, 0.0f, 1.0f}, Blend2d::Additive));
  const auto moded = draw(device, pass, modes);
  CHECK(is(at(moded, 10, 10), 0, 0, 255, 255) && is(at(moded, 250, 10), 128, 0, 0, 0, 3));

  // The layer is shown 4:3 at the target's height and centred in its width: in a target 560 wide (the layer is 448 wide at this height) the layer starts 56 pixels in.
  Layer2d centred;
  centred.quads.push_back(flat(0, 0, 40, 40, {1, 0, 0, 1}));
  const auto wide = draw(device, pass, centred, 560);
  CHECK(is(at(wide, 70, 5, 560), 255, 0, 0, 255) && is(at(wide, 50, 5, 560), 0, 0, 0, 0) && is(at(wide, 90, 5, 560), 0, 0, 0, 0));

  // Two sheets in one run of the same blend: adjacent quads name different pictures (an index that is not the same across a wave).
  Layer2d twoSheets;
  Quad2d left = flat(0, 0, 320, 448, {1, 1, 1, 1});
  left.texture = kFirstHudTexture;
  left.filter = Filter2d::Point;
  left.u1 = 0.5f;   // the left half of the checker: red above, blue below, texel columns 0 only
  Quad2d right = flat(320, 0, 320, 448, {1, 1, 1, 1});
  right.texture = TextureId{static_cast<std::uint32_t>(kFirstHudTexture) + 1u};
  right.filter = Filter2d::Point;
  twoSheets.quads.push_back(left);
  twoSheets.quads.push_back(right);
  const auto sheetsDrawn = draw(device, pass, twoSheets, kWidth, 1);   // the second quad buffer too
  CHECK(is(at(sheetsDrawn, 60, 40), 255, 0, 0, 255) && is(at(sheetsDrawn, 60, 250), 0, 0, 255, 255) && is(at(sheetsDrawn, 330, 40), 0, 255, 0, 255) && is(at(sheetsDrawn, 330, 250), 0, 255, 0, 255));

  // The linear filter blends the four texels at the middle of the layer; a flipped range (u0 greater than u1) mirrors the picture.
  Layer2d filtered;
  Quad2d smooth = flat(0, 0, 640, 448, {1, 1, 1, 1});
  smooth.texture = kFirstHudTexture;
  smooth.filter = Filter2d::Linear;
  filtered.quads.push_back(smooth);
  const auto blurred = draw(device, pass, filtered);
  CHECK(is(at(blurred, 224, 168), 128, 128, 128, 255, 12));
  Layer2d mirrored;
  Quad2d flipped = flat(0, 0, 640, 448, {1, 1, 1, 1});
  flipped.texture = kFirstHudTexture;
  flipped.filter = Filter2d::Point;
  flipped.u0 = 1.0f;
  flipped.u1 = 0.0f;
  mirrored.quads.push_back(flipped);
  const auto mirror = draw(device, pass, mirrored);
  CHECK(is(at(mirror, 50, 40), 0, 255, 0, 255) && is(at(mirror, 400, 40), 255, 0, 0, 255));

  // A triangle: the layer's (40, 40), (200, 40), (40, 200) is the target's (28, 30), (140, 30), (28, 150), a colour at each corner shaded across it, drawn after every quad (a grey quad
  // listed after it does not cover it) and premultiplied like them.
  Layer2d triangle;
  Triangle2d t;
  t.x0 = 40; t.y0 = 40; t.x1 = 200; t.y1 = 40; t.x2 = 40; t.y2 = 200;
  t.colour0 = {1, 0, 0, 1};
  t.colour1 = {0, 1, 0, 1};
  t.colour2 = {0, 0, 1, 1};
  triangle.triangles.push_back(t);
  triangle.quads.push_back(flat(0, 0, 640, 448, {0.25f, 0.25f, 0.25f, 1}));
  const auto shaded = draw(device, pass, triangle);
  const Pixel nearRed = at(shaded, 34, 36), nearGreen = at(shaded, 130, 34), nearBlue = at(shaded, 32, 140);
  CHECK(nearRed.r > 200 && nearRed.g < 60 && nearRed.b < 60 && nearRed.a == 255);   // a corner is its own colour
  CHECK(nearGreen.g > 200 && nearGreen.r < 60 && nearGreen.b < 60);
  CHECK(nearBlue.b > 200 && nearBlue.r < 60 && nearBlue.g < 60);
  CHECK(is(at(shaded, 130, 140), 64, 64, 64, 255, 3));   // outside it the quad shows
  // Half-transparent white over the grey quad, then an opaque one replaces: the blend of a triangle is its own.
  Layer2d blends;
  Triangle2d ghost = t;
  ghost.colour0 = ghost.colour1 = ghost.colour2 = {1, 1, 1, 0.5f};
  Triangle2d solid = t;
  solid.x0 += 300; solid.x1 += 300; solid.x2 += 300;
  solid.colour0 = solid.colour1 = solid.colour2 = {0, 0, 1, 0.25f};
  solid.blend = Blend2d::Opaque;
  blends.triangles.push_back(ghost);
  blends.triangles.push_back(solid);
  blends.quads.push_back(flat(0, 0, 640, 448, {0.25f, 0.25f, 0.25f, 1}));
  const auto mixed = draw(device, pass, blends);
  CHECK(is(at(mixed, 40, 50), 160, 160, 160, 255, 4));      // 50 % white over a quarter grey
  CHECK(is(at(mixed, 250, 50), 0, 0, 255, 255, 3));         // opaque ignores the alpha

  // Layer2d version 4: a textured triangle between two quads (quadsBefore 1). The grey quad A is under it, the yellow quad B (the layer's (120, 40) to (200, 120), the target's (84, 30) to
  // (140, 90)) over it. The triangle samples the checker (point) at corner coordinates (0, 0), (1, 0), (0, 1): in the target u = (x - 28) / 112 and v = (y - 30) / 120, so near corner 0 it is red,
  // near corner 2 blue. A second one, 300 units to the right, is tinted half red by its corner colours: the sampled texel times the colour.
  Layer2d between;
  between.quads.push_back(flat(0, 0, 640, 448, {0.25f, 0.25f, 0.25f, 1}));
  between.quads.push_back(flat(120, 40, 80, 80, {1, 1, 0, 1}));
  Triangle2d sampled = t;
  sampled.colour0 = sampled.colour1 = sampled.colour2 = {1, 1, 1, 1};
  sampled.texture = kFirstHudTexture;
  sampled.filter = Filter2d::Point;
  sampled.u0 = 0; sampled.v0 = 0; sampled.u1 = 1; sampled.v1 = 0; sampled.u2 = 0; sampled.v2 = 1;
  sampled.quadsBefore = 1;
  Triangle2d halfRed = sampled;
  halfRed.x0 += 300; halfRed.x1 += 300; halfRed.x2 += 300;
  halfRed.colour0 = halfRed.colour1 = halfRed.colour2 = {0.5f, 1, 1, 1};
  between.triangles.push_back(sampled);
  between.triangles.push_back(halfRed);
  const auto interleaved = draw(device, pass, between);
  CHECK(is(at(interleaved, 34, 36), 255, 0, 0, 255));          // the triangle over A: the checker's red texel, not A's grey
  CHECK(is(at(interleaved, 32, 140), 0, 0, 255, 255));         // corner 2: the blue texel (v past one half)
  CHECK(is(at(interleaved, 120, 40), 255, 255, 0, 255));       // B over the triangle (u + v = 0.9: inside it)
  CHECK(is(at(interleaved, 130, 140), 64, 64, 64, 255, 3));    // outside the triangle, A
  CHECK(is(at(interleaved, 244, 36), 128, 0, 0, 255, 3));      // the tinted one: red times one half
  // The same triangles of the default place draw over B, as every triangle did before version 4.
  Layer2d after = between;
  for (Triangle2d& each : after.triangles) each.quadsBefore = kAfterAllQuads;
  const auto overAll = draw(device, pass, after);
  const Pixel overB = at(overAll, 120, 40);
  CHECK(overB.g > 200 && overB.r < 60 && overB.b < 60 && overB.a == 255);   // the checker's green texel (u past one half, v under it), over B's yellow
  // Under every quad (quadsBefore 0): A covers it.
  Layer2d under = between;
  for (Triangle2d& each : under.triangles) each.quadsBefore = 0;
  const auto covered = draw(device, pass, under);
  CHECK(is(at(covered, 34, 36), 64, 64, 64, 255, 3));

  // A layer built for a 16:9 output (width 480 * 16 / 9) fills the whole target: a quad 100 units from each side is 100 / 853.3 of the width in from it (a left and a right margin, hud.md 9.12);
  // the same quads on a 640 layer would sit in the 4:3 middle. The target is 597 x 336, 16:9.
  Layer2d widescreen;
  widescreen.width = kLayer2dShownRows * 16.0f / 9.0f;
  widescreen.quads.push_back(flat(0, 0, 100, 448, {1, 0, 0, 1}));
  widescreen.quads.push_back(flat(widescreen.width - 100.0f, 0, 100, 448, {0, 0, 1, 1}));
  const auto sixteenNine = draw(device, pass, widescreen, 597);
  const auto atW = [&](std::uint32_t x, std::uint32_t y) { return at(sixteenNine, x, y, 597); };
  CHECK(is(atW(2, 100), 255, 0, 0, 255, 3) && is(atW(66, 100), 255, 0, 0, 255, 3) && is(atW(74, 100), 0, 0, 0, 0, 3));   // 100 units are 70 pixels of 597
  CHECK(is(atW(594, 100), 0, 0, 255, 255, 3) && is(atW(530, 100), 0, 0, 255, 255, 3) && is(atW(522, 100), 0, 0, 0, 0, 3));
  Layer2d tooNarrow;
  tooNarrow.width = 600.0f;
  rhi::CommandList* narrow = device.begin();
  const auto narrowTarget = makeHudTarget(device, kWidth, kHeight);
  CHECK(!pass.record(*narrow, *narrowTarget, tooNarrow, 0).ok());   // narrower than the original's screen: refused
  device.wait(device.submit(narrow));

  // No seam at any output size (see seamsAt).
  for (const auto& size : {std::pair<std::uint32_t, std::uint32_t>{597, 448}, {640, 448}, {1280, 960}, {1920, 1080}, {2560, 1080}, {3440, 1440}, {3840, 2160}}) seamsAt(device, pass, size.first, size.second);
  edgeColumnsAreCovered(device, pass);
  // An output narrower than 4:3 (D202, K10 B6): the 640 layer is kept whole and letterboxed, not cropped. A quad over the layer's whole width and a quarter of its height is red across the output's whole width, in
  // the rows of the shown 4:3 picture only, and the bars above and below stay transparent.
  for (const auto& size : {std::pair<std::uint32_t, std::uint32_t>{720, 1280}, {600, 900}, {900, 900}}) {
    const std::uint32_t width = size.first, height = size.second;
    Layer2d layer;   // 640 wide
    layer.quads.push_back(flat(0.0f, 0.0f, 640.0f, 448.0f, {1, 0, 0, 1}));
    const auto image = draw(device, pass, layer, width, 0, height);
    const float shown = hudShownHeight(static_cast<float>(width), static_cast<float>(height), 640.0f);
    const std::uint32_t top = static_cast<std::uint32_t>(std::lround((static_cast<float>(height) - shown) * 0.5f)), bottom = height - top - 1;
    CHECK(top > 0 && shown < static_cast<float>(height));
    CHECK(is(at(image, 0, top + 2, width), 255, 0, 0, 255) && is(at(image, width - 1, top + 2, width), 255, 0, 0, 255));         // the layer's own edges reach the output's sides: not cropped
    CHECK(is(at(image, 0, bottom - 2, width), 255, 0, 0, 255) && is(at(image, width / 2, bottom - 2, width), 255, 0, 0, 255));
    CHECK(is(at(image, width / 2, top - 2, width), 0, 0, 0, 0) && is(at(image, 0, 1, width), 0, 0, 0, 0) && is(at(image, width / 2, bottom + 3, width), 0, 0, 0, 0) && is(at(image, width - 1, height - 2, width), 0, 0, 0, 0));   // bars
    std::printf("    letterbox %ux%u: the layer in rows %u to %u\n", width, height, top, bottom);
  }

  // What the pass cannot take is refused (every quad is checked before any is written).
  const auto target = makeHudTarget(device, kWidth, kHeight);
  rhi::CommandList* cl = device.begin();
  Layer2d tooMany;
  tooMany.quads.assign(kMaxQuads2d + 1, flat(0, 0, 1, 1, {1, 1, 1, 1}));
  CHECK(!pass.record(*cl, *target, tooMany, 0).ok());
  Layer2d tooManyTriangles;
  tooManyTriangles.triangles.resize(kMaxTriangles2d + 1);
  CHECK(!pass.record(*cl, *target, tooManyTriangles, 0).ok());
  Layer2d unknown;
  Quad2d missing = flat(0, 0, 1, 1, {1, 1, 1, 1});
  missing.texture = TextureId{static_cast<std::uint32_t>(kFirstHudTexture) + 7u};   // the pass holds one sheet
  unknown.quads.push_back(missing);
  CHECK(!pass.record(*cl, *target, unknown, 0).ok());
  Layer2d unknownTriangle;   // a triangle's texture is checked as a quad's
  unknownTriangle.triangles.resize(1);
  unknownTriangle.triangles[0].texture = missing.texture;
  CHECK(!pass.record(*cl, *target, unknownTriangle, 0).ok());
  Layer2d backwards;         // triangles out of order among the quads (trianglesInOrder)
  backwards.quads.assign(2, flat(0, 0, 1, 1, {1, 1, 1, 1}));
  backwards.triangles.resize(2);
  backwards.triangles[0].quadsBefore = 2;
  backwards.triangles[1].quadsBefore = 1;
  CHECK(!pass.record(*cl, *target, backwards, 0).ok());
  backwards.triangles[1].quadsBefore = 3;   // past the quad count
  CHECK(!pass.record(*cl, *target, backwards, 0).ok());
  device.wait(device.submit(cl));
  Layer2d goodThenBad;
  goodThenBad.quads.push_back(flat(40, 40, 80, 80, {1, 0, 0, 1}));
  goodThenBad.quads.push_back(missing);
  rhi::CommandList* again = device.begin();
  CHECK(!pass.record(*again, *target, goodThenBad, 0).ok());
  device.wait(device.submit(again));

  // K8 H2: a sheet written over (the menus' mode band): the same descriptor shows the new texels, and a picture of another size is refused.
  const std::vector<assets::HudSheet> bandSheets = {::solid(0, 255, 0)};
  auto bandShared = std::make_shared<HudSheets>(device, bandSheets);
  HudPass replaced(device, bandShared, 1);
  Layer2d bandLayer;
  Quad2d bandQuad = flat(0, 0, 640, 448, {1, 1, 1, 1});
  bandQuad.texture = kFirstHudTexture;
  bandQuad.filter = Filter2d::Point;
  bandLayer.quads.push_back(bandQuad);
  CHECK(is(at(draw(device, replaced, bandLayer), 300, 200), 0, 255, 0, 255));
  bandShared->replace(0, ::solid(0, 0, 255));
  CHECK(is(at(draw(device, replaced, bandLayer), 300, 200), 0, 0, 255, 255));
  bool refused = false;
  try {
    bandShared->replace(0, checker());   // 2 x 2 over 1 x 1
  } catch (const rhi::Error&) {
    refused = true;
  }
  CHECK(refused);
  refused = false;
  try {
    bandShared->replace(5, ::solid(1, 2, 3));   // no such sheet
  } catch (const rhi::Error&) {
    refused = true;
  }
  CHECK(refused);

  // Playtest 2 A: another set of sheets, of another count, put in place (the player's next race, its course's map: `FrameRecorder::useHudSheets`): the pass draws with the new set from the next record, a layer
  // naming a sheet only the new set has is taken, and the old set goes to the retire queue while a frame may still read it.
  Layer2d second;
  Quad2d secondQuad = bandQuad;
  secondQuad.texture = TextureId{static_cast<std::uint32_t>(kFirstHudTexture) + 1u};
  second.quads.push_back(secondQuad);
  const auto refusedTarget = makeHudTarget(device, kWidth, kHeight);
  rhi::CommandList* before = device.begin();
  CHECK(!replaced.record(*before, *refusedTarget, second, 0).ok());   // one sheet: no sheet 1
  device.wait(device.submit(before));
  const std::vector<assets::HudSheet> nextSheets = {::solid(255, 255, 0), ::solid(255, 0, 0)};
  auto next = std::make_shared<const HudSheets>(device, nextSheets);
  bandShared->retire(device.mark());
  replaced.useSheets(next);
  bandShared.reset();
  CHECK(is(at(draw(device, replaced, second), 300, 200), 255, 0, 0, 255));
  CHECK(is(at(draw(device, replaced, bandLayer), 300, 200), 255, 255, 0, 255));
}

int runOn(std::size_t adapter) {
  rhi::DeviceOptions options;
  options.adapter = std::to_string(adapter);
  options.debug = true;
  std::unique_ptr<rhi::Device> device;
  try {
    device = rhi::Device::create(rhi::builtBackend(), options);
  } catch (const rhi::Error& e) {
    const bool unsupported = e.code == rhi::kUnsupportedAdapter;
    std::printf("  %s: %s\n", unsupported ? "SKIP" : "ERROR", e.what());
    return unsupported ? 77 : 1;
  }
  std::printf("  %s\n", device->adapterName().c_str());
  const int before = g_failures;
  try {
    run(*device);
    device->flush();
  } catch (const rhi::Error& e) {
    std::printf("    ERROR: %s%s\n", e.what(), e.deviceLost ? " (the device was lost)" : "");
    return 1;
  }
  return g_failures == before ? 0 : 1;
}

}  // namespace

int main() {
  const std::vector<std::string> adapters = rhi::Device::adapters();
  if (adapters.empty()) {
    std::printf("no hardware adapter\n");
    return 77;
  }
  int worst = 77;
  bool anyRan = false;
  for (std::size_t i = 0; i < adapters.size(); ++i) {
    std::printf("adapter %zu:\n", i);
    const int code = runOn(i);
    if (code == 1) worst = 1;
    if (code == 0) {
      anyRan = true;
      if (worst == 77) worst = 0;
    }
  }
  std::printf(anyRan && worst == 0 ? "hud_pass_gpu: ok\n" : "hud_pass_gpu: not ok or skipped\n");
  return worst;
}
