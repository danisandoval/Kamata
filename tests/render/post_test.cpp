// The post passes on the GPU (src/render/post), on every hardware adapter, with the D3D12 debug layer on (a layer error throws and fails the run): the
// temporal resolve fed hand-made scene targets and checked against what its arithmetic says, and the composition of the HUD over the resolved picture. Nothing
// here takes the display (offscreen targets, read back). Exit codes: 0 every adapter that could run passed, 1 a check failed or the device was lost, 77
// nothing could run, as the executor's test.
#include <algorithm>
#include <chrono>
#include <thread>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/hash.h"
#include "render/execute/readback.h"
#include "render/frontend/projection.h"
#include "render/post/anti_aliasing.h"
#include "render/post/camera_range.h"
#include "render/post/compose_pass.h"
#include "render/post/dof_grid.h"
#include "render/post/dof_pass.h"
#include "render/post/fade_pass.h"
#include "render/post/hud_target.h"
#include "render/post/menu_over_pass.h"
#include "render/targets/scene_targets.h"
#include "render/post/taa_pass.h"
#include "rhi/error.h"

#include "g_depth_ramp_ps.h"
#include "g_depth_ramp_vs.h"

using namespace kamata::render;
namespace rhi = kamata::rhi;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      std::printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
      ++g_failures;                                                    \
    }                                                                  \
  } while (0)

constexpr std::uint32_t kSize = 32;

// A float as the half the RGBA16F and RG16F targets hold (round to nearest; the values here are small and ordinary).
std::uint16_t floatToHalf(float value) {
  std::uint32_t bits;
  std::memcpy(&bits, &value, 4);
  const std::uint32_t sign = (bits >> 16) & 0x8000u;
  const int exponent = static_cast<int>((bits >> 23) & 0xFFu) - 127 + 15;
  if (value == 0.0f) return static_cast<std::uint16_t>(sign);
  if (exponent <= 0 || exponent >= 31) return static_cast<std::uint16_t>(sign);  // out of what a test here uses
  const std::uint32_t mantissa = bits & 0x7FFFFFu;
  std::uint32_t half = (static_cast<std::uint32_t>(exponent) << 10) | (mantissa >> 13);
  if ((mantissa & 0x1000u) != 0) ++half;  // round up
  return static_cast<std::uint16_t>(sign | half);
}

// Writes `rows` texel rows of `rowBytes` bytes (made by `fill(x, y, texel)`) into a texture and waits.
void upload(rhi::Device& device, rhi::Texture& texture, std::uint32_t texelBytes, const std::function<void(std::uint32_t, std::uint32_t, std::uint8_t*)>& fill) {
  const rhi::SubresourceLayout layout = device.copyLayout(texture.desc().fmt, texture.width(), texture.height(), 0);
  rhi::BufferDesc desc;
  desc.bytes = layout.offset + layout.bytes;
  desc.mem = rhi::Memory::Upload;
  const auto staging = device.createBuffer(desc);
  for (std::uint32_t y = 0; y < texture.height(); ++y)
    for (std::uint32_t x = 0; x < texture.width(); ++x) fill(x, y, staging->mapped() + layout.offset + std::size_t{layout.rowPitch} * y + std::size_t{x} * texelBytes);
  rhi::CommandList* cl = device.begin();
  cl->use(&texture, rhi::UseCopyDst);
  cl->copyBufferToTexture(&texture, 0, staging.get(), layout);
  device.wait(device.submit(cl));
}

std::shared_ptr<rhi::Texture> makeTexture(rhi::Device& device, rhi::Format format, std::uint32_t usage, const char* name) {
  rhi::TextureDesc d;
  d.fmt = format;
  d.w = d.h = kSize;
  d.usage = usage;
  d.name = name;
  return device.createTexture(d);
}

using Pixel = std::function<float(std::uint32_t, std::uint32_t)>;

// The scene targets as the executor makes them (`makeSceneTargets`), filled by hand: a grey or red colour, a motion vector, the reactive mask and a depth.
struct Scene {
  SceneTargets targets;
  explicit Scene(rhi::Device& device) : targets(makeSceneTargets(device, kSize, kSize)) {
    rhi::CommandList* cl = device.begin();
    cl->use(targets.depth.get(), rhi::UseDepthStencil);
    cl->clearDepthStencil(targets.depth.get(), 0.5f, 0);
    device.wait(device.submit(cl));
    setMotion(device, [](std::uint32_t) { return 0.0f; });
    setReactive(device, [](std::uint32_t) { return std::uint8_t{0}; });
  }
  void setColour(rhi::Device& device, const Pixel& value, bool grey) {
    upload(device, *targets.colour, 8, [&](std::uint32_t x, std::uint32_t y, std::uint8_t* texel) {
      const std::uint16_t v = floatToHalf(value(x, y)), one = floatToHalf(1.0f), zero = 0;
      const std::uint16_t rgba[4] = {v, grey ? v : zero, grey ? v : zero, one};
      std::memcpy(texel, rgba, 8);
    });
  }
  // The horizontal vector of column x, in pixels (the shader reads texture units).
  void setMotion(rhi::Device& device, const std::function<float(std::uint32_t)>& pixelsAt) {
    upload(device, *targets.motion, 4, [&](std::uint32_t x, std::uint32_t, std::uint8_t* texel) {
      const std::uint16_t v[2] = {floatToHalf(pixelsAt(x) / static_cast<float>(kSize)), 0};
      std::memcpy(texel, v, 4);
    });
  }
  void setReactive(rhi::Device& device, const std::function<std::uint8_t(std::uint32_t)>& valueAt) {
    upload(device, *targets.reactive, 1, [&](std::uint32_t x, std::uint32_t, std::uint8_t* texel) { *texel = valueAt(x); });
  }
};

// The frame's constants: no jitter unless the caller says (in pixels, as the jitter the frontend would make: clip units, y up).
FrameConstants frameOf(std::uint32_t index, bool historyValid, float jitterXPixels = 0.0f, float jitterYPixels = 0.0f) {
  FrameConstants frame;
  frame.renderWidth = frame.renderHeight = kSize;
  frame.frameIndex = index;
  frame.historyValid = historyValid ? 1u : 0u;
  frame.jitter.x = jitterXPixels * 2.0f / static_cast<float>(kSize);
  frame.jitter.y = jitterYPixels * 2.0f / static_cast<float>(kSize);
  return frame;
}

// The red channel of the texture the resolve wrote, as floats, row by row.
std::vector<float> resolvedRed(rhi::Device& device, AntiAliasingPass& pass, const TaaPlan& plan) {
  const std::vector<std::uint8_t> raw = readTexture(device, *pass.resolved(plan));
  std::vector<float> red(std::size_t{kSize} * kSize);
  for (std::size_t i = 0; i < red.size(); ++i) {
    std::uint16_t half;
    std::memcpy(&half, raw.data() + 8 * i, 2);
    red[i] = halfToFloat(half);
  }
  return red;
}

// One resolve of a frame: planned from `history`, recorded, submitted and waited on. The plan is returned; its `next` is the caller's history afterwards.
TaaPlan resolve(rhi::Device& device, AntiAliasingPass& pass, const FrameConstants& frame, const TaaHistory& history, const TaaSettings& settings = {}) {
  const TaaPlan plan = planTaa(frame, history, settings);
  rhi::CommandList* cl = device.begin();
  TemporalFrame temporal;
  temporal.plan = plan;
  CHECK(pass.record(*cl, temporal).ok());
  device.wait(device.submit(cl));
  return plan;
}

bool nearly(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

float gradient(std::uint32_t x, std::uint32_t) { return static_cast<float>(x) / 31.0f; }

// Frames of a still gradient: the first is the picture as drawn, exactly; the following keep it (inside the picture, away from the edges where the filter's
// border differs); and the whole run is the same twice.
std::uint64_t checkStillGradient(rhi::Device& device) {
  Scene scene(device);
  TaaPass pass(device, scene.targets);
  scene.setColour(device, gradient, false);

  TaaPlan plan = resolve(device, pass, frameOf(0, true), {});
  CHECK(plan.constants.historyValid == 0);
  std::vector<float> red = resolvedRed(device, pass, plan);
  bool exact = true;
  for (std::uint32_t y = 0; y < kSize; ++y)
    for (std::uint32_t x = 0; x < kSize; ++x) exact = exact && red[std::size_t{y} * kSize + x] == halfToFloat(floatToHalf(gradient(x, y)));
  CHECK(exact);  // the first frame is the samples as drawn

  std::uint64_t hash = kamata::core::kFnvOffset;
  for (std::uint32_t i = 1; i <= 4; ++i) {
    plan = resolve(device, pass, frameOf(i, true), plan.next);
    CHECK(plan.constants.historyValid == 1);
    red = resolvedRed(device, pass, plan);
    bool kept = true;
    for (std::uint32_t y = 2; y < kSize - 2; ++y)
      for (std::uint32_t x = 2; x < kSize - 2; ++x) kept = kept && nearly(red[std::size_t{y} * kSize + x], gradient(x, y), 0.004f);
    CHECK(kept);
    hash = kamata::core::fnv1a64(red.data(), red.size() * sizeof(float), hash);
  }
  return hash;
}

// The anti-aliasing seam (K9 AA0): the pass the factory makes for Taa, driven only through `AntiAliasingPass`, resolves the same pictures as a `TaaPass` made directly, over a
// cut and then two frames that blend a valid history (the jitter moves, so the blend is not the identity).
void checkAntiAliasingSeam(rhi::Device& device) {
  Scene scene(device);
  TaaPass direct(device, scene.targets);
  std::unique_ptr<AntiAliasingPass> made = makeAntiAliasing(device, scene.targets, AntiAliasing::Taa, nullptr);
  CHECK(made != nullptr);
  CHECK(made->pictures()[0] != nullptr && made->pictures()[1] != nullptr);
  scene.setColour(device, gradient, false);
  TaaPlan directPlan, madePlan;
  for (std::uint32_t i = 0; i < 3; ++i) {
    const FrameConstants frame = frameOf(i, true, 0.25f * static_cast<float>(i), -0.25f * static_cast<float>(i));
    directPlan = resolve(device, direct, frame, directPlan.next);
    madePlan = resolve(device, *made, frame, madePlan.next);
    CHECK(madePlan.constants.historyValid == (i == 0 ? 0u : 1u));   // blending ran through the interface from the second frame on
    CHECK(resolvedRed(device, *made, madePlan) == resolvedRed(device, direct, directPlan));
  }
}

// The history follows each pixel's own vector, also where the depth is flat (a tie between neighbours): the left half scrolled by two pixels (what was at x + 2
// last frame is at x now, the vector two pixels in texture units), the right half still. The reprojected history is the current picture everywhere; a pixel
// that took a neighbour's vector, or none, would be pulled away by a step of the gradient or more.
void checkMotion(rhi::Device& device) {
  Scene scene(device);
  TaaPass pass(device, scene.targets);
  scene.setColour(device, gradient, false);
  TaaPlan plan = resolve(device, pass, frameOf(0, true), {});

  const auto scrolled = [](std::uint32_t x, std::uint32_t) { return static_cast<float>(x < kSize / 2 ? x + 2 : x) / 31.0f; };
  scene.setColour(device, scrolled, false);
  scene.setMotion(device, [](std::uint32_t x) { return x < kSize / 2 ? 2.0f : 0.0f; });
  plan = resolve(device, pass, frameOf(1, true), plan.next);
  const std::vector<float> red = resolvedRed(device, pass, plan);
  bool followed = true;
  for (std::uint32_t y = 2; y < kSize - 2; ++y)
    for (std::uint32_t x = 2; x < kSize - 6; ++x) followed = followed && nearly(red[std::size_t{y} * kSize + x], scrolled(x, y), 0.006f);
  CHECK(followed);
}

// A history that argues with the picture (a grey of 0.5 against columns of 0.1 and 0.9) is blended where the mask is 0 and dropped where it is 1: the left half
// shows the columns as drawn (filtered), the right half the history's grey.
void checkReactiveMask(rhi::Device& device) {
  Scene scene(device);
  TaaPass pass(device, scene.targets);
  scene.setColour(device, [](std::uint32_t, std::uint32_t) { return 0.5f; }, true);
  TaaPlan plan = resolve(device, pass, frameOf(0, true), {});

  scene.setColour(device, [](std::uint32_t x, std::uint32_t) { return x % 2 == 0 ? 0.1f : 0.9f; }, true);
  scene.setReactive(device, [](std::uint32_t x) { return x < kSize / 2 ? std::uint8_t{255} : std::uint8_t{0}; });
  plan = resolve(device, pass, frameOf(1, true), plan.next);
  const std::vector<float> red = resolvedRed(device, pass, plan);
  bool columns = true, grey = true;
  for (std::uint32_t y = 2; y < kSize - 2; ++y) {
    for (std::uint32_t x = 3; x < 13; ++x) columns = columns && std::fabs(red[std::size_t{y} * kSize + x] - 0.5f) > 0.2f;
    for (std::uint32_t x = 19; x < 29; ++x) grey = grey && std::fabs(red[std::size_t{y} * kSize + x] - 0.5f) < 0.06f;
  }
  CHECK(columns);
  CHECK(grey);
}

// The history is held inside what the neighbourhood allows: a flat 0.1 over a history of 0.9 (nothing moved, nothing masked) must not show the 0.82 a plain
// blend would give.
void checkClip(rhi::Device& device) {
  Scene scene(device);
  TaaPass pass(device, scene.targets);
  scene.setColour(device, [](std::uint32_t, std::uint32_t) { return 0.9f; }, true);
  TaaPlan plan = resolve(device, pass, frameOf(0, true), {});
  scene.setColour(device, [](std::uint32_t, std::uint32_t) { return 0.1f; }, true);
  plan = resolve(device, pass, frameOf(1, true), plan.next);
  const std::vector<float> red = resolvedRed(device, pass, plan);
  CHECK(nearly(red[std::size_t{16} * kSize + 16], 0.1f, 0.01f));
}

// The jitter's sign, against a step edge and with no history weight (feedback 0, so the output is the colour filtered to the unjittered centre): a sample drawn
// half a pixel to the right of the pixel's centre (positive x) puts the edge's bright side nearer the dark side's last pixel, and the other way round; the same
// in y, where the pixel rows run down.
void checkJitterSign(rhi::Device& device) {
  Scene scene(device);
  TaaPass pass(device, scene.targets);
  TaaSettings settings;
  settings.feedback = 0.0f;
  std::uint32_t frame = 0;
  TaaPlan plan;
  const auto edgeAt16 = [&](bool vertical, float jx, float jy) {
    scene.setColour(device, [vertical](std::uint32_t x, std::uint32_t y) { return (vertical ? y : x) >= 16 ? 1.0f : 0.0f; }, true);
    plan = resolve(device, pass, frameOf(frame++, true, jx, jy), plan.next, settings);
    return resolvedRed(device, pass, plan)[std::size_t{16} * kSize + 16];  // the first bright pixel of the edge
  };
  edgeAt16(false, 0.0f, 0.0f);  // the first frame has no history to blend: the next ones do (weight 0)
  CHECK(edgeAt16(false, +0.5f, 0.0f) > 0.95f);
  CHECK(nearly(edgeAt16(false, -0.5f, 0.0f), 0.5f, 0.02f));
  CHECK(nearly(edgeAt16(true, 0.0f, +0.5f), 0.5f, 0.02f));  // positive clip y is up in the picture: negative pixels
  CHECK(edgeAt16(true, 0.0f, -0.5f) > 0.95f);
}

std::uint8_t byteOf(const std::vector<std::uint8_t>& image, std::uint32_t x, std::uint32_t y, unsigned channel) { return image[(std::size_t{y} * kSize + x) * 4 + channel]; }

// The composition: the resolved grey with a premultiplied HUD over its left half (red at half alpha: colour (0.5, 0, 0), alpha 0.5), and nothing over the
// right half; then the HUD's pass clears the target and the same composition shows the grey alone.
void checkCompose(rhi::Device& device) {
  Scene scene(device);
  TaaPass pass(device, scene.targets);
  scene.setColour(device, [](std::uint32_t, std::uint32_t) { return 0.5f; }, true);
  const TaaPlan plan = resolve(device, pass, frameOf(0, true), {});

  const std::shared_ptr<rhi::Texture> hud = makeHudTarget(device, kSize, kSize);
  const std::shared_ptr<rhi::Texture> output = makeTexture(device, rhi::Format::RGBA8Unorm, rhi::UseRenderTarget | rhi::UseShaderRead, "test output");
  ComposePass compose(device, pass.pictures(), hud);

  upload(device, *hud, 4, [](std::uint32_t x, std::uint32_t, std::uint8_t* texel) {
    const std::uint8_t left[4] = {128, 0, 0, 128}, none[4] = {0, 0, 0, 0};
    std::memcpy(texel, x < kSize / 2 ? left : none, 4);
  });
  rhi::CommandList* cl = device.begin();
  CHECK(compose.record(*cl, *pass.resolved(plan), *output).ok());
  device.wait(device.submit(cl));
  std::vector<std::uint8_t> image = readTexture(device, *output);
  CHECK(std::abs(int{byteOf(image, 4, 16, 0)} - 191) <= 2);  // 0.5 + 0.5 * (1 - 0.5)
  CHECK(std::abs(int{byteOf(image, 4, 16, 1)} - 64) <= 2);   // 0.5 * (1 - 0.5)
  CHECK(std::abs(int{byteOf(image, 4, 16, 2)} - 64) <= 2);
  CHECK(byteOf(image, 4, 16, 3) == 255);
  CHECK(std::abs(int{byteOf(image, 28, 16, 0)} - 128) <= 1);
  CHECK(std::abs(int{byteOf(image, 28, 16, 1)} - 128) <= 1);

  cl = device.begin();
  cl->use(hud.get(), rhi::UseRenderTarget);
  cl->beginPass(hudPass(*hud));
  cl->endPass();
  CHECK(compose.record(*cl, *pass.resolved(plan), *output).ok());
  device.wait(device.submit(cl));
  image = readTexture(device, *output);
  CHECK(std::abs(int{byteOf(image, 4, 16, 0)} - 128) <= 1 && std::abs(int{byteOf(image, 4, 16, 1)} - 128) <= 1);

  // The rear mirror's view (parked): the picture is put left to right reversed and the HUD is not. A picture dark on its left half and bright on its right, with the HUD's half-alpha red over the left half:
  // reversed, the left half shows the bright picture under the red and the right half the dark one alone.
  {
    Scene stepScene(device);
    TaaPass stepPass(device, stepScene.targets);
    stepScene.setColour(device, [](std::uint32_t x, std::uint32_t) { return x < kSize / 2 ? 0.0f : 1.0f; }, true);
    const TaaPlan stepPlan = resolve(device, stepPass, frameOf(0, true), {});
    ComposePass mirrorCompose(device, stepPass.pictures(), hud);
    upload(device, *hud, 4, [](std::uint32_t x, std::uint32_t, std::uint8_t* texel) {
      const std::uint8_t left[4] = {128, 0, 0, 128}, none[4] = {0, 0, 0, 0};
      std::memcpy(texel, x < kSize / 2 ? left : none, 4);
    });
    cl = device.begin();
    CHECK(mirrorCompose.record(*cl, *stepPass.resolved(stepPlan), *output, 0, 0, true).ok());
    device.wait(device.submit(cl));
    image = readTexture(device, *output);
    CHECK(byteOf(image, 4, 16, 0) >= 250 && std::abs(int{byteOf(image, 4, 16, 1)} - 128) <= 2);   // the bright half, under the HUD's red: 0.5 + 1 * 0.5 and 1 * 0.5
    CHECK(byteOf(image, 28, 16, 0) <= 2 && byteOf(image, 28, 16, 1) <= 2);                          // the dark half, no HUD
  }

  // What the passes refuse, without touching the list: a picture that is not one of the two, a target of another format.
  cl = device.begin();
  CHECK(!compose.record(*cl, *output, *output).ok());
  const std::shared_ptr<rhi::Texture> wrongFormat = makeTexture(device, rhi::Format::RGBA16F, rhi::UseRenderTarget, "test wrong format");
  CHECK(!compose.record(*cl, *pass.resolved(plan), *wrongFormat).ok());
  device.submit(cl);
}

// The red, green, blue and alpha of the scene colour's pixel (x, y).
std::array<float, 4> sceneColourAt(rhi::Device& device, const SceneTargets& targets, std::uint32_t x, std::uint32_t y) {
  const std::vector<std::uint8_t> raw = readTexture(device, *targets.colour);
  std::array<float, 4> out{};
  for (std::size_t c = 0; c < 4; ++c) {
    std::uint16_t half;
    std::memcpy(&half, raw.data() + 8 * (std::size_t{y} * kSize + x) + 2 * c, 2);
    out[c] = halfToFloat(half);
  }
  return out;
}

// The depth of field (docs/behaviour/depth-of-field.md 4; `checkDepthOfField` below) over vertical stripes of period 2 (red 0 and 1) with the depth buffer at 0.5 everywhere: a near band whose test passes the
// depth (0.25) grades the whole picture by 127/128 and blurs it, twice, to what a CPU reference of the same kernel (a separable 1 2 1 / 4 at the original's field spacing, read bilinearly with the edge
// clamped, blended back by the mask) gives: at this picture's spacing, below one render pixel, the pass's cell is one pixel and its blur reads exactly those taps; the picture's alpha is one minus the mask to the power of the trips; a band the
// depth does not reach (0.75) and no round trips leave the picture alone; a far band passes where the depth is below its own. (`gridBlurredByReference` below is the larger pictures' path.)
//
// The game's round trip on the CPU (depth-of-field.md 4, over dof_grid.h's grid): the picture averaged into cells of `g.cellX` x `g.cellY` render pixels (the pixels whose centres fall in a cell; an empty cell holds the
// pixel at its start, clamped), that grid blurred by the 1 2 1 / 4 kernel at `g.stepX` x `g.stepY` texels read bilinearly with its edge clamped, then read back at the picture's size bilinearly. On an axis
// whose cell is one pixel this is the original's three bilinear taps at the spacing (`theGridReferenceIsTheOldKernel` checks it against a direct three-tap sum).
float bilinearOf(const std::vector<float>& p, int w, int h, float u, float v) {
  const auto at = [&](int x, int y) { return p[static_cast<std::size_t>(std::min(std::max(y, 0), h - 1)) * static_cast<std::size_t>(w) + static_cast<std::size_t>(std::min(std::max(x, 0), w - 1))]; };
  const float fx = u - 0.5f, fy = v - 0.5f;
  const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
  const float tx = fx - static_cast<float>(x0), ty = fy - static_cast<float>(y0);
  return (at(x0, y0) * (1 - tx) + at(x0 + 1, y0) * tx) * (1 - ty) + (at(x0, y0 + 1) * (1 - tx) + at(x0 + 1, y0 + 1) * tx) * ty;
}

std::vector<float> gridBlurredByReference(const std::vector<float>& image, int width, int height, const DofGrid& g) {
  const int sw = static_cast<int>(g.width), sh = static_cast<int>(g.height);
  std::vector<float> grid(static_cast<std::size_t>(sw) * static_cast<std::size_t>(sh));
  for (int j = 0; j < sh; ++j)
    for (int i = 0; i < sw; ++i) {
      const int x0 = static_cast<int>(std::ceil(static_cast<float>(i) * g.cellX - 0.5f)), x1 = std::min(static_cast<int>(std::ceil(static_cast<float>(i + 1) * g.cellX - 0.5f)), width);
      const int y0 = static_cast<int>(std::ceil(static_cast<float>(j) * g.cellY - 0.5f)), y1 = std::min(static_cast<int>(std::ceil(static_cast<float>(j + 1) * g.cellY - 0.5f)), height);
      float sum = 0.0f;
      int count = 0;
      for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x, ++count) sum += image[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
      const float start = image[static_cast<std::size_t>(std::min(std::max(y0, 0), height - 1)) * static_cast<std::size_t>(width) + static_cast<std::size_t>(std::min(std::max(x0, 0), width - 1))];
      grid[static_cast<std::size_t>(j) * static_cast<std::size_t>(sw) + static_cast<std::size_t>(i)] = count > 0 ? sum / static_cast<float>(count) : start;
    }
  const float w[3] = {0.25f, 0.5f, 0.25f};
  std::vector<float> blurred(grid.size());
  for (int j = 0; j < sh; ++j)
    for (int i = 0; i < sw; ++i) {
      float sum = 0.0f;
      for (int b = -1; b <= 1; ++b)
        for (int a = -1; a <= 1; ++a)
          sum += w[a + 1] * w[b + 1] * bilinearOf(grid, sw, sh, static_cast<float>(i) + 0.5f + static_cast<float>(a) * g.stepX, static_cast<float>(j) + 0.5f + static_cast<float>(b) * g.stepY);
      blurred[static_cast<std::size_t>(j) * static_cast<std::size_t>(sw) + static_cast<std::size_t>(i)] = sum;
    }
  std::vector<float> out(image.size());
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x)
      out[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] = bilinearOf(blurred, sw, sh, (static_cast<float>(x) + 0.5f) / g.cellX, (static_cast<float>(y) + 0.5f) / g.cellY);
  return out;
}

std::vector<float> blurredByReference(const std::vector<float>& image, int width, int height, float scale = 1.0f) {
  return gridBlurredByReference(image, width, height, dofGridOf(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), scale));
}

// The camera's near, far and field of view from a view-projection matrix (row vectors, reversed-Z, a scale on the whole matrix, a turned and moved camera). CPU only.
void theCameraRangeIsRecovered() {
  const float n = 2.0f, f = 500.0f, fov = 0.9f;
  const float b = n * f / (f - n), a = -n / (f - n), cot = 1.0f / std::tan(fov / 2.0f);
  for (const float scale : {1.0f, 3.0f}) {
    const float c = std::cos(0.5f), s = std::sin(0.5f);
    // V (row vectors: a turn about y and a move) times P: p V P.
    const float v[4][4] = {{c, 0, s, 0}, {0, 1, 0, 0}, {-s, 0, c, 0}, {10.0f, -3.0f, 25.0f, 1}};
    const float p[4][4] = {{cot * 0.5625f, 0, 0, 0}, {0, cot, 0, 0}, {0, 0, a, 1}, {0, 0, b, 0}};
    kamata::core::Mat4 m;
    float* out[4] = {&m.row[0].x, &m.row[1].x, &m.row[2].x, &m.row[3].x};
    for (int r = 0; r < 4; ++r)
      for (int col = 0; col < 4; ++col) {
        float sum = 0.0f;
        for (int k = 0; k < 4; ++k) sum += v[r][k] * p[k][col];
        out[r][col] = sum * scale;
      }
    const CameraRange range = cameraRangeOf(m);
    CHECK(range.valid);
    CHECK(nearly(range.nearPlane, n, 0.01f) && nearly(range.farPlane, f, 1.0f) && nearly(range.verticalFov, fov, 0.001f));
    CHECK(!range.farIsInfinite);
  }
  kamata::core::Mat4 notAProjection;   // a matrix of zeros
  CHECK(!cameraRangeOf(notAProjection).valid);
}

// The camera range from the frontend's own projection (`cameraMatrices`, the game's row matrices with the chip's half-pixel offset and a jitter), for a posed camera. CPU only.
void theCameraRangeOfTheFrontendProjection() {
  kamata::view::CameraFacts camera;
  camera.pose = kamata::core::identity();
  camera.pose.row[3] = {10.0f, 3.0f, -25.0f, 1.0f};
  camera.verticalFieldOfView = 0.62f;
  camera.horizontalFieldOfView = 0.78f;
  camera.nearDistance = 1.5f;
  camera.farDistance = 6000.0f;
  for (const float jitter : {0.0f, 0.0013f}) {
    const CameraRange range = cameraRangeOf(cameraMatrices(camera, 16.0f / 9.0f, jitter, -jitter).viewProjection);
    CHECK(range.valid);
    CHECK(nearly(range.nearPlane, 1.5f, 0.01f) && nearly(range.farPlane, 6000.0f, 6.0f) && nearly(range.verticalFov, 0.62f, 0.001f));
  }
}

// What the FSR checks share: the upscaler and a pass over the scene targets, or nothing (a skip, said) when the device does not make one or the context does not start. A context that does
// not start is a fallback in the recorder, and a skip here.
struct FsrRig {
  rhi::TemporalUpscaler* upscaler = nullptr;   // the device's
  std::unique_ptr<AntiAliasingPass> pass;
};
FsrRig makeFsrRig(rhi::Device& device, const Scene& scene) {
  FsrRig rig;
  std::string why;
  rig.upscaler = device.upscaler(rhi::UpscalerKind::Fsr, why);
  if (!rig.upscaler) {
    std::printf("    FSR 2: not made (%s): skipped\n", why.c_str());
    return rig;
  }
  try {
    rig.pass = makeAntiAliasing(device, scene.targets, AntiAliasing::Fsr, rig.upscaler);
  } catch (const rhi::Error& e) {
    std::printf("    FSR 2: the context did not start (%s): skipped\n", e.what());
    rig.upscaler = nullptr;
  }
  return rig;
}

float maxError(const std::vector<float>& got, const std::function<float(std::uint32_t, std::uint32_t)>& want);

// DLAA through Streamline, where NVIDIA's files are (the developer's `KAMATA_DLSS_FOLDER`, which the device is made with): a still gradient resolved over a few frames stays the gradient, and one
// of our passes recorded after it on the same list reports nothing to the debug layer. A skip, said, without the files, an NVIDIA adapter or a size DLSS serves.
void checkDlaa(rhi::Device& device) {
  std::string why;
  rhi::TemporalUpscaler* upscaler = device.upscaler(rhi::UpscalerKind::Dlss, why);
  if (!upscaler) {
    std::printf("    DLAA: not made (%s): skipped\n", why.c_str());
    return;
  }
  Scene scene(device);
  scene.setColour(device, gradient, false);
  std::unique_ptr<AntiAliasingPass> pass;
  try {
    pass = makeAntiAliasing(device, scene.targets, AntiAliasing::Dlaa, upscaler);
  } catch (const rhi::Error& e) {
    std::printf("    DLAA: the pass did not start (%s): skipped\n", e.what());
    return;
  }
  std::printf("    DLAA: made (debug layer %s)\n", device.debugLayerActive() ? "on" : "off");
  TaaPlan plan;
  for (std::uint32_t i = 0; i < 5; ++i) {
    TemporalFrame temporal;
    temporal.plan = planTaa(frameOf(i, i > 0), plan.next, {});
    plan = temporal.plan;
    rhi::CommandList* cl = device.begin();
    CHECK(pass->record(*cl, temporal).ok());
    device.wait(device.submit(cl));
    if (pass->failed()) {
      std::printf("    DLAA: failed at frame %u (%s): skipped\n", i, pass->failureNote().c_str());
      return;
    }
  }
  CHECK(maxError(resolvedRed(device, *pass, plan), gradient) < 0.08f);
  TaaPass taa(device, scene.targets);
  device.takeDebugMessages();
  const TaaPlan first = planTaa(frameOf(0, false), {}, {});
  TemporalFrame temporal;
  temporal.plan = first;
  rhi::CommandList* cl = device.begin();
  CHECK(pass->record(*cl, temporal).ok());
  CHECK(taa.record(*cl, temporal).ok());
  device.wait(device.submit(cl));
  std::size_t errors = 0;
  for (const rhi::DebugMessage& m : device.takeDebugMessages()) errors += m.error ? 1 : 0;
  CHECK(errors == 0 && !pass->failed());
  CHECK(maxError(resolvedRed(device, taa, first), gradient) < 0.002f);
}

// One FSR frame: the plan of `frame` over `history`, its pixel jitter replaced by the given one (what the scene was drawn with), recorded and waited on. Returns the plan.
TaaPlan fsrFrame(rhi::Device& device, AntiAliasingPass& pass, const FrameConstants& frame, const TaaHistory& history, float jitterX, float jitterY, float delta = 1.0f / 60.0f) {
  TemporalFrame temporal;
  temporal.plan = planTaa(frame, history, {});
  temporal.plan.constants.jitterX = jitterX;
  temporal.plan.constants.jitterY = jitterY;
  temporal.deltaSeconds = delta;
  rhi::CommandList* cl = device.begin();
  CHECK(pass.record(*cl, temporal).ok());
  device.wait(device.submit(cl));
  return temporal.plan;
}

float maxError(const std::vector<float>& got, const std::function<float(std::uint32_t, std::uint32_t)>& want) {
  float worst = 0.0f;
  for (std::uint32_t y = 4; y < kSize - 4; ++y)
    for (std::uint32_t x = 4; x < kSize - 4; ++x) worst = std::max(worst, std::fabs(got[std::size_t{y} * kSize + x] - want(x, y)));
  return worst;
}

// FSR 2 on the device (K9 AA1), where it can be made. A still gradient resolved over a few frames stays the gradient (no motion, no jitter). Says whether the debug layer is on: a pass that
// leaves the list in a state the next one does not expect shows there.
void checkFsr(rhi::Device& device) {
  Scene scene(device);
  scene.setColour(device, gradient, false);
  FsrRig rig = makeFsrRig(device, scene);
  if (!rig.pass) return;
  std::printf("    FSR 2: made (debug layer %s)\n", device.debugLayerActive() ? "on" : "off");
  TaaPlan plan;
  bool kept = true;
  for (std::uint32_t i = 0; i < 6; ++i) {
    plan = fsrFrame(device, *rig.pass, frameOf(i, i > 0), plan.next, 0.0f, 0.0f, i == 0 ? 0.0f : 1.0f / 60.0f);
    kept = kept && maxError(resolvedRed(device, *rig.pass, plan), gradient) < 0.06f;
  }
  CHECK(kept);
  CHECK(rig.pass->pictures()[0] == rig.pass->pictures()[1]);
}

// The jitter's sign: a gradient drawn with a moving sub-pixel jitter (the sample of pixel x is the surface at x + 0.5 - jitter) resolves nearer the unjittered gradient when FSR is told the
// jitter that was used than when it is told the opposite.
void checkFsrJitterSign(rhi::Device& device) {
  Scene scene(device);
  if (!makeFsrRig(device, scene).pass) return;
  const float jx[8] = {0.25f, -0.25f, 0.375f, -0.125f, 0.125f, -0.375f, 0.25f, -0.25f};
  const auto run = [&](float sign) {
    FsrRig fresh = makeFsrRig(device, scene);   // its own context: no history from the other run
    TaaPlan plan;
    float worst = 0.0f;
    for (std::uint32_t i = 0; i < 8; ++i) {
      const float j = jx[i];
      scene.setColour(device, [&](std::uint32_t x, std::uint32_t) { return (static_cast<float>(x) + 0.5f - j) / 32.0f; }, false);
      plan = fsrFrame(device, *fresh.pass, frameOf(i, i > 0), plan.next, sign * j, 0.0f);
      if (i >= 4) worst = std::max(worst, maxError(resolvedRed(device, *fresh.pass, plan), [](std::uint32_t x, std::uint32_t) { return (static_cast<float>(x) + 0.5f) / 32.0f; }));
    }
    return worst;
  };
  const float right = run(1.0f), wrong = run(-1.0f);
  std::printf("    FSR 2 jitter sign: error %.5f with the jitter, %.5f with its opposite\n", right, wrong);
  CHECK(right < 0.6f * wrong);
}

// The vectors' sign and scale: a stripe pattern moving two pixels a frame, with the vectors that say so, resolves nearer the current frame than with no vectors.
void checkFsrVectors(rhi::Device& device) {
  Scene scene(device);
  if (!makeFsrRig(device, scene).pass) return;
  const float shift = 3.0f;
  const auto pattern = [](float u) { return std::fmod(u + 64.0f, 16.0f) < 8.0f ? 0.9f : 0.1f; };
  const auto run = [&](float vectorPixels) {
    FsrRig fresh = makeFsrRig(device, scene);
    TaaPlan plan;
    float worst = 0.0f;
    for (std::uint32_t i = 0; i < 8; ++i) {
      const float at = shift * static_cast<float>(i);
      scene.setColour(device, [&](std::uint32_t x, std::uint32_t) { return pattern(static_cast<float>(x) + 0.5f - at); }, false);
      scene.setMotion(device, [&](std::uint32_t) { return vectorPixels; });
      plan = fsrFrame(device, *fresh.pass, frameOf(i, i > 0), plan.next, 0.0f, 0.0f);
      if (i == 7) worst = maxError(resolvedRed(device, *fresh.pass, plan), [&](std::uint32_t x, std::uint32_t) { return pattern(static_cast<float>(x) + 0.5f - at); });
    }
    return worst;
  };
  const float right = run(-shift), none = run(0.0f), opposite = run(shift);   // previous minus current: the surface now at x was at x - shift
  std::printf("    FSR 2 vectors: error %.5f with them, %.5f with none, %.5f with the opposite sign\n", right, none, opposite);
  CHECK(right < none && right < 0.6f * opposite);   // FSR 2's history clamp limits how bad a wrong vector gets, so the margin against none is small
}

// A pass of ours recorded after FSR on the same list (the heap, the root signatures and the states FSR left): the debug layer reports no error and the TAA resolves the first frame as drawn.
void checkFsrThenOurPass(rhi::Device& device) {
  Scene scene(device);
  scene.setColour(device, gradient, false);
  FsrRig rig = makeFsrRig(device, scene);
  if (!rig.pass) return;
  TaaPass taa(device, scene.targets);
  device.takeDebugMessages();
  const TaaPlan plan = planTaa(frameOf(0, false), {}, {});
  TemporalFrame temporal;
  temporal.plan = plan;
  rhi::CommandList* cl = device.begin();
  CHECK(rig.pass->record(*cl, temporal).ok());
  CHECK(taa.record(*cl, temporal).ok());
  device.wait(device.submit(cl));
  std::size_t errors = 0;
  for (const rhi::DebugMessage& m : device.takeDebugMessages()) errors += m.error ? 1 : 0;
  CHECK(errors == 0);
  CHECK(maxError(resolvedRed(device, taa, plan), gradient) < 0.002f);
}

// An upscaler that refuses every size (a context that does not start): the pass says so with an rhi::Error, which the recorder turns into its fallback to the own TAA (frame_recorder.cpp,
// `makeSized`); nothing else here throws.
class RefusingUpscaler final : public rhi::TemporalUpscaler {
 public:
  bool prepare(std::uint32_t, std::uint32_t, std::uint32_t, std::string& why) override {
    why = "refused for the test";
    return false;
  }
  void release(std::uint32_t) override {}
  void setIdleSeconds(double) override {}
  std::size_t viewCount() const override { return 0; }
  std::size_t viewsWithContext() const override { return 0; }
  void record(rhi::CommandList&, std::uint32_t, const rhi::UpscaleInputs&) override { CHECK(false); }
};
void checkFsrRefused(rhi::Device& device) {
  Scene scene(device);
  RefusingUpscaler refusing;
  bool threw = false;
  try {
    makeAntiAliasing(device, scene.targets, AntiAliasing::Fsr, &refusing);
  } catch (const rhi::Error& e) {
    threw = !e.deviceLost && std::strstr(e.what(), "refused for the test") != nullptr;
  }
  CHECK(threw);
}

// The idle rule and the release queue (on FSR's small contexts): a view that stops recording gives its context back after the idle time while a view drawn at a slower rate than the others is not
// churned, a view released from another thread is erased on the submit thread at its next call, and nothing is left when the passes are gone.
void checkUpscalerIdleRule(rhi::Device& device) {
  Scene scene(device);
  scene.setColour(device, gradient, false);
  FsrRig a = makeFsrRig(device, scene);
  if (!a.pass) return;
  std::unique_ptr<AntiAliasingPass> b = makeAntiAliasing(device, scene.targets, AntiAliasing::Fsr, a.upscaler);
  rhi::TemporalUpscaler& up = *a.upscaler;
  const std::size_t before = up.viewCount();   // the views of the passes made here (other tests' are gone)
  up.setIdleSeconds(0.25);
  TaaPlan planA, planB;
  planA = fsrFrame(device, *a.pass, frameOf(0, false), {}, 0.0f, 0.0f);
  planB = fsrFrame(device, *b, frameOf(0, false), {}, 0.0f, 0.0f);
  CHECK(up.viewsWithContext() == 2);
  // B is drawn every 0.1 s, A not at all for 0.6 s: A's context goes after the idle time, B's stays (the rule is time, not the records of other views).
  for (int i = 1; i <= 6; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    planB = fsrFrame(device, *b, frameOf(static_cast<std::uint32_t>(i), true), planB.next, 0.0f, 0.0f);
  }
  CHECK(up.viewsWithContext() == 1 && up.viewCount() == before);   // A released its context but is still registered
  planA = fsrFrame(device, *a.pass, frameOf(1, true), planA.next, 0.0f, 0.0f);   // A draws again: a new context
  CHECK(up.viewsWithContext() == 2);
  CHECK(maxError(resolvedRed(device, *a.pass, planA), gradient) < 0.06f);
  // A release from another thread (a recorder destroyed on a worker) only queues the key: the view is erased by the next call on this thread.
  std::thread worker([&] { b.reset(); });
  worker.join();
  CHECK(up.viewCount() == before);   // not yet acted on
  planA = fsrFrame(device, *a.pass, frameOf(2, true), planA.next, 0.0f, 0.0f);
  CHECK(up.viewCount() == before - 1 && up.viewsWithContext() == 1);
  up.setIdleSeconds(1.0);
}

// A new size: the upscaler prepared for another size and again for this one (the old contexts go to the retire queue, no wait), a view released twice, and a frame after it all.
void checkFsrResize(rhi::Device& device) {
  Scene scene(device);
  scene.setColour(device, gradient, false);
  FsrRig rig = makeFsrRig(device, scene);
  if (!rig.pass) return;
  std::string why;
  CHECK(rig.upscaler->prepare(64, 64, 0, why));
  CHECK(rig.upscaler->prepare(kSize, kSize, 0, why));
  CHECK(rig.upscaler->prepare(48, 48, 7, why));
  rig.upscaler->release(7);
  rig.upscaler->release(7);
  const TaaPlan plan = fsrFrame(device, *rig.pass, frameOf(0, false), {}, 0.0f, 0.0f, 0.0f);
  CHECK(maxError(resolvedRed(device, *rig.pass, plan), gradient) < 0.06f);
  rig.upscaler->release(0);
  const std::size_t queued = rig.upscaler->viewCount();
  rig.upscaler->settleReleases();   // acts on the queue with no other call (what the device does when it goes)
  CHECK(rig.upscaler->viewCount() < queued);
  // (View 0 is the one this test prepared itself, with no pass to release it: a view left registered is a recorder that outlived the device, rhi/gpu.h.)
}

// With a cell of one pixel on both axes (a picture at most 224 rows high) the grid path is the original's kernel itself: the 3 x 3 taps 1 2 1 / 4 at the spacing, read bilinearly from the picture. CPU only.
void theGridReferenceIsTheOldKernel() {
  constexpr int kW = 32, kH = 32;
  std::vector<float> image(static_cast<std::size_t>(kW) * kH);
  for (int i = 0; i < kW * kH; ++i) image[static_cast<std::size_t>(i)] = static_cast<float>((i * 37) % 11) / 10.0f;
  const DofGrid g = dofGridOf(kW, kH, 1.0f);
  CHECK(g.cellX == 1.0f && g.cellY == 1.0f && g.width == static_cast<std::uint32_t>(kW) && g.height == static_cast<std::uint32_t>(kH));
  const std::vector<float> grid = gridBlurredByReference(image, kW, kH, g);
  const float w[3] = {0.25f, 0.5f, 0.25f};
  float worst = 0.0f;
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x) {
      float sum = 0.0f;
      for (int b = -1; b <= 1; ++b)
        for (int a = -1; a <= 1; ++a)
          sum += w[a + 1] * w[b + 1] * bilinearOf(image, kW, kH, static_cast<float>(x) + 0.5f + static_cast<float>(a) * g.stepX, static_cast<float>(y) + 0.5f + static_cast<float>(b) * g.stepY);
      worst = std::max(worst, std::fabs(sum - grid[static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)]));
    }
  CHECK(worst < 1e-6f);
  // The grid's size is whole: a height whose float division rounds above a whole number of field rows (1,795 / (1,795 / 224)) still gives 224 rows.
  CHECK(dofGridOf(2400, 1795, 1.0f).height == 224 && dofGridOf(3840, 2160, 1.0f).height == 224 && dofGridOf(2560, 1440, 1.0f).height == 224);
}

// One round trip of the pass over a `width` x `height` red picture `fill(x, y)` with a near band that passes everywhere at alpha 1 (the whole blur), at the zoom `scale`; `stale`: one run at the zoom 1 over a
// bright picture first, so that the grid's texels outside a larger zoom's top-left corner hold old values a wrong edge would read. The red channel comes back.
std::vector<float> dofOnce(rhi::Device& device, std::uint32_t width, std::uint32_t height, const std::function<float(std::uint32_t, std::uint32_t)>& fill, float scale, bool stale) {
  const SceneTargets targets = makeSceneTargets(device, width, height);
  rhi::CommandList* cl = device.begin();
  cl->use(targets.depth.get(), rhi::UseDepthStencil);
  cl->clearDepthStencil(targets.depth.get(), 0.5f, 0);
  device.wait(device.submit(cl));
  const auto setColour = [&](const std::function<float(std::uint32_t, std::uint32_t)>& f) {
    upload(device, *targets.colour, 8, [&](std::uint32_t x, std::uint32_t y, std::uint8_t* texel) {
      const std::uint16_t v = floatToHalf(f(x, y)), one = floatToHalf(1.0f), zero = 0;
      const std::uint16_t rgba[4] = {v, zero, zero, one};
      std::memcpy(texel, rgba, 8);
    });
  };
  DofPass pass(device, targets);
  DepthOfField dof;
  dof.roundTrips = 1;
  dof.nearCount = 1;
  dof.nearDepth = {0.25f, 0.0f, 0.0f, 0.0f};
  dof.nearAlpha = {1.0f, 0.0f, 0.0f, 0.0f};
  if (stale) {
    setColour([](std::uint32_t, std::uint32_t) { return 0.9f; });
    cl = device.begin();
    CHECK(pass.record(*cl, dof).ok());
    device.wait(device.submit(cl));
  }
  setColour(fill);
  dof.scale = scale;
  cl = device.begin();
  CHECK(pass.record(*cl, dof).ok());
  device.wait(device.submit(cl));
  const std::vector<std::uint8_t> raw = readTexture(device, *targets.colour);
  std::vector<float> red(std::size_t{width} * height);
  for (std::size_t i = 0; i < red.size(); ++i) {
    std::uint16_t half;
    std::memcpy(&half, raw.data() + 8 * i, 2);
    red[i] = halfToFloat(half);
  }
  return red;
}

// The worst difference of a whole picture from the reference of the same pass.
float worstAgainstReference(const std::vector<float>& got, std::uint32_t width, std::uint32_t height, const std::function<float(std::uint32_t, std::uint32_t)>& fill, float scale) {
  std::vector<float> image(std::size_t{width} * height);
  for (std::uint32_t y = 0; y < height; ++y)
    for (std::uint32_t x = 0; x < width; ++x) image[std::size_t{y} * width + x] = fill(x, y);
  const std::vector<float> expected = blurredByReference(image, static_cast<int>(width), static_cast<int>(height), scale);
  float worst = 0.0f;
  for (std::size_t i = 0; i < got.size(); ++i) worst = std::max(worst, std::fabs(got[i] - expected[i]));
  return worst;
}

// Playtest 4, 4 (the "double image" at 4K): over a picture many times the original's height (1,120 rows: a field row is 5 render pixels, a column 2.3) one bright row, blurred once by a near band that passes
// everywhere, spreads into one hump down the column, falling away from the row with no gap; the three bilinear taps of before left copies of the row 5 pixels above and below it with the dark between. The
// whole picture equals the reference, with bright pixels at the four corners for the edges and the partial last cells. Then the shipped 448-row case (the columns' cell one pixel, the field rows' two), and a
// zoom of 2 after a run at the zoom 1 (the grid's top-left corner only, its other texels stale).
void checkDepthOfFieldAtHighResolution(rhi::Device& device) {
  constexpr std::uint32_t kTallWidth = 32, kTallHeight = 1120, kRow = 560;
  const auto rowAndCorners = [](std::uint32_t w, std::uint32_t h, std::uint32_t row) {
    return [=](std::uint32_t x, std::uint32_t y) { return y == row || ((x == 0 || x == w - 1) && (y == 0 || y == h - 1)) ? 1.0f : 0.0f; };
  };
  const auto tall = rowAndCorners(kTallWidth, kTallHeight, kRow);
  const std::vector<float> got = dofOnce(device, kTallWidth, kTallHeight, tall, 1.0f, false);
  CHECK(worstAgainstReference(got, kTallWidth, kTallHeight, tall, 1.0f) < 2e-3f);
  std::vector<float> column(kTallHeight);
  for (std::uint32_t y = 0; y < kTallHeight; ++y) column[y] = got[std::size_t{y} * kTallWidth + kTallWidth / 2];
  std::uint32_t peak = kRow - 16;   // the hump's top: within a cell (5 rows) of the row
  for (std::uint32_t y = kRow - 16; y <= kRow + 16; ++y)
    if (column[y] > column[peak]) peak = y;
  bool hump = column[peak] > 0.0f && peak + 5 >= kRow && peak <= kRow + 5;
  for (std::uint32_t d = 1; d <= 12; ++d) hump = hump && column[peak - d] <= column[peak - d + 1] + 1e-3f && column[peak + d] <= column[peak + d - 1] + 1e-3f;
  CHECK(hump);   // no second peak: the row is not copied
  CHECK(column[kRow + 3] > 0.2f * column[peak] && column[kRow - 3] > 0.2f * column[peak]);   // and the rows between the original's pixels are reached

  const auto shipped = rowAndCorners(32, 448, 200);   // 448 rows: a column 0.93 pixels (cell 1, step 0.93), a field row 2 (cell 2, step 1)
  CHECK(worstAgainstReference(dofOnce(device, 32, 448, shipped, 1.0f, false), 32, 448, shipped, 1.0f) < 2e-3f);
  const auto zoomed = rowAndCorners(64, 896, 300);
  CHECK(worstAgainstReference(dofOnce(device, 64, 896, zoomed, 2.0f, true), 64, 896, zoomed, 2.0f) < 2e-3f);
}

void checkDepthOfField(rhi::Device& device) {
  Scene scene(device);   // the depth is cleared to 0.5
  DofPass pass(device, scene.targets);
  const auto stripes = [](std::uint32_t x, std::uint32_t) { return static_cast<float>(x % 2); };
  const auto reset = [&] { scene.setColour(device, stripes, false); };
  const auto run = [&](const DepthOfField& dof) {
    rhi::CommandList* cl = device.begin();
    const bool ok = pass.record(*cl, dof).ok();
    device.wait(device.submit(cl));
    return ok;
  };
  const auto read = [&] {
    const std::vector<std::uint8_t> raw = readTexture(device, *scene.targets.colour);
    std::vector<float> red(std::size_t{kSize} * kSize), alpha(red.size());
    for (std::size_t i = 0; i < red.size(); ++i) {
      std::uint16_t half;
      std::memcpy(&half, raw.data() + 8 * i, 2);
      red[i] = halfToFloat(half);
      std::memcpy(&half, raw.data() + 8 * i + 6, 2);
      alpha[i] = halfToFloat(half);
    }
    return std::make_pair(red, alpha);
  };
  std::vector<float> original(std::size_t{kSize} * kSize);
  for (std::uint32_t y = 0; y < kSize; ++y)
    for (std::uint32_t x = 0; x < kSize; ++x) original[std::size_t{y} * kSize + x] = static_cast<float>(x % 2);

  reset();
  DepthOfField dof;
  CHECK(run(dof));   // no round trips: nothing recorded
  CHECK(read().first == original);

  dof.roundTrips = 2;
  dof.nearCount = 1;
  dof.nearDepth = {0.25f, 0.0f, 0.0f, 0.0f};
  dof.nearAlpha = {127.0f / 128.0f, 0.0f, 0.0f, 0.0f};
  CHECK(run(dof));
  const float mask = 127.0f / 128.0f;
  std::vector<float> expected = original;
  for (int trip = 0; trip < 2; ++trip) {
    const std::vector<float> blurred = blurredByReference(expected, static_cast<int>(kSize), static_cast<int>(kSize));   // cells of one pixel: the original's taps at this picture's spacing
    for (std::size_t i = 0; i < expected.size(); ++i) expected[i] = blurred[i] * mask + expected[i] * (1.0f - mask);
  }
  const auto graded = read();
  float worst = 0.0f;
  for (std::size_t i = 0; i < expected.size(); ++i) worst = std::max(worst, std::fabs(graded.first[i] - expected[i]));
  CHECK(worst < 4e-3f);
  const float kept = (1.0f - mask) * (1.0f - mask);   // the alpha: one minus the mask to the power of the trips (the folded trips, depth-of-field.md 4.1), everywhere
  CHECK(std::fabs(graded.second[100] - kept) < 1e-3f && std::fabs(graded.second[900] - kept) < 1e-3f);
  float change = 0.0f;
  for (std::size_t i = 0; i < expected.size(); ++i) change = std::max(change, std::fabs(graded.first[i] - original[i]));
  CHECK(change > 0.005f);   // it blurred: a stripe moved by about the kernel's edge weight at the field's spacing

  reset();
  dof.nearDepth[0] = 0.75f;   // the depth (0.5) is below the band: not reached
  CHECK(run(dof));
  const auto untouched = read();
  CHECK(untouched.first == original && untouched.second[100] == 1.0f);   // the picture as it was, and the mask 0 (its alpha one)

  reset();
  dof.nearCount = 0;
  dof.farCount = 1;
  dof.farDepth = {0.75f, 0.0f, 0.0f, 0.0f};   // the depth is below it: a far pixel
  dof.farAlpha = {127.0f / 128.0f, 0.0f, 0.0f, 0.0f};
  CHECK(run(dof));
  const auto far = read();
  worst = 0.0f;
  for (std::size_t i = 0; i < expected.size(); ++i) worst = std::max(worst, std::fabs(far.first[i] - expected[i]));
  CHECK(worst < 4e-3f && std::fabs(far.second[100] - kept) < 1e-3f);

  // The last band that passes wins: a far band of alpha 15/128 and a near band, both passed, give the near one's mask (one round trip: the alpha is one minus it).
  reset();
  dof.nearCount = 1;
  dof.nearDepth = {0.25f, 0.0f, 0.0f, 0.0f};
  dof.nearAlpha = {63.0f / 128.0f, 0.0f, 0.0f, 0.0f};
  dof.farAlpha = {15.0f / 128.0f, 0.0f, 0.0f, 0.0f};
  dof.roundTrips = 1;
  CHECK(run(dof));
  CHECK(std::fabs(read().second[500] - 65.0f / 128.0f) < 1e-3f);

  // What the pass refuses, recording nothing.
  rhi::CommandList* cl = device.begin();
  DepthOfField bad = dof;
  bad.roundTrips = 8;
  CHECK(!pass.record(*cl, bad).ok());
  bad = dof;
  bad.nearCount = 5;
  CHECK(!pass.record(*cl, bad).ok());
  bad = dof;
  bad.farDepth[1] = std::nanf("");
  CHECK(!pass.record(*cl, bad).ok());
  device.submit(cl);
}

// The scene depth of `targets` written as the ramp `a x + b y + c` at the pixel centres (tests/render/shaders/depth_ramp.hlsl).
void depthRamp(rhi::Device& device, const SceneTargets& targets, float a, float b, float c) {
  static constexpr rhi::Layout kRampLayout = rhi::makeLayout("depth-ramp", /*graphics*/ true, {rhi::constantsParam(0, 4)});
  rhi::GraphicsDesc d;
  d.layout = &kRampLayout;
  d.vs = {"depth-ramp-vs", rhi::ShaderStage::Vertex, g_depth_ramp_vs, sizeof g_depth_ramp_vs};
  d.ps = {"depth-ramp-ps", rhi::ShaderStage::Pixel, g_depth_ramp_ps, sizeof g_depth_ramp_ps};
  d.colorFormats[0] = rhi::Format::Unknown;   // a pass with the depth alone
  d.depthFormat = kSceneDepthFormat;
  d.depthStencil.depthTest = true;
  d.depthStencil.depthWrite = true;
  d.depthStencil.depthFunc = rhi::Compare::Always;
  d.raster.cull = rhi::CullMode::None;
  const auto pipeline = device.graphicsPipeline(d);
  rhi::CommandList* cl = device.begin();
  cl->use(targets.depth.get(), rhi::UseDepthStencil);
  rhi::PassDesc pass;
  pass.depth = targets.depth.get();
  pass.depthLoad = rhi::PassDesc::Clear;
  pass.clearDepth = 0.0f;   // (the target's creation value: every texel is written)
  pass.clearStencil = kMarkStencilBit;
  cl->beginPass(pass);
  cl->bindLayout(kRampLayout);
  cl->setPipeline(pipeline.get());
  cl->setViewport({0.0f, 0.0f, static_cast<float>(targets.width), static_cast<float>(targets.height)});
  cl->setScissor({0, 0, static_cast<std::int32_t>(targets.width), static_cast<std::int32_t>(targets.height)});
  const float root[4] = {a, b, c, 0.0f};
  cl->setConstants(0, root, 4);
  cl->draw(3, 0);
  cl->endPass();
  device.wait(device.submit(cl));
}

// The round trips folded onto the grid (dof_fold.hlsl, docs/behaviour/depth-of-field.md 4.1) against the CPU reference of the game's round trips (`blurredByReference` a trip, blended back by each pixel's mask and held
// to the 16-bit float the picture keeps between trips), over a picture whose cells are more than one pixel (1024 x 672: a column 1.4 pixels, a field row 3), 1 to 4 trips, every colour channel of every pixel:
//   * the depth cleared (every cell of one mask), a near band of one half and of one, at the zoom 1;
//   * a depth ramp (`depthRamp`) that crosses two far bands' edges and two near bands' edges inside the cells, with the band-0 gap between the sides, at the zoom 1 and 4/3 (a screen fill's): the cells that hold
//     an edge are worked out at their pixels (fold_ps's second branch, `edgeBetween`), the far bands and band 0 take their own masks.
// (Until the fold became the only path, 2026-12-09, the reference was the GPU's own round trips, within two 16-bit steps; the CPU's grid is not held to 16 bits, hence the wider tolerance.)
void checkFoldedDepthOfField(rhi::Device& device) {
  constexpr std::uint32_t kW = 1024, kH = 672;
  constexpr float kA = 0.9f / static_cast<float>(kW), kB = 0.04f / static_cast<float>(kH), kC = 0.05f;   // the ramp: 0.05 at the left to 0.95 at the right, and a little down the picture, so that an edge's column moves from row to row
  const auto held = [](float v) { return halfToFloat(floatToHalf(v)); };
  const auto colourOf = [](std::uint32_t x, std::uint32_t y, int channel) {
    return channel == 0 ? static_cast<float>((x * 7 + y * 13) % 17) / 16.0f : channel == 1 ? static_cast<float>(x % 2) : static_cast<float>((y / 3) % 2) * 0.75f;
  };
  const auto depthOf = [&](bool ramp, std::uint32_t x, std::uint32_t y) {   // at the pixel's centre, as depth_ramp.hlsl writes it (in double: `edgesAreClear` keeps every pixel away from a band's edge)
    return ramp ? static_cast<double>(kA) * (x + 0.5) + static_cast<double>(kB) * (y + 0.5) + static_cast<double>(kC) : 0.5;
  };
  const auto maskOf = [&](const DepthOfField& dof, double d) {   // the last far band the depth is below, then the last near band it reaches (dof_fold.hlsl's `bandOf`), held to 16 bits
    float mask = 0.0f;
    for (std::uint32_t i = 0; i < dof.farCount; ++i) mask = d < dof.farDepth[i] ? dof.farAlpha[i] : mask;
    for (std::uint32_t i = 0; i < dof.nearCount; ++i) mask = d >= dof.nearDepth[i] ? dof.nearAlpha[i] : mask;
    return held(mask);
  };
  const auto edgesAreClear = [&](const DepthOfField& dof) {   // no pixel's depth within 2e-7 of an edge (three float steps at 0.8; the nearest is 4.3e-7 off), so that the GPU's float arithmetic cannot put it in another band than the reference's
    for (std::uint32_t y = 0; y < kH; ++y)
      for (std::uint32_t x = 0; x < kW; ++x) {
        const double d = depthOf(true, x, y);
        for (std::uint32_t i = 0; i < dof.farCount; ++i)
          if (std::fabs(d - dof.farDepth[i]) < 2e-7) return false;
        for (std::uint32_t i = 0; i < dof.nearCount; ++i)
          if (std::fabs(d - dof.nearDepth[i]) < 2e-7) return false;
      }
    return true;
  };
  const auto picture = [&](const DepthOfField& dof, bool ramp) {
    const SceneTargets targets = makeSceneTargets(device, kW, kH);
    if (ramp) {
      depthRamp(device, targets, kA, kB, kC);
    } else {
      rhi::CommandList* cl = device.begin();
      cl->use(targets.depth.get(), rhi::UseDepthStencil);
      cl->clearDepthStencil(targets.depth.get(), 0.5f, 0);
      device.wait(device.submit(cl));
    }
    upload(device, *targets.colour, 8, [&](std::uint32_t x, std::uint32_t y, std::uint8_t* texel) {
      const std::uint16_t rgba[4] = {floatToHalf(colourOf(x, y, 0)), floatToHalf(colourOf(x, y, 1)), floatToHalf(colourOf(x, y, 2)), floatToHalf(1.0f)};
      std::memcpy(texel, rgba, 8);
    });
    DofPass pass(device, targets);
    rhi::CommandList* cl = device.begin();
    CHECK(pass.record(*cl, dof).ok());
    device.wait(device.submit(cl));
    const std::vector<std::uint8_t> raw = readTexture(device, *targets.colour);
    std::vector<float> rgb(std::size_t{kW} * kH * 3);
    for (std::size_t i = 0; i < rgb.size(); ++i) {
      std::uint16_t half;
      std::memcpy(&half, raw.data() + 8 * (i / 3) + 2 * (i % 3), 2);
      rgb[i] = halfToFloat(half);
    }
    return rgb;
  };
  const auto reference = [&](const DepthOfField& dof, bool ramp) {
    std::vector<float> masks(std::size_t{kW} * kH);
    for (std::uint32_t y = 0; y < kH; ++y)
      for (std::uint32_t x = 0; x < kW; ++x) masks[std::size_t{y} * kW + x] = maskOf(dof, depthOf(ramp, x, y));
    std::vector<float> rgb(std::size_t{kW} * kH * 3);
    for (int channel = 0; channel < 3; ++channel) {
      std::vector<float> p(masks.size());
      for (std::uint32_t y = 0; y < kH; ++y)
        for (std::uint32_t x = 0; x < kW; ++x) p[std::size_t{y} * kW + x] = held(colourOf(x, y, channel));
      for (std::uint32_t trip = 0; trip < dof.roundTrips; ++trip) {
        const std::vector<float> blurred = blurredByReference(p, static_cast<int>(kW), static_cast<int>(kH), dof.scale);
        for (std::size_t i = 0; i < p.size(); ++i) p[i] = held(blurred[i] * masks[i] + p[i] * (1.0f - masks[i]));
      }
      for (std::size_t i = 0; i < p.size(); ++i) rgb[3 * i + static_cast<std::size_t>(channel)] = p[i];
    }
    return rgb;
  };
  const auto compare = [&](DepthOfField dof, bool ramp, const char* what) {
    if (ramp) CHECK(edgesAreClear(dof));
    float worstOfAll = 0.0f;
    for (std::uint32_t trips = 1; trips <= 4; ++trips) {
      dof.roundTrips = trips;
      const std::vector<float> want = reference(dof, ramp), got = picture(dof, ramp);
      float worst = 0.0f, moved = 0.0f;
      for (std::size_t i = 0; i < want.size(); ++i) {
        worst = std::max(worst, std::fabs(got[i] - want[i]));
        moved = std::max(moved, std::fabs(want[i] - held(colourOf(static_cast<std::uint32_t>((i / 3) % kW), static_cast<std::uint32_t>((i / 3) / kW), static_cast<int>(i % 3)))));
      }
      CHECK(worst < 4e-3f);   // as the round trips' own check against the reference (`checkDepthOfField`)
      CHECK(moved > 0.05f);   // (and the trips did blur)
      worstOfAll = std::max(worstOfAll, worst);
    }
    std::printf("    folded depth of field, %s, 1 to 4 trips: worst %.5f against the CPU's round trips\n", what, static_cast<double>(worstOfAll));
  };
  for (const float alpha : {64.0f / 128.0f, 1.0f}) {
    DepthOfField dof;
    dof.nearCount = 1;
    dof.nearDepth = {0.25f, 0.0f, 0.0f, 0.0f};
    dof.nearAlpha = {alpha, 0.0f, 0.0f, 0.0f};
    compare(dof, false, alpha == 1.0f ? "one mask of one" : "one mask of a half");
  }
  DepthOfField bands;   // far: below 0.3 the first band, below 0.15 the second; near: from 0.6 the first, from 0.8 the second; 0.3 to 0.6 band 0 (left alone)
  bands.farCount = 2;
  bands.farDepth = {0.3f, 0.15f, 0.0f, 0.0f};
  bands.farAlpha = {40.0f / 128.0f, 96.0f / 128.0f, 0.0f, 0.0f};
  bands.nearCount = 2;
  bands.nearDepth = {0.6f, 0.8f, 0.0f, 0.0f};
  bands.nearAlpha = {64.0f / 128.0f, 1.0f, 0.0f, 0.0f};
  // The zoom 4/3, not 1.33: at 1.33 a field row is 3.99 pixels and a cell's edge falls exactly between two rows (150 x 3.99 - 0.5 = 598), which the GPU's float rounding puts on either side (the RTX and Metal's
  // shader validation one way, the M3 Pro the other: 1/16 off on rows 590 to 602 against the CPU); at 4/3 a field row is 4 pixels and a column 1.87, with no edge within 1/30 of a pixel's centre.
  for (const float scale : {1.0f, 4.0f / 3.0f}) {
    bands.scale = scale;
    compare(bands, true, scale == 1.0f ? "ramp, zoom 1" : "ramp, zoom 4/3");
  }
}

// The depth of field's GPU time at 3840 x 2160 (playtest 4, 4: the owner's question of its cost), only with KAMATA_DOF_TIMING set: a measurement printed, not a check (test economy: it is run on purpose, once).
// Every size, zoom and trip count is measured twice, the first round unprinted: the first configurations measured otherwise ran while the GPU's clock was still rising (round 9's 4K figures: 3 trips
// 1.08 ms against 4 trips' 1.04, 2 trips 1.2 against a warm 0.8). The pass is recorded between two timestamps, after one warm-up, for 2 and 3 round trips (the flyover's 2, the cinematics' up to 3) at the screen fill's zoom 1 and 1.33, best of five.
void measureDepthOfFieldAt4k(rhi::Device& device, const char* label) {
  if (std::getenv("KAMATA_DOF_TIMING") == nullptr) return;
  for (int round = 0; round < 2; ++round) {
    for (const auto& [width, height] : {std::pair{3840u, 2160u}, std::pair{3024u, 1964u}}) {
      const SceneTargets targets = makeSceneTargets(device, width, height);
      DofPass pass(device, targets);
      const auto stamps = device.createTimestamps(2);
      const double frequency = static_cast<double>(device.caps().timestampFrequency);
      for (const float scale : {1.0f, 1.33f}) {
        for (const std::uint32_t trips : {2u, 3u, 4u}) {
          DepthOfField dof;
          dof.roundTrips = trips;
          dof.nearCount = 1;
          dof.nearDepth = {0.25f, 0.0f, 0.0f, 0.0f};
          dof.nearAlpha = {1.0f, 0.0f, 0.0f, 0.0f};
          dof.scale = scale;
          double best = 1e9;
          for (int run = 0; run < 6; ++run) {
            rhi::CommandList* cl = device.begin();
            cl->timestamp(stamps.get(), 0);
            CHECK(pass.record(*cl, dof).ok());
            cl->timestamp(stamps.get(), 1);
            cl->resolveTimestamps(stamps.get(), 0, 2);
            device.wait(device.submit(cl));
            std::uint64_t t[2] = {};
            device.readTimestamps(*stamps, 0, 2, t);
            if (run > 0) best = std::min(best, static_cast<double>(t[1] - t[0]) * 1000.0 / frequency);
          }
          if (round == 1) std::printf("    depth of field%s at %ux%u, %u round trips, zoom %.2f: %.3f ms (best of 5)\n", label, width, height, trips, static_cast<double>(scale), best);
        }
      }
    }
  }
}

// The fades (docs/behaviour/intro.md 7): over a grey of 0.5 a black fade at a quarter, then a white one at a half, drawn in that order; the alpha stays; no fade and a fade of alpha 0 change nothing;
// a colour or an alpha outside 0 to 1 is refused and records nothing.
void checkFade(rhi::Device& device) {
  Scene scene(device);
  FadePass fade(device, scene.targets);
  scene.setColour(device, [](std::uint32_t, std::uint32_t) { return 0.5f; }, true);
  const auto run = [&](const ScreenFades& fades) {
    rhi::CommandList* cl = device.begin();
    const bool ok = fade.record(*cl, fades).ok();
    device.wait(device.submit(cl));
    return ok;
  };
  ScreenFades none;
  CHECK(run(none));
  CHECK(std::abs(sceneColourAt(device, scene.targets, 3, 5)[0] - 0.5f) < 1e-3f);
  ScreenFades both;
  both.colour[0] = {0.0f, 0.0f, 0.0f, 0.25f};
  both.colour[1] = {1.0f, 1.0f, 1.0f, 0.5f};
  CHECK(run(both));
  for (const std::uint32_t x : {0u, 17u, kSize - 1}) {
    const std::array<float, 4> pixel = sceneColourAt(device, scene.targets, x, kSize - 1 - x);
    const float expected = 0.5f * 0.75f * 0.5f + 0.5f;   // 0.6875
    CHECK(std::abs(pixel[0] - expected) < 2e-3f && std::abs(pixel[1] - expected) < 2e-3f && std::abs(pixel[2] - expected) < 2e-3f);
    CHECK(pixel[3] == 1.0f);
  }
  scene.setColour(device, [](std::uint32_t, std::uint32_t) { return 0.5f; }, true);
  ScreenFades red;
  red.colour[0] = {0.0f, 1.0f, 0.0f, 0.75f};   // hidden by the opaque fade
  red.colour[1] = {1.0f, 0.0f, 0.0f, 1.0f};   // opaque: the picture is the colour
  CHECK(run(red));
  const std::array<float, 4> opaque = sceneColourAt(device, scene.targets, 9, 9);
  CHECK(opaque[0] == 1.0f && opaque[1] == 0.0f && opaque[2] == 0.0f);
  ScreenFades bad;
  bad.colour[1] = red.colour[1];   // hidden fades still require validation
  bad.colour[0] = {0.0f, 0.0f, 0.0f, 1.5f};
  rhi::CommandList* cl = device.begin();
  CHECK(!fade.record(*cl, bad).ok());
  bad.colour[0] = {std::nanf(""), 0.0f, 0.0f, 0.5f};
  CHECK(!fade.record(*cl, bad).ok());
  device.submit(cl);
}

// The picture over an output, both sources. The dissolve (the status report's shot cross-fade): a red picture laid over a blue output at alpha 0, a quarter, a half and one gives the output, three parts blue to one red, an even mix and the red; the output's
// alpha stays; an alpha outside 0 to 1 and an output of another size are refused and record nothing.
void checkDissolve(rhi::Device& device) {
  const auto make = [&](std::uint32_t w, std::uint32_t h, const char* name) {
    rhi::TextureDesc d;
    d.fmt = rhi::Format::RGBA8Unorm;
    d.w = w;
    d.h = h;
    d.usage = rhi::UseRenderTarget | rhi::UseShaderRead | rhi::UseCopySrc;
    d.name = name;
    return device.createTexture(d);
  };
  const auto fill = [&](rhi::Texture& texture, const std::array<float, 4>& colour) {
    rhi::CommandList* cl = device.begin();
    cl->use(&texture, rhi::UseRenderTarget);
    cl->clearColor(&texture, colour.data());
    device.wait(device.submit(cl));
  };
  const std::shared_ptr<rhi::Texture> over = make(32, 16, "dissolve over");
  const std::shared_ptr<rhi::Texture> output = make(32, 16, "dissolve output");
  MenuOverPass pass(device, over, MenuOverPass::Source::Opaque);
  fill(*over, {1.0f, 0.0f, 0.0f, 0.25f});   // a scene picture's alpha is not a coverage (the depth of field's mask): the opaque source ignores it
  const auto run = [&](float alpha) {
    fill(*output, {0.0f, 0.0f, 1.0f, 0.5f});
    rhi::CommandList* cl = device.begin();
    CHECK(pass.record(*cl, *output, alpha).ok());
    cl->use(output.get(), rhi::UseCopySrc);
    device.wait(device.submit(cl));
    const std::vector<std::uint8_t> pixels = readTexture(device, *output);
    return std::array<int, 4>{pixels[0], pixels[1], pixels[2], pixels[3]};
  };
  const std::array<int, 4> none = run(0.0f), quarter = run(0.25f), half = run(0.5f), whole = run(1.0f);
  CHECK(none[0] == 0 && none[2] == 255);
  CHECK(std::abs(quarter[0] - 64) <= 1 && std::abs(quarter[2] - 191) <= 1 && quarter[1] == 0);
  CHECK(std::abs(half[0] - 128) <= 1 && std::abs(half[2] - 128) <= 1);
  CHECK(whole[0] == 255 && whole[2] == 0);
  CHECK(std::abs(none[3] - 128) <= 1 && quarter[3] == none[3] && half[3] == none[3] && whole[3] == none[3]);   // the output's alpha stays (0.5 is 127 or 128 in 8 bits, by adapter)
  // A premultiplied picture (a menu's layer: colour already scaled by its coverage) at alpha 1 is added as it is: (0.5, 0, 0, 0.5) over blue gives (0.5, 0, 0.5).
  MenuOverPass layer(device, over);
  fill(*over, {0.5f, 0.0f, 0.0f, 0.5f});
  fill(*output, {0.0f, 0.0f, 1.0f, 1.0f});
  rhi::CommandList* lcl = device.begin();
  CHECK(layer.record(*lcl, *output).ok());
  lcl->use(output.get(), rhi::UseCopySrc);
  device.wait(device.submit(lcl));
  const std::vector<std::uint8_t> layered = readTexture(device, *output);
  CHECK(std::abs(layered[0] - 128) <= 1 && layered[1] == 0 && std::abs(layered[2] - 128) <= 1);
  rhi::CommandList* cl = device.begin();
  CHECK(!pass.record(*cl, *output, 1.5f).ok());
  CHECK(!pass.record(*cl, *output, std::nanf("")).ok());
  const std::shared_ptr<rhi::Texture> other = make(16, 16, "dissolve other");
  CHECK(!pass.record(*cl, *other, 0.5f).ok());
  device.submit(cl);
}

// What the resolve refuses: a plan made for another size, a history texture it does not have, and a plan that blends a history this pass never wrote (a history
// carried over from an older pass); and scene targets that are not what they claim.
void checkRefusals(rhi::Device& device) {
  Scene scene(device);
  TaaPass pass(device, scene.targets);
  rhi::CommandList* cl = device.begin();
  FrameConstants wrongSize = frameOf(0, true);
  wrongSize.renderWidth = kSize / 2;
  CHECK(!pass.record(*cl, TemporalFrame{planTaa(wrongSize, {}, {})}).ok());
  TaaPlan badIndex = planTaa(frameOf(0, true), {}, {});
  badIndex.constants.historyRead = 2;
  CHECK(!pass.record(*cl, TemporalFrame{badIndex}).ok());
  TaaHistory carried;  // a valid history of this size, from a pass that is gone
  carried.valid = true;
  carried.width = carried.height = kSize;
  CHECK(!pass.record(*cl, TemporalFrame{planTaa(frameOf(1, true), carried, {})}).ok());
  device.submit(cl);

  SceneTargets missing = scene.targets;
  missing.colour = nullptr;
  bool threw = false;
  try {
    TaaPass broken(device, missing);
  } catch (const rhi::Error&) {
    threw = true;
  }
  CHECK(threw);
}

int runOn(std::size_t adapter) {
  rhi::DeviceOptions options;
  options.adapter = std::to_string(adapter);
  options.debug = true;
  if (const char* dlss = std::getenv("KAMATA_DLSS_FOLDER")) options.vendorFilesDirectory = dlss;   // a developer's own copy of NVIDIA's files: DLAA is checked where it is set
  std::unique_ptr<rhi::Device> device;
  try {
    device = rhi::Device::create(rhi::builtBackend(), options);
  } catch (const rhi::Error& e) {
    const bool unsupported = e.code == rhi::kUnsupportedAdapter;
    std::printf("  %s: %s\n", unsupported ? "SKIP" : "ERROR", e.what());
    return unsupported ? 77 : 1;
  }
  std::printf("  %s\n", device->adapterName().c_str());
  const int failuresBefore = g_failures;
  try {
    const std::uint64_t first = checkStillGradient(*device);
    const std::uint64_t second = checkStillGradient(*device);
    CHECK(first == second);  // the same inputs, twice: the same pictures, bit for bit
    std::printf("    still gradient hash %016llx\n", static_cast<unsigned long long>(first));
    checkAntiAliasingSeam(*device);
    checkFsr(*device);
    checkFsrJitterSign(*device);
    checkFsrVectors(*device);
    checkFsrThenOurPass(*device);
    checkFsrResize(*device);
    checkFsrRefused(*device);
    checkUpscalerIdleRule(*device);
    checkDlaa(*device);
    checkMotion(*device);
    checkReactiveMask(*device);
    checkClip(*device);
    checkJitterSign(*device);
    checkCompose(*device);
    checkFade(*device);
    checkDissolve(*device);
    checkDepthOfField(*device);
    checkDepthOfFieldAtHighResolution(*device);
    measureDepthOfFieldAt4k(*device, "");
    checkFoldedDepthOfField(*device);
    checkRefusals(*device);
    device->flush();
  } catch (const rhi::Error& e) {
    std::printf("    ERROR: %s%s\n", e.what(), e.deviceLost ? " (the device was lost)" : "");
    return 1;
  }
  return g_failures == failuresBefore ? 0 : 1;
}

}  // namespace

int main() {
  theGridReferenceIsTheOldKernel();   // CPU only, before any adapter
  theCameraRangeIsRecovered();
  theCameraRangeOfTheFrontendProjection();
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
  std::printf(anyRan && worst == 0 ? "post_gpu: ok\n" : "post_gpu: not ok or skipped\n");
  return worst;
}
