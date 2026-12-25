#include "render/hud_pass/hud_pass.h"

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

#include "render/hud_pass/hud_pass_layout.h"
#include "render/hud_pass/scale/hud_bands.h"
#include "render/hud_pass/scale/hud_scale.h"
#include "render/pass_names.h"
#include "render/post/hud_target.h"
#include "render/targets/picture_upload.h"
#include "rhi/error.h"

#include "g_hud_ps.h"
#include "g_hud_ps_opaque.h"
#include "g_hud_ps_triangle.h"
#include "g_hud_ps_triangle_opaque.h"
#include "g_hud_ps_add.h"
#include "g_hud_ps_triangle_add.h"
#include "g_hud_ps_scale.h"
#include "g_hud_ps_triangle_scale.h"
#include "g_hud_ps_resolve_lean.h"
#include "g_hud_vs.h"
#include "g_hud_vs_resolve.h"
#include "g_hud_vs_triangle.h"

namespace kamata::render {
namespace {

// What the shader reads for one quad (hud.hlsl `GpuQuad`).
struct GpuQuad {
  float x, y, width, height;
  float u0, v0, u1, v1;
  float angle, pivotX, pivotY;
  std::uint32_t texture;
  float colour[4];
  std::uint32_t filter;
  float alphaRef;   // Layer2d version 7: the chip's alpha steps a pixel may have at most (`AlphaTest2d::LessEqual`); negative, no test
  float pad[2];
};
static_assert(sizeof(GpuQuad) == HUDPASS_FLOATS_PER_QUAD * sizeof(float), "the quad record is the shader's");

// What the shader reads for one triangle (hud.hlsl `GpuTriangle`).
struct GpuTriangle {
  float p[6];
  float colour[3][4];
  float uv[6];
  std::uint32_t texture;
  std::uint32_t filter;
  float pad[2];
};
static_assert(sizeof(GpuTriangle) == HUDPASS_FLOATS_PER_TRIANGLE * sizeof(float), "the triangle record is the shader's");
static_assert(HUDPASS_LAYER_HEIGHT == kLayer2dHeight && HUDPASS_SHOWN_ROWS == kLayer2dShownRows, "the shader maps the layer's space");
static_assert(kHudLayerRows == static_cast<std::uint32_t>(kLayer2dHeight), "the scale rule counts the layer's rows");
static_assert(HUDPASS_MAX_BOX_TAPS == kMaxBoxTaps, "the shader's resample has the pure function's taps");

struct RootConstants {
  std::uint32_t heapBase;
  float outputWidth, outputHeight;
  std::uint32_t firstItem;   // the first quad or triangle of the run
  float layerWidth;          // the layer's virtual width
};

constexpr std::size_t kBlendCount = 5;   // Blend2d's values: a pipeline of each
static_assert(static_cast<std::size_t>(Blend2d::AddColour) + 1 == kBlendCount, "a pipeline for every blend");

constexpr rhi::Layout kLayout = rhi::makeLayout("hud", /*graphics*/ true, {rhi::constantsParam(0, 5), rhi::bufferParam(0), rhi::bufferParam(1)});

rhi::GraphicsDesc pipelineFor(Blend2d blend, bool triangle) {
  rhi::GraphicsDesc d;
  d.layout = &kLayout;
  d.vs = triangle ? rhi::ShaderRef{"hud-vs-triangle", rhi::ShaderStage::Vertex, g_hud_vs_triangle, sizeof g_hud_vs_triangle} : rhi::ShaderRef{"hud-vs", rhi::ShaderStage::Vertex, g_hud_vs, sizeof g_hud_vs};
  d.depthFormat = rhi::Format::Unknown;
  d.depthStencil.depthTest = false;
  d.depthStencil.depthWrite = false;
  d.raster.cull = rhi::CullMode::None;
  d.colorFormats[0] = rhi::Format::RGBA8Unorm;
  rhi::BlendDesc& b = d.blend[0];
  switch (blend) {
    case Blend2d::Opaque:
      d.ps = triangle ? rhi::ShaderRef{"hud-ps-triangle-opaque", rhi::ShaderStage::Pixel, g_hud_ps_triangle_opaque, sizeof g_hud_ps_triangle_opaque} : rhi::ShaderRef{"hud-ps-opaque", rhi::ShaderStage::Pixel, g_hud_ps_opaque, sizeof g_hud_ps_opaque};
      break;
    case Blend2d::Alpha:   // the target is premultiplied: colour by the source alpha, alpha as it is, over what lies under
      d.ps = triangle ? rhi::ShaderRef{"hud-ps-triangle", rhi::ShaderStage::Pixel, g_hud_ps_triangle, sizeof g_hud_ps_triangle} : rhi::ShaderRef{"hud-ps", rhi::ShaderStage::Pixel, g_hud_ps, sizeof g_hud_ps};
      b = {true, rhi::BlendFactor::SrcAlpha, rhi::BlendFactor::InvSrcAlpha, rhi::BlendFactor::One, rhi::BlendFactor::InvSrcAlpha, rhi::BlendOp::Add, rhi::BlendOp::Add, 0xF};
      break;
    case Blend2d::Additive:   // colour by the source alpha added, the alpha left as it was
      d.ps = triangle ? rhi::ShaderRef{"hud-ps-triangle", rhi::ShaderStage::Pixel, g_hud_ps_triangle, sizeof g_hud_ps_triangle} : rhi::ShaderRef{"hud-ps", rhi::ShaderStage::Pixel, g_hud_ps, sizeof g_hud_ps};
      b = {true, rhi::BlendFactor::SrcAlpha, rhi::BlendFactor::One, rhi::BlendFactor::Zero, rhi::BlendFactor::One, rhi::BlendOp::Add, rhi::BlendOp::Add, 0xF};
      break;
    case Blend2d::Scale:   // under * (2 * a): the shader writes a in the three colour channels and the blend is source * under + under * source (a factor above one cannot be a blend factor of an 8-bit target); the alpha channel stays
      d.ps = triangle ? rhi::ShaderRef{"hud-ps-triangle-scale", rhi::ShaderStage::Pixel, g_hud_ps_triangle_scale, sizeof g_hud_ps_triangle_scale} : rhi::ShaderRef{"hud-ps-scale", rhi::ShaderStage::Pixel, g_hud_ps_scale, sizeof g_hud_ps_scale};
      b = {true, rhi::BlendFactor::DestColor, rhi::BlendFactor::SrcColor, rhi::BlendFactor::Zero, rhi::BlendFactor::One, rhi::BlendOp::Add, rhi::BlendOp::Add, 0xF};
      break;
    case Blend2d::AddColour:   // colour + under, the shader writes the colour as it is and the alpha channel stays
      d.ps = triangle ? rhi::ShaderRef{"hud-ps-triangle-add", rhi::ShaderStage::Pixel, g_hud_ps_triangle_add, sizeof g_hud_ps_triangle_add} : rhi::ShaderRef{"hud-ps-add", rhi::ShaderStage::Pixel, g_hud_ps_add, sizeof g_hud_ps_add};
      b = {true, rhi::BlendFactor::One, rhi::BlendFactor::One, rhi::BlendFactor::Zero, rhi::BlendFactor::One, rhi::BlendOp::Add, rhi::BlendOp::Add, 0xF};
      break;
  }
  return d;
}

// An axis-aligned quad with its edges on the layer's pixel grid, so that at any scale each layer pixel is an exact block of the layer's picture (hud_scale.h). A turned quad keeps its
// place: its edges are not on the grid whatever is done to them.
Quad2d snapped(Quad2d quad) {
  if (quad.angle != 0.0f) return quad;
  const HudRect rect = hudSnapRect({quad.x, quad.y, quad.width, quad.height});
  quad.x = rect.x;
  quad.y = rect.y;
  quad.width = rect.width;
  quad.height = rect.height;
  return quad;
}

using PipelineSet = std::shared_ptr<rhi::Pipeline>[kBlendCount];   // a pipeline of each blend

// The layer's own picture: the game's 640 x 448 screen times a whole number (one for a target up to 448 lines high, so the layer is drawn at the game's resolution and then scaled to
// the output as the original's picture was, at 597 x 448 included), kept for the scale the target last needed. One per slot of the buffers (a frame in flight and its view): the views of one frame are
// recorded into one list, so a view whose target needs another picture (the rear mirror's small one beside the whole picture's) must not remake the one an earlier view of the list still reads (found with the rear mirror's prototype: the device was lost at 1920 x 1080).
struct LayerPicture {
  std::uint32_t scale = 0, width = 0;
  std::shared_ptr<rhi::Texture> picture;
  std::shared_ptr<rhi::DescriptorSet> set;
};

// The sheet slot each quad and each triangle of a layer reads its texture from (`HUDPASS_NO_TEXTURE` for none).
struct SheetSlots {
  std::vector<std::uint32_t> quads;
  std::vector<std::uint32_t> triangles;
};

// Every quad and triangle is checked before any is written: a refusal touches nothing.
core::Status sheetSlotsOf(const HudSheets& sheets, const Layer2d& layer, std::span<const std::uint32_t> boundPictures, SheetSlots& slots) {
  const auto sheetOf = [&](TextureId id, std::uint32_t& sheet) {
    sheet = HUDPASS_NO_TEXTURE;
    if (id == kNoTexture) return true;
    if (isBoundPicture(id)) {   // the shader reads `gHeapBase + HUDPASS_SLOT_TEXTURE + texture` of the bindless heap: a bound picture's own heap index, written relative to the sheets' (modulo 2^32)
      const std::uint32_t index = boundPictureIndex(id);
      if (index >= boundPictures.size()) return false;
      sheet = boundPictures[index] - (sheets.baseIndex() + HUDPASS_SLOT_TEXTURE);
      return true;
    }
    sheet = static_cast<std::uint32_t>(id) - static_cast<std::uint32_t>(kFirstHudTexture);
    return isHudTexture(id) && sheet < sheets.count();
  };
  slots.quads.assign(layer.quads.size(), HUDPASS_NO_TEXTURE);
  for (std::size_t i = 0; i < layer.quads.size(); ++i) {
    if (!sheetOf(layer.quads[i].texture, slots.quads[i])) return core::failed("hud pass: quad " + std::to_string(i) + " names a texture the pass does not hold");
  }
  slots.triangles.assign(layer.triangles.size(), HUDPASS_NO_TEXTURE);
  for (std::size_t i = 0; i < layer.triangles.size(); ++i) {
    if (!sheetOf(layer.triangles[i].texture, slots.triangles[i])) return core::failed("hud pass: triangle " + std::to_string(i) + " names a texture the pass does not hold");
  }
  return core::done();
}

void writeQuads(rhi::Buffer& buffer, const Layer2d& layer, const std::vector<std::uint32_t>& textures) {
  auto* out = reinterpret_cast<GpuQuad*>(buffer.mapped());
  for (std::size_t i = 0; i < layer.quads.size(); ++i) {
    const Quad2d q = snapped(layer.quads[i]);
    out[i] = {q.x, q.y, q.width, q.height, q.u0, q.v0, q.u1, q.v1, q.angle, q.pivotX, q.pivotY, textures[i], {q.colour.red, q.colour.green, q.colour.blue, q.colour.alpha}, q.filter == Filter2d::Point ? HUDPASS_FILTER_POINT : 0u,
              q.alphaTest == AlphaTest2d::LessEqual ? static_cast<float>(q.alphaRef) : -1.0f, {}};
  }
}

void writeTriangles(rhi::Buffer& triangleBuffer, const Layer2d& layer, const std::vector<std::uint32_t>& triangleTextures) {
  auto* triangleOut = reinterpret_cast<GpuTriangle*>(triangleBuffer.mapped());
  for (std::size_t i = 0; i < layer.triangles.size(); ++i) {
    const Triangle2d& t = layer.triangles[i];
    const auto rgba = [](const Rgba& c) { return std::array<float, 4>{c.red, c.green, c.blue, c.alpha}; };
    GpuTriangle& g = triangleOut[i];
    g = {{t.x0, t.y0, t.x1, t.y1, t.x2, t.y2}, {}, {t.u0, t.v0, t.u1, t.v1, t.u2, t.v2}, triangleTextures[i], t.filter == Filter2d::Point ? HUDPASS_FILTER_POINT : 0u, {}};
    const std::array<float, 4> c0 = rgba(t.colour0), c1 = rgba(t.colour1), c2 = rgba(t.colour2);
    std::copy(c0.begin(), c0.end(), g.colour[0]);
    std::copy(c1.begin(), c1.end(), g.colour[1]);
    std::copy(c2.begin(), c2.end(), g.colour[2]);
  }
}

// The layer's picture for this target (made again when the target needs another whole multiple, or the layer another width).
void ensureLayerPicture(rhi::Device& device, LayerPicture& slot, std::uint32_t scale, std::uint32_t pictureWidth) {
  if (slot.scale != scale || slot.width != pictureWidth) {
    // The earlier picture and its set may still be read by a frame in flight: the device keeps them until the GPU is past this point.
    if (slot.picture) device.retire(slot.picture);
    if (slot.set) device.retire(slot.set);
    rhi::TextureDesc d;
    d.fmt = rhi::Format::RGBA8Unorm;
    d.w = pictureWidth;
    d.h = scale * static_cast<std::uint32_t>(kLayer2dHeight);
    d.usage = rhi::UseRenderTarget | rhi::UseShaderRead;
    d.name = "hud layer";
    slot.picture = device.createTexture(d);
    slot.set = device.createDescriptorSet(HUDPASS_SLOT_TEXTURE + 1, "hud layer");
    slot.set->set(HUDPASS_SLOT_TEXTURE, slot.picture.get());
    slot.scale = scale;
    slot.width = pictureWidth;
  }
}

// What the layer's pass reads: its two buffers, the sheets' heap base and the pipelines of each blend, for quads and for triangles.
struct LayerDraw {
  rhi::Buffer& quadBuffer;
  rhi::Buffer& triangleBuffer;
  std::uint32_t sheetsBase;
  const PipelineSet& quadPipelines;
  const PipelineSet& trianglePipelines;
};

// The layer into its own picture: the quads and triangles in the layer's order, a draw per run of one blend.
void recordLayerPass(rhi::CommandList& cl, const LayerDraw& draw, const Layer2d& layer, rhi::Texture& layerPicture) {
  cl.use(&layerPicture, rhi::UseRenderTarget);
  cl.use(&draw.quadBuffer, rhi::UseShaderRead);
  cl.use(&draw.triangleBuffer, rhi::UseShaderRead);
  cl.beginPass(hudPass(layerPicture));
  cl.bindLayout(kLayout);
  cl.setViewport({0.0f, 0.0f, static_cast<float>(layerPicture.width()), static_cast<float>(layerPicture.height())});
  cl.setScissor({0, 0, static_cast<std::int32_t>(layerPicture.width()), static_cast<std::int32_t>(layerPicture.height())});
  cl.setBuffer(0, &draw.quadBuffer);
  cl.setBuffer(1, &draw.triangleBuffer);
  // A run of the same blend at a time (a draw per run: the order is the layer's and the blend is a pipeline's), quads [first, end) or triangles [first, end).
  const auto drawRuns = [&](const auto& items, std::size_t first, std::size_t end, const PipelineSet& pipelines, std::uint32_t vertices) {
    while (first < end) {
      std::size_t runEnd = first + 1;
      while (runEnd < end && items[runEnd].blend == items[first].blend) ++runEnd;
      cl.setPipeline(pipelines[static_cast<std::size_t>(items[first].blend)].get());
      const RootConstants constants{draw.sheetsBase, static_cast<float>(layerPicture.width()), static_cast<float>(layerPicture.height()), static_cast<std::uint32_t>(first), layer.width};
      cl.setConstants(0, &constants, 5);
      cl.draw(vertices, 0, static_cast<std::uint32_t>(runEnd - first));
      first = runEnd;
    }
  };
  // In segments (Layer2d): the quads before the next triangle's `quadsBefore`, then the triangles that share it, and so on; the triangles of `kAfterAllQuads` (or the quad count) come after the
  // last quad. A layer whose triangles are all of the default draws every quad and then every triangle, as before version 4.
  const std::size_t quadCount = layer.quads.size();
  const auto placeOf = [&](const Triangle2d& t) { return std::min<std::size_t>(t.quadsBefore, quadCount); };   // `trianglesInOrder` holds: non-decreasing, at most the count or the default
  std::size_t quad = 0, triangle = 0;
  while (quad < quadCount || triangle < layer.triangles.size()) {
    const std::size_t place = triangle < layer.triangles.size() ? placeOf(layer.triangles[triangle]) : quadCount;
    drawRuns(layer.quads, quad, place, draw.quadPipelines, 6);
    quad = place;
    std::size_t end = triangle;
    while (end < layer.triangles.size() && placeOf(layer.triangles[end]) == place) ++end;
    drawRuns(layer.triangles, triangle, end, draw.trianglePipelines, 3);
    triangle = end;
  }
  cl.endPass();
}

// The layer's picture to the HUD target, shown 4:3 and centred (the target is cleared: outside the shown width it is transparent).
// Where the layer allows it, only the rows its quads can reach are drawn, the rest stay the pass's clear (the same values: `hudResolveBands`); otherwise the whole target.
void recordResolve(rhi::CommandList& cl, rhi::Texture& hud, rhi::Texture& layerPicture, const LayerPicture& slot, rhi::Pipeline& resolvePipeline, const Layer2d& layer, const HudBands* bands) {
  cl.use(&layerPicture, rhi::UseShaderRead);
  cl.use(&hud, rhi::UseRenderTarget);
  cl.beginPass(hudPass(hud));
  cl.bindLayout(kLayout);
  cl.setViewport({0.0f, 0.0f, static_cast<float>(hud.width()), static_cast<float>(hud.height())});
  cl.setPipeline(&resolvePipeline);
  const RootConstants resolve{slot.set->baseIndex(), static_cast<float>(hud.width()), static_cast<float>(hud.height()), 0, layer.width};
  cl.setConstants(0, &resolve, 5);
  const rhi::Rect whole{0, 0, static_cast<std::int32_t>(hud.width()), static_cast<std::int32_t>(hud.height())};
  if (!bands) {
    cl.setScissor(whole);
    cl.draw(3, 0);
  } else {
    for (std::size_t i = 0; i < bands->count; ++i) {
      cl.setScissor({0, static_cast<std::int32_t>(bands->rows[i].first), whole.right, static_cast<std::int32_t>(bands->rows[i].end)});
      cl.draw(3, 0);
    }
    cl.setScissor(whole);   // a command list keeps its scissor across passes (the RHI's state): a later pass that sets none must not inherit a band
  }
  cl.endPass();
}

}  // namespace

struct HudSheets::Impl {
  rhi::Device* device = nullptr;
  std::vector<std::shared_ptr<rhi::Texture>> textures;
  std::shared_ptr<rhi::DescriptorSet> set;
};

HudSheets::HudSheets(rhi::Device& device, std::span<const assets::HudSheet> sheets) : impl_(std::make_unique<Impl>()) {
  Impl& m = *impl_;
  m.device = &device;
  std::vector<PictureView> views;
  for (const assets::HudSheet& sheet : sheets) views.push_back({sheet.width, sheet.height, sheet.rgba});
  m.textures = uploadPictures(device, views, "hud sheet");
  m.set = device.createDescriptorSet(HUDPASS_SLOT_TEXTURE + static_cast<std::uint32_t>(std::max<std::size_t>(sheets.size(), 1)), "hud sheets");
  for (std::size_t i = 0; i < sheets.size(); ++i) m.set->set(HUDPASS_SLOT_TEXTURE + static_cast<std::uint32_t>(i), m.textures[i].get());
}

HudSheets::~HudSheets() = default;

std::size_t HudSheets::count() const { return impl_->textures.size(); }
std::uint32_t HudSheets::baseIndex() const { return impl_->set->baseIndex(); }

void HudSheets::replace(std::size_t index, const assets::HudSheet& sheet) {
  Impl& m = *impl_;
  if (index >= m.textures.size()) rhi::fail(rhi::kLimitExceeded, "HudSheets::replace: no such sheet", __FILE__, __LINE__);
  updatePicture(*m.device, *m.textures[index], {sheet.width, sheet.height, sheet.rgba});
}

void HudSheets::retire(std::uint64_t afterFence) const {
  const Impl& m = *impl_;
  for (const auto& texture : m.textures) m.device->retire(texture, afterFence);
  if (m.set) m.device->retire(m.set, afterFence);
}

struct HudPass::Impl {
  rhi::Device* device = nullptr;
  std::shared_ptr<const HudSheets> sheets;
  std::shared_ptr<rhi::Pipeline> pipelines[kBlendCount];           // quads, by blend
  std::shared_ptr<rhi::Pipeline> trianglePipelines[kBlendCount];   // triangles, by blend
  std::vector<std::shared_ptr<rhi::Buffer>> quadBuffers;
  std::vector<std::shared_ptr<rhi::Buffer>> triangleBuffers;
  std::shared_ptr<rhi::Pipeline> resolvePipeline;   // the layer's picture to the HUD target
  std::vector<LayerPicture> layerPictures;   // the layer's own pictures, one per slot of the buffers
};

HudPass::HudPass(rhi::Device& device, std::span<const assets::HudSheet> sheets, std::uint32_t framesInFlight) : HudPass(device, std::make_shared<const HudSheets>(device, sheets), framesInFlight) {}

HudPass::HudPass(rhi::Device& device, std::shared_ptr<const HudSheets> sheets, std::uint32_t framesInFlight) : impl_(std::make_unique<Impl>()) {
  Impl& m = *impl_;
  m.device = &device;
  m.sheets = std::move(sheets);
  if (framesInFlight == 0) rhi::fail(rhi::kLimitExceeded, "hud pass: no frame in flight", __FILE__, __LINE__);
  {
    rhi::GraphicsDesc d;
    d.layout = &kLayout;
    d.vs = {"hud-vs-resolve", rhi::ShaderStage::Vertex, g_hud_vs_resolve, sizeof g_hud_vs_resolve};
    // The resample with no array of weights (`boxResolveShownLean`: a tile-based GPU kept the array in memory), the same arithmetic as the logo's `boxResolveShown`.
    d.ps = {"hud-ps-resolve-lean", rhi::ShaderStage::Pixel, g_hud_ps_resolve_lean, sizeof g_hud_ps_resolve_lean};
    d.depthFormat = rhi::Format::Unknown;
    d.depthStencil.depthTest = false;
    d.depthStencil.depthWrite = false;
    d.raster.cull = rhi::CullMode::None;
    d.colorFormats[0] = rhi::Format::RGBA8Unorm;
    m.resolvePipeline = device.graphicsPipeline(d);
  }
  for (const Blend2d blend : {Blend2d::Opaque, Blend2d::Alpha, Blend2d::Additive, Blend2d::Scale, Blend2d::AddColour}) {
    m.pipelines[static_cast<std::size_t>(blend)] = device.graphicsPipeline(pipelineFor(blend, false));
    m.trianglePipelines[static_cast<std::size_t>(blend)] = device.graphicsPipeline(pipelineFor(blend, true));
  }
  for (std::uint32_t f = 0; f < framesInFlight; ++f) {
    rhi::BufferDesc d;
    d.bytes = std::uint64_t{kMaxQuads2d} * sizeof(GpuQuad);
    d.mem = rhi::Memory::Upload;
    d.usage = rhi::UseShaderRead;
    d.stride = sizeof(GpuQuad);
    d.name = "hud quads";
    m.quadBuffers.push_back(device.createBuffer(d));
    rhi::BufferDesc t;
    t.bytes = std::uint64_t{kMaxTriangles2d} * sizeof(GpuTriangle);
    t.mem = rhi::Memory::Upload;
    t.usage = rhi::UseShaderRead;
    t.stride = sizeof(GpuTriangle);
    t.name = "hud triangles";
    m.triangleBuffers.push_back(device.createBuffer(t));
  }
  m.layerPictures.resize(framesInFlight);
}

HudPass::~HudPass() = default;

void HudPass::releaseLayerPictures() {
  Impl& m = *impl_;
  const std::uint64_t fence = m.device->mark();   // one for all the slots
  for (LayerPicture& slot : m.layerPictures) {
    if (slot.picture) m.device->retire(slot.picture, fence);
    if (slot.set) m.device->retire(slot.set, fence);
    slot = LayerPicture{};   // (scale 0: the next record makes it)
  }
}

void HudPass::useSheets(std::shared_ptr<const HudSheets> sheets) {
  if (!sheets) rhi::fail(rhi::kLimitExceeded, "hud pass: no sheets", __FILE__, __LINE__);
  impl_->sheets = std::move(sheets);
}

core::Status HudPass::record(rhi::CommandList& cl, rhi::Texture& hud, const Layer2d& layer, std::uint32_t frame, std::span<const std::uint32_t> boundPictures) {
  Impl& m = *impl_;
  if (boundPictures.size() > kBoundPictures) return core::failed("hud pass: more bound pictures than the layer can name");
  if (!withinCapacity(layer)) return core::failed("hud pass: " + std::to_string(layer.quads.size()) + " quads and " + std::to_string(layer.triangles.size()) + " triangles are more than the " + std::to_string(kMaxQuads2d) + " and " + std::to_string(kMaxTriangles2d) + " the buffers hold");
  if (hud.desc().fmt != rhi::Format::RGBA8Unorm) return core::failed("hud pass: the target is not RGBA8");
  if (!trianglesInOrder(layer)) return core::failed("hud pass: the layer's triangles are out of order among its quads (a quadsBefore that goes back or names quads the layer lacks)");
  SheetSlots slots;
  if (const core::Status checked = sheetSlotsOf(*m.sheets, layer, boundPictures, slots); !checked.ok()) return checked;
  if (!validLayer2dWidth(layer.width)) return core::failed("hud pass: the layer's width " + std::to_string(layer.width) + " is outside " + std::to_string(static_cast<int>(kLayer2dWidth)) + " to " + std::to_string(static_cast<int>(kLayer2dMaxWidth)));
  const std::uint32_t scale = hudLayerScaleFor(hud.width(), hud.height(), layer.width);
  const std::uint32_t pictureWidth = hudLayerPictureWidth(layer.width, scale);
  constexpr std::uint32_t kLargestTexture = 16384;   // Direct3D 12's texture size limit
  if (pictureWidth > kLargestTexture) return core::failed("hud pass: the layer's picture would be " + std::to_string(pictureWidth) + " wide, over " + std::to_string(kLargestTexture));

  HudBands bands;
  const bool banded = hudResolveBands(layer, hud.width(), hud.height(), bands);
  if (banded && bands.count == 0) {   // No resolve draw will read the intermediate picture. Only the transparent clear reaches the output.
    cl.beginScope(kHudPassName);
    cl.use(&hud, rhi::UseRenderTarget);
    cl.beginPass(hudPass(hud));
    cl.endPass();
    cl.endScope();
    return core::done();
  }
  rhi::Buffer& buffer = *m.quadBuffers[frame % m.quadBuffers.size()];
  writeQuads(buffer, layer, slots.quads);
  rhi::Buffer& triangleBuffer = *m.triangleBuffers[frame % m.triangleBuffers.size()];
  writeTriangles(triangleBuffer, layer, slots.triangles);

  LayerPicture& slot = m.layerPictures[frame % m.layerPictures.size()];
  ensureLayerPicture(*m.device, slot, scale, pictureWidth);
  rhi::Texture& layerPicture = *slot.picture;

  cl.beginScope(kHudPassName);
  recordLayerPass(cl, {buffer, triangleBuffer, m.sheets->baseIndex(), m.pipelines, m.trianglePipelines}, layer, layerPicture);
  recordResolve(cl, hud, layerPicture, slot, *m.resolvePipeline, layer, banded ? &bands : nullptr);
  cl.endScope();
  return core::done();
}

}  // namespace kamata::render
