#include "render/frame/menu_recorder.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "render/hud_pass/hud_pass.h"
#include "render/hud_pass/scale/hud_scale.h"
#include "render/menu_trail/course_card_trail_pass.h"
#include "render/menu_trail/menu_figure_pass.h"
#include "render/pass_names.h"
#include "render/post/hud_target.h"
#include "render/post/menu_over_pass.h"

namespace kamata::render {

namespace {

// What depends on the output's size: the HUD target the layer is drawn into and the pass that puts it over the output.
struct SizedMenu {
  SizedMenu(rhi::Device& device, std::uint32_t w, std::uint32_t h) : picture(makeHudTarget(device, w, h)), over(device, picture) {}
  std::shared_ptr<rhi::Texture> picture;
  MenuOverPass over;
  // The layer the HUD target holds, when its picture depends on the layer and the sheets alone (quads only); nothing when it does not.
  std::optional<Layer2d> cached;
};

// The most quads of a layer a copy is kept of.
constexpr std::size_t kMaxCachedQuads = 512;

}  // namespace

struct MenuRecorder::Impl {
  Impl(rhi::Device& d, std::span<const assets::HudSheet> sheets, unsigned slots) : device(d), sheets(std::make_shared<HudSheets>(d, sheets)), pass(d, this->sheets, slots), fences(slots, 0) {}
  rhi::Device& device;
  std::shared_ptr<HudSheets> sheets;   // shared with the pass; this recorder alone replaces one
  HudPass pass;
  std::unique_ptr<SizedMenu> sized;
  std::unique_ptr<CourseCardTrailPass> trail;   // made at the first draw that brings a trail record (most menus never do)
  std::unique_ptr<MenuFigurePass> figure;       // made at the first draw that brings a figure (the main menu)
  std::vector<std::uint64_t> fences;   // the last menu to use each slot of the pass's buffers
  std::uint64_t menus = 0;
  std::uint64_t reused = 0;   // layers the HUD target already held
  bool prepared = false;   // `prepare` drew a layer that `compose` has not put over an output yet

  core::Outcome<std::uint64_t> record(const Layer2d& layer, const CourseCardTrail* trailRecord, const MenuFigureDraw* figureRecord, bool newTick, bool clearFirst, rhi::Texture& output, std::uint32_t finalUse);
  core::Outcome<std::uint64_t> prepare(const Layer2d& layer, const CourseCardTrail& trailRecord, const MenuFigureDraw& figureRecord, bool newTick, std::uint32_t width, std::uint32_t height);
  core::Outcome<std::uint64_t> compose(bool clearFirst, rhi::Texture& output, std::uint32_t finalUse);

 private:
  void sizeFor(std::uint32_t width, std::uint32_t height);
  // The layer drawn into the HUD target on `cl`, with the trail's and figure's pictures it names: everything of a menu picture that does not touch the output. A failure is the message.
  core::Status recordLayer(rhi::CommandList& cl, unsigned slot, const Layer2d& layer, const CourseCardTrail* trailRecord, const MenuFigureDraw* figureRecord, bool newTick, std::uint32_t width, std::uint32_t height);
  // The list goes back as far as it was recorded.
  core::Outcome<std::uint64_t> refuse(rhi::CommandList& cl, unsigned slot, const std::string& message);
  // The layer put over `output`, cleared to black first when `clearFirst`.
  core::Status recordOver(rhi::CommandList& cl, bool clearFirst, rhi::Texture& output, std::uint32_t finalUse);
};

MenuRecorder::MenuRecorder(rhi::Device& device, std::span<const assets::HudSheet> sheets, unsigned frameSlots) : impl_(std::make_unique<Impl>(device, sheets, frameSlots)) {}

MenuRecorder::~MenuRecorder() = default;

std::uint64_t MenuRecorder::reusedLayers() const { return impl_->reused; }

void MenuRecorder::replaceSheet(std::size_t index, const assets::HudSheet& sheet) {
  Impl& m = *impl_;
  for (const std::uint64_t fence : m.fences) m.device.wait(fence);   // the GPU is done with every menu that read the sheets
  if (m.sized) m.sized->cached.reset();
  m.sheets->replace(index, sheet);
}

void MenuRecorder::releasePictures() {
  Impl& m = *impl_;
  for (const std::uint64_t fence : m.fences) m.device.wait(fence);   // the GPU is done with every menu that read them
  m.sized.reset();
  m.trail.reset();
  m.figure.reset();
  m.pass.releaseLayerPictures();
  m.prepared = false;
}

core::Outcome<std::uint64_t> MenuRecorder::draw(const Layer2d& layer, bool clearFirst, rhi::Texture& output, std::uint32_t finalUse) { return impl_->record(layer, nullptr, nullptr, false, clearFirst, output, finalUse); }

core::Outcome<std::uint64_t> MenuRecorder::draw(const Layer2d& layer, const CourseCardTrail& trail, const MenuFigureDraw& figure, bool newTick, bool clearFirst, rhi::Texture& output, std::uint32_t finalUse) {
  return impl_->record(layer, &trail, &figure, newTick, clearFirst, output, finalUse);
}

core::Outcome<std::uint64_t> MenuRecorder::prepare(const Layer2d& layer, const CourseCardTrail& trail, const MenuFigureDraw& figure, bool newTick, std::uint32_t width, std::uint32_t height) {
  return impl_->prepare(layer, trail, figure, newTick, width, height);
}

core::Outcome<std::uint64_t> MenuRecorder::compose(bool clearFirst, rhi::Texture& output, std::uint32_t finalUse) { return impl_->compose(clearFirst, output, finalUse); }

void MenuRecorder::Impl::sizeFor(std::uint32_t width, std::uint32_t height) {
  if (!sized || sized->picture->width() != width || sized->picture->height() != height) {
    if (sized) device.flush();   // the GPU is done with every list that used the old target before it is released
    sized = std::make_unique<SizedMenu>(device, width, height);
  }
}

core::Outcome<std::uint64_t> MenuRecorder::Impl::refuse(rhi::CommandList& cl, unsigned slot, const std::string& message) {
  cl.endScope();
  fences[slot] = device.submit(&cl);
  return core::Outcome<std::uint64_t>::failure(message);
}

core::Status MenuRecorder::Impl::recordLayer(rhi::CommandList& cl, unsigned slot, const Layer2d& layer, const CourseCardTrail* trailRecord, const MenuFigureDraw* figureRecord, bool newTick, std::uint32_t width, std::uint32_t height) {
  // The main menu's silhouette (a build has a card view or a figure, never both): a layer that names a bound picture and has a figure names the figure's.
  const bool figureShown = figureRecord != nullptr && !figureRecord->triangles.empty();
  if (figureShown && trailRecord != nullptr && trailRecord->drawn) return core::failed("menu recorder: a course card trail and a silhouette in one layer");
  // The course card's trail (K8 U6): advanced once a game tick, bound on every draw that may show it.
  std::array<std::uint32_t, 2> bound{};
  const bool usesBound = !figureShown && namesBoundPicture(layer);
  const bool trailShown = trailRecord != nullptr && (trailRecord->drawn || usesBound);
  // A tick alone says nothing about whether the layer changed, so the layer itself is compared.
  const bool cacheable = !figureShown && !usesBound && !trailShown && (!trailRecord || !trailRecord->reset) &&
                         layer.triangles.empty() && layer.quads.size() <= kMaxCachedQuads;
  if (cacheable && sized->cached == layer) {
    ++reused;
    return core::done();
  }
  sized->cached.reset();
  if (trailRecord != nullptr && (trailShown || trailRecord->reset)) {
    if (!trail) trail = std::make_unique<CourseCardTrailPass>(device, static_cast<std::uint32_t>(fences.size()));
    const std::uint32_t scale = hudLayerScaleFor(width, height, layer.width);
    if (newTick && trailRecord->reset) trail->reset();
    if (newTick && trailRecord->drawn) {
      if (auto s = trail->advance(cl, *trailRecord, scale, slot); !s.ok()) return s;
    }
    bound = trail->bind(cl, scale, trailRecord->width);
  }
  // The silhouette's coverage picture is drawn once a game tick (it has no history) and bound, as the layer's first picture, on every draw: a draw between two ticks shows the picture already drawn.
  if (figureShown) {
    if (!figure) figure = std::make_unique<MenuFigurePass>(device, static_cast<std::uint32_t>(fences.size()));
    const std::uint32_t scale = hudLayerScaleFor(width, height, layer.width);
    std::optional<std::uint32_t> picture = newTick ? std::nullopt : figure->bind(cl, scale, figureRecord->width);
    if (!picture) {
      const auto drawn = figure->draw(cl, *figureRecord, scale, slot);
      if (!drawn.ok()) return core::failed(drawn.error);
      picture = drawn.value;
    }
    bound[0] = *picture;
  }
  const std::span<const std::uint32_t> boundPictures = trailShown || figureShown ? std::span<const std::uint32_t>(bound) : std::span<const std::uint32_t>();
  auto result = pass.record(cl, *sized->picture, layer, slot, boundPictures);
  if (result.ok() && cacheable) sized->cached = layer;
  return result;
}

core::Status MenuRecorder::Impl::recordOver(rhi::CommandList& cl, bool clearFirst, rhi::Texture& output, std::uint32_t finalUse) {
  if (clearFirst) {
    cl.use(&output, rhi::UseRenderTarget);
    const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    cl.clearColor(&output, black);
  }
  if (auto s = sized->over.record(cl, output); !s.ok()) return s;
  cl.use(&output, finalUse);
  return core::done();
}

core::Outcome<std::uint64_t> MenuRecorder::Impl::record(const Layer2d& layer, const CourseCardTrail* trailRecord, const MenuFigureDraw* figureRecord, bool newTick, bool clearFirst, rhi::Texture& output, std::uint32_t finalUse) {
  using Result = core::Outcome<std::uint64_t>;
  sizeFor(output.width(), output.height());
  const unsigned slot = static_cast<unsigned>(menus % fences.size());
  device.wait(fences[slot]);   // the GPU is done with this slot's HUD buffers
  rhi::CommandList* cl = device.begin();
  cl->beginScope(kMenuPassName);   // so that the frame log's row for a menu is finished by its own list
  if (auto s = recordLayer(*cl, slot, layer, trailRecord, figureRecord, newTick, output.width(), output.height()); !s.ok()) return refuse(*cl, slot, s.error);
  if (auto s = recordOver(*cl, clearFirst, output, finalUse); !s.ok()) return refuse(*cl, slot, s.error);
  cl->endScope();
  const std::uint64_t fence = device.submit(cl);
  fences[slot] = fence;
  ++menus;
  return Result::success(fence);
}

core::Outcome<std::uint64_t> MenuRecorder::Impl::prepare(const Layer2d& layer, const CourseCardTrail& trailRecord, const MenuFigureDraw& figureRecord, bool newTick, std::uint32_t width, std::uint32_t height) {
  using Result = core::Outcome<std::uint64_t>;
  prepared = false;   // (a layer prepared and never composed, a picture that failed between, is dropped: the HUD target is drawn again unless it already holds the next layer)
  sizeFor(width, height);
  const unsigned slot = static_cast<unsigned>(menus % fences.size());
  device.wait(fences[slot]);   // the GPU is done with this slot's HUD buffers
  rhi::CommandList* cl = device.begin();
  cl->beginScope(kMenuPassName);
  if (auto s = recordLayer(*cl, slot, layer, &trailRecord, &figureRecord, newTick, width, height); !s.ok()) return refuse(*cl, slot, s.error);
  cl->endScope();
  const std::uint64_t fence = device.submit(cl);
  fences[slot] = fence;
  prepared = true;
  return Result::success(fence);
}

core::Outcome<std::uint64_t> MenuRecorder::Impl::compose(bool clearFirst, rhi::Texture& output, std::uint32_t finalUse) {
  using Result = core::Outcome<std::uint64_t>;
  if (!prepared || !sized || sized->picture->width() != output.width() || sized->picture->height() != output.height()) return Result::failure("menu recorder: no layer was prepared for this output");
  const unsigned slot = static_cast<unsigned>(menus % fences.size());
  rhi::CommandList* cl = device.begin();
  cl->beginScope(kMenuPassName);
  if (auto s = recordOver(*cl, clearFirst, output, finalUse); !s.ok()) return refuse(*cl, slot, s.error);
  cl->endScope();
  const std::uint64_t fence = device.submit(cl);
  fences[slot] = fence;   // (the later of the two lists: the slot's buffers are read by the first, the target by both)
  prepared = false;
  ++menus;
  return Result::success(fence);
}

}  // namespace kamata::render
