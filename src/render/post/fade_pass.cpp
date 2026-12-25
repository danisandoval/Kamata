#include "render/post/fade_pass.h"

#include "render/post/fullscreen.h"
#include "rhi/error.h"

#include "g_fade_ps.h"

namespace kamata::render {

namespace {

constexpr rhi::Layout kFadeLayout = rhi::makeLayout("fade", /*graphics*/ true, {rhi::constantsParam(0, 4)});

bool unit(float value) { return value >= 0.0f && value <= 1.0f; }   // false for a NaN

}  // namespace

struct FadePass::Impl {
  SceneTargets targets;
  std::shared_ptr<rhi::Pipeline> pipeline;
};

FadePass::FadePass(rhi::Device& device, const SceneTargets& targets) : impl_(std::make_unique<Impl>()) {
  if (const char* problem = sceneTargetsProblem(targets)) rhi::fail(rhi::kLimitExceeded, problem, __FILE__, __LINE__);
  Impl& m = *impl_;
  m.targets = targets;
  rhi::GraphicsDesc pipe = fullscreenPipeline(kFadeLayout, {"fade-ps", rhi::ShaderStage::Pixel, g_fade_ps, sizeof g_fade_ps});
  pipe.colorFormats[0] = rhi::Format::RGBA16F;
  pipe.blend[0] = {true, rhi::BlendFactor::SrcAlpha, rhi::BlendFactor::InvSrcAlpha, rhi::BlendFactor::Zero, rhi::BlendFactor::One, rhi::BlendOp::Add, rhi::BlendOp::Add, 0x7};   // colour only: the alpha stays
  m.pipeline = device.graphicsPipeline(pipe);
}

FadePass::~FadePass() = default;

core::Status FadePass::record(rhi::CommandList& cl, const ScreenFades& fades) {
  Impl& m = *impl_;
  bool any = false;
  auto first = fades.colour.begin();
  for (auto it = first; it != fades.colour.end(); ++it) {
    const auto& fade = *it;
    // An opaque fullscreen fade replaces all earlier RGB. No fade writes alpha.
    if (fade.w == 1.0f) first = it;
    if (!unit(fade.x) || !unit(fade.y) || !unit(fade.z) || !unit(fade.w)) return core::failed("a screen fade has a colour or an alpha outside 0 to 1");
    any = any || fade.w > 0.0f;
  }
  if (!any) return core::done();
  cl.use(m.targets.colour.get(), rhi::UseRenderTarget);
  rhi::PassDesc pass;
  pass.colors[0] = {m.targets.colour.get(), rhi::PassDesc::Keep, {}};
  cl.beginPass(pass);
  cl.bindLayout(kFadeLayout);
  cl.setPipeline(m.pipeline.get());
  cl.setViewport({0.0f, 0.0f, static_cast<float>(m.targets.width), static_cast<float>(m.targets.height)});
  cl.setScissor({0, 0, static_cast<std::int32_t>(m.targets.width), static_cast<std::int32_t>(m.targets.height)});
  for (auto it = first; it != fades.colour.end(); ++it) {
    const auto& fade = *it;
    if (!(fade.w > 0.0f)) continue;
    const float words[4] = {fade.x, fade.y, fade.z, fade.w};
    cl.setConstants(0, words, 4);
    cl.draw(3, 0);
  }
  cl.endPass();
  return core::done();
}

}  // namespace kamata::render
