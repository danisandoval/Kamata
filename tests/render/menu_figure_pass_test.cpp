// The main menu's figure pass (src/render/menu_trail/menu_figure_pass.h) on the GPU, on every hardware adapter, with the D3D12 debug layer on: the posed figure's triangles are drawn into a coverage picture, shown
// through the HUD pass's bound picture and read back. Checked: triangles that overlap composite once (the quad's alpha is applied once where they overlap, as where one covers: the game's first write wins);
// the coverage lands where the same rectangle drawn by a quad lands, at scales 1 and 2 and on layers 640 and 853 wide (the picture is 1:1 with the layer); `bind` shows the drawn picture again and refuses a
// scale or width it was not drawn for; the menu recorder draws a figure with a trail record that is not drawn (the main menu's case: every call passes its trail) on a new tick and between ticks, and refuses a
// figure over the capacity. Exit codes: 0 passed, 1 a check failed or the device was lost, 77 nothing could run.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "assets/hud/hud_art.h"
#include "render/execute/readback.h"
#include "render/frame/menu_recorder.h"
#include "render/frontend/course_card_trail.h"
#include "render/frontend/menu_figure_draw.h"
#include "render/hud_pass/hud_pass.h"
#include "render/hud_pass/scale/hud_scale.h"
#include "render/menu_trail/menu_figure_pass.h"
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

struct Rig {
  std::uint32_t width, height;   // the output (the HUD target's size)
  float layerWidth;              // the layer's width on the game's scale
};

// A layer that shows the figure's picture at `colour` over the whole layer (Alpha blend).
Layer2d showing(const Rig& rig, Rgba colour) {
  Layer2d layer;
  layer.width = rig.layerWidth;
  Quad2d q;
  q.width = rig.layerWidth;
  q.height = kLayer2dHeight;
  q.texture = kBoundPicture0;
  q.colour = colour;
  q.blend = Blend2d::Alpha;
  q.filter = Filter2d::Point;
  layer.quads.push_back(q);
  return layer;
}

// A layer that draws the rectangle [x0, x1] x [y0, y1] of the layer's space as an opaque white quad: what the figure's two triangles of the same rectangle must cover.
Layer2d rectangle(const Rig& rig, float x0, float y0, float x1, float y1) {
  Layer2d layer;
  layer.width = rig.layerWidth;
  Quad2d q;
  q.x = x0, q.y = y0, q.width = x1 - x0, q.height = y1 - y0;
  q.blend = Blend2d::Opaque;
  layer.quads.push_back(q);
  return layer;
}

// The two triangles of a rectangle.
void addRectangle(MenuFigureDraw& figure, float x0, float y0, float x1, float y1) {
  figure.triangles.push_back({x0, y0, x1, y0, x0, y1});
  figure.triangles.push_back({x1, y0, x1, y1, x0, y1});
}

struct Box {
  int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
};
// The pixels with any colour.
Box covered(const std::vector<std::uint8_t>& image, std::uint32_t width, std::uint32_t height) {
  Box b;
  for (std::uint32_t y = 0; y < height; ++y) {
    for (std::uint32_t x = 0; x < width; ++x) {
      const std::size_t i = (std::size_t{y} * width + x) * 4;
      if (image[i] == 0 && image[i + 1] == 0 && image[i + 2] == 0 && image[i + 3] == 0) continue;
      b.x0 = std::min(b.x0, static_cast<int>(x)), b.x1 = std::max(b.x1, static_cast<int>(x));
      b.y0 = std::min(b.y0, static_cast<int>(y)), b.y1 = std::max(b.y1, static_cast<int>(y));
    }
  }
  return b;
}

void coverageIsOneToOne(rhi::Device& device, const Rig& rig) {
  std::printf("    coverage at %ux%u on a layer %.0f wide\n", rig.width, rig.height, rig.layerWidth);
  MenuFigurePass pass(device, 1);
  HudPass hud(device, std::vector<assets::HudSheet>{}, 1);
  const auto target = makeHudTarget(device, rig.width, rig.height);
  const std::uint32_t scale = hudLayerScale(rig.height);
  const float offset = (rig.layerWidth - 640.0f) / 2.0f;
  MenuFigureDraw figure;
  figure.width = rig.layerWidth;
  figure.offsetX = offset;
  addRectangle(figure, 100.0f, 60.0f, 300.0f, 260.0f);
  rhi::CommandList* cl = device.begin();
  const auto picture = pass.draw(*cl, figure, scale, 0);
  CHECK(picture.ok());
  if (!picture.ok()) {
    device.wait(device.submit(cl));
    return;
  }
  const std::array<std::uint32_t, 1> bound{picture.value};
  CHECK(hud.record(*cl, *target, showing(rig, {1, 1, 1, 1}), 0, bound).ok());
  device.wait(device.submit(cl));
  const Box got = covered(readTexture(device, *target), rig.width, rig.height);
  // The same rectangle as a quad of the layer (the figure's offset added).
  cl = device.begin();
  CHECK(hud.record(*cl, *target, rectangle(rig, 100.0f + offset, 60.0f, 300.0f + offset, 260.0f), 0).ok());
  device.wait(device.submit(cl));
  const Box want = covered(readTexture(device, *target), rig.width, rig.height);
  CHECK(want.x1 > want.x0 && want.y1 > want.y0);
  CHECK(std::abs(got.x0 - want.x0) <= 2 && std::abs(got.x1 - want.x1) <= 2 && std::abs(got.y0 - want.y0) <= 2 && std::abs(got.y1 - want.y1) <= 2);
}

void run(rhi::Device& device) {
  std::printf("    triangles that overlap composite once\n");
  {
    const Rig rig{640, 448, 640.0f};
    MenuFigurePass pass(device, 1);
    HudPass hud(device, std::vector<assets::HudSheet>{}, 1);
    const auto target = makeHudTarget(device, rig.width, rig.height);
    MenuFigureDraw figure;
    addRectangle(figure, 100.0f, 100.0f, 300.0f, 300.0f);
    figure.triangles.push_back({150.0f, 150.0f, 250.0f, 150.0f, 200.0f, 250.0f});   // over the middle of the square
    figure.triangles.push_back({100.0f, 100.0f, 300.0f, 100.0f, 100.0f, 300.0f});   // the square's own lower triangle again
    rhi::CommandList* cl = device.begin();
    const auto picture = pass.draw(*cl, figure, hudLayerScale(rig.height), 0);
    CHECK(picture.ok());
    if (picture.ok()) {
      const std::array<std::uint32_t, 1> bound{picture.value};
      CHECK(hud.record(*cl, *target, showing(rig, {1, 0, 0, 0.5f}), 0, bound).ok());
    }
    device.wait(device.submit(cl));
    const auto image = readTexture(device, *target);
    const float shownWidth = static_cast<float>(rig.height) * 4.0f / 3.0f;
    const auto at = [&](float x, float y) {   // the target's pixel showing the layer's point
      const auto px = static_cast<std::uint32_t>((static_cast<float>(rig.width) - shownWidth) / 2.0f + x * shownWidth / 640.0f);
      const std::size_t i = (std::size_t{static_cast<std::uint32_t>(y)} * rig.width + px) * 4;
      return std::array<int, 4>{image[i], image[i + 1], image[i + 2], image[i + 3]};
    };
    const auto single = at(120.0f, 280.0f), twice = at(200.0f, 180.0f), outside = at(50.0f, 50.0f);   // one triangle, three triangles, none
    CHECK(single[0] >= 126 && single[0] <= 130 && single[3] >= 126 && single[3] <= 130);   // half red, premultiplied
    CHECK(twice == single);   // the same, not darker
    CHECK(outside[0] == 0 && outside[3] == 0);
  }

  coverageIsOneToOne(device, {640, 448, 640.0f});
  coverageIsOneToOne(device, {1280, 896, 640.0f});
  coverageIsOneToOne(device, {1920, 1080, 853.0f});

  std::printf("    bind shows the drawn picture again\n");
  {
    MenuFigurePass pass(device, 1);
    rhi::CommandList* cl = device.begin();
    CHECK(!pass.bind(*cl, 1, 640.0f).has_value());   // nothing drawn
    MenuFigureDraw figure;
    addRectangle(figure, 10.0f, 10.0f, 50.0f, 50.0f);
    const auto picture = pass.draw(*cl, figure, 1, 0);
    CHECK(picture.ok());
    const auto again = pass.bind(*cl, 1, 640.0f);
    CHECK(again.has_value() && picture.ok() && *again == picture.value);
    CHECK(!pass.bind(*cl, 2, 640.0f).has_value() && !pass.bind(*cl, 1, 853.0f).has_value());   // not drawn for that scale or width
    device.wait(device.submit(cl));
    cl = device.begin();
    MenuFigureDraw big;
    big.triangles.assign(kMaxMenuFigureTriangles + 1, {0, 0, 1, 0, 0, 1});
    CHECK(!pass.draw(*cl, big, 1, 0).ok());   // over the capacity: refused
    CHECK(!pass.draw(*cl, figure, 0, 0).ok());   // a zero scale: refused
    device.wait(device.submit(cl));
  }

  std::printf("    the menu recorder draws a figure with a trail record that is not drawn\n");
  {
    const assets::HudSheet red{1, 1, {255, 0, 0, 255}}, green{1, 1, {0, 255, 0, 255}};
    MenuRecorder recorder(device, std::vector<assets::HudSheet>{red}, 2);
    rhi::TextureDesc desc;
    desc.fmt = rhi::Format::RGBA8Unorm, desc.w = 640, desc.h = 480, desc.usage = rhi::UseRenderTarget | rhi::UseCopySrc, desc.name = "menu figure recorder output";
    const auto output = device.createTexture(desc);
    const Rig rig{640, 480, 640.0f};
    auto still = rectangle(rig, 10, 10, 50, 50);
    const auto drawStill = [&]() {
      CHECK(recorder.draw(still, true, *output, rhi::UseCopySrc).ok());
      return readTexture(device, *output);
    };
    const auto original = drawStill();
    CHECK(drawStill() == original);
    still.quads.front().x += 50.0f;
    CHECK(drawStill() != original);
    still.quads.front().x -= 50.0f;
    CHECK(drawStill() == original);
    // A layer the target holds is not drawn again, until a sheet it may read is replaced.
    still.quads.front().texture = kFirstHudTexture;
    still.quads.front().colour = {1, 1, 1, 1};
    const auto sheetRed = drawStill();
    std::uint64_t reused = recorder.reusedLayers();
    CHECK(drawStill() == sheetRed && recorder.reusedLayers() == reused + 1);
    recorder.replaceSheet(0, green);
    CHECK(drawStill() != sheetRed && recorder.reusedLayers() == reused + 1);
    // `prepare` and `compose` share the copy, and another output size starts again.
    reused = recorder.reusedLayers();
    CHECK(recorder.prepare(still, CourseCardTrail{}, MenuFigureDraw{}, true, 640, 480).ok() && recorder.compose(true, *output, rhi::UseCopySrc).ok());
    CHECK(recorder.reusedLayers() == reused + 1);
    CHECK(recorder.prepare(still, CourseCardTrail{}, MenuFigureDraw{}, true, 1280, 960).ok() && recorder.reusedLayers() == reused + 1);
    still = rectangle(rig, 10, 10, 50, 50);
    CHECK(drawStill() == original);
    const Layer2d layer = showing(rig, {0, 0.5f, 0.35f, 0.5625f});
    const CourseCardTrail trail;   // nothing drawn: the main menu's record
    MenuFigureDraw figure;
    addRectangle(figure, 100.0f, 100.0f, 300.0f, 300.0f);
    CHECK(recorder.draw(layer, trail, figure, true, true, *output, rhi::UseCopySrc).ok());    // a new tick draws the picture
    CHECK(recorder.draw(layer, trail, figure, false, true, *output, rhi::UseCopySrc).ok());   // a draw between ticks binds it again
    CHECK(drawStill() == original);
    MenuFigureDraw big;
    big.triangles.assign(kMaxMenuFigureTriangles + 1, {0, 0, 1, 0, 0, 1});
    CHECK(!recorder.draw(layer, trail, big, true, true, *output, rhi::UseCopySrc).ok());      // over the capacity: refused
    CourseCardTrail drawn;
    drawn.drawn = true;
    CHECK(!recorder.draw(layer, drawn, figure, true, true, *output, rhi::UseCopySrc).ok());   // a drawn trail and a figure: refused
    device.flush();
  }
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
  std::printf(anyRan && worst == 0 ? "menu_figure_pass_gpu: ok\n" : "menu_figure_pass_gpu: not ok or skipped\n");
  return worst;
}
