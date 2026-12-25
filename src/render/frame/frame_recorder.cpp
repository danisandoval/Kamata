#include "render/frame/frame_recorder.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "core/profile.h"
#include "render/execute/executor.h"
#include "render/execute/readback.h"
#include "render/frontend/frame_views.h"
#include "render/hud_pass/hud_pass.h"
#include "render/pass_names.h"
#include "render/post/compose_pass.h"
#include "render/post/dof_pass.h"
#include "render/post/fade_pass.h"
#include "render/post/grade_pass.h"
#include "render/post/hud_target.h"
#include "render/post/overlay_pass.h"
#include "render/post/plan/taa_plan.h"
#include "render/post/anti_aliasing.h"
#include "rhi/error.h"
#include "render/targets/scene_targets.h"

namespace kamata::render {

namespace {

std::atomic<AntiAliasingFallbackSink>& fallbackSink() {
  static std::atomic<AntiAliasingFallbackSink> sink{nullptr};
  return sink;
}

// The scopes of one list (the GPU time, the PIX events and the Tracy zones; rhi/gpu.h kMaxScopesPerList): the frame's span, and per view every scope its pictures can open, counted at their worst (a mirrored view is a view
// of the split frame like the others). A scope is one `beginScope`, so the scene's pass counts once for each time it is ended and begun again:
//   skin 1 (a character scene's) + the debug view 1 (the ray-tracing check picture) + the TLAS build 1 + the scene 4 (the first run, after the lights' first phase, after the shadow volume's place, after the reflective
//   environment passes) + the lights' and sun's passes 3 (first phase, sun, second phase) + the ray-traced reflections 1 (the environment passes, one run: the two are adjacent) + the resolve or the vendor anti-aliasing 1
//   (one of them) + the HUD 2 (the pre-grade layer and the layer) + the compose 1 + the post passes' 1 (the cinematic's layer, the grade, the depth of field and the fades).
constexpr std::uint32_t kScopesPerView = 1 + 1 + 1 + 4 + 3 + 1 + 1 + 2 + 1 + 1;
constexpr std::uint32_t kFrameSpanScopes = 1;
static_assert(kFrameSpanScopes + view::kMaxViews * kScopesPerView <= rhi::kMaxScopesPerList, "a split frame must stay under the scopes one list may hold: raise rhi::kMaxScopesPerList");

constexpr const char* kReleasedUse = "the recorder was released (FrameRecorder::noteGpuDone): it records nothing more";

// What depends on the picture's size: rebuilt as a whole when the size changes (the passes hold the targets they were made over).
struct SizedPasses {
  // `aa` is the recorder's effective mode and `upscaler` the device's vendor resolve (null for Taa); the pass names its own view in it.
  SizedPasses(rhi::Device& d, std::uint32_t w, std::uint32_t h, AntiAliasing aa, rhi::TemporalUpscaler* upscaler)
      : device(d), targets(makeSceneTargets(d, w, h)), grade(d, targets), dof(d, targets), fade(d, targets), taa(makeAntiAliasing(d, targets, aa, upscaler)), hud(makeHudTarget(d, w, h)), compose(d, taa->pictures(), hud) {}

  // The pre-grade layer's picture (premultiplied, as the HUD target) and the pass that lays it over the scene: made on the first frame whose stream has a pre-grade layer, so a race (which has none) holds no
  // full-size target for it (D919).
  struct OverlayLayer {
    OverlayLayer(rhi::Device& d, const SceneTargets& targets, std::uint32_t w, std::uint32_t h) : picture(makeHudTarget(d, w, h)), pass(d, targets, picture) {}
    std::shared_ptr<rhi::Texture> picture;
    OverlayPass pass;
  };
  OverlayLayer& overlayLayer() {
    if (!overlay) overlay.emplace(device, targets, targets.width, targets.height);
    return *overlay;
  }

  rhi::Device& device;

  SceneTargets targets;
  GradePass grade;
  DofPass dof;
  FadePass fade;
  std::unique_ptr<AntiAliasingPass> taa;   // the temporal resolve of the recorder's effective mode (the own TAA until a vendor half exists)
  core::Nanoseconds lastResolve = -1;      // the recorder's clock at this picture's last resolve (-1: none yet): the frame's delta time
  std::shared_ptr<rhi::Texture> hud;
  bool hudBlank = false;   // the HUD target holds nothing (the last pass over it was a layer with no quad and no triangle): the next empty layer needs no pass to clear it again (the menus' scene pictures draw their layer elsewhere)
  ComposePass compose;
  std::optional<OverlayLayer> overlay;   // after the passes that hold the targets: released before them
  std::uint64_t user = 0;   // the recorder that drew with the part last (`FrameRecorder::Impl::id`; `FrameTargetPool`: another's picture is in the history pictures)
};

}  // namespace

class FrameTargetPool {
 public:
  // The part of `w` x `h` with the resolve `aa` (and its upscaler, null for Taa) that a recorder of the pool holds, or none.
  std::shared_ptr<SizedPasses> find(std::uint32_t w, std::uint32_t h, AntiAliasing aa, const rhi::TemporalUpscaler* upscaler) {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::erase_if(parts_, [](const auto& entry) { return entry.second.expired(); });
    const auto found = parts_.find(Key{w, h, aa, upscaler});
    std::shared_ptr<SizedPasses> part = found == parts_.end() ? nullptr : found->second.lock();
    if (part && part->taa->failed()) return nullptr;   // a vendor part that failed holds another recorder's last picture: never handed out (its recorders leave it after their next picture)
    return part;
  }
  void add(std::uint32_t w, std::uint32_t h, AntiAliasing aa, const rhi::TemporalUpscaler* upscaler, const std::shared_ptr<SizedPasses>& part) {
    const std::lock_guard<std::mutex> lock(mutex_);
    parts_[Key{w, h, aa, upscaler}] = part;
  }

 private:
  using Key = std::tuple<std::uint32_t, std::uint32_t, AntiAliasing, const rhi::TemporalUpscaler*>;
  std::mutex mutex_;   // (the pool is the submit thread's; the lock is cheap insurance for a recorder made on another thread)
  std::map<Key, std::weak_ptr<SizedPasses>> parts_;
};

std::shared_ptr<FrameTargetPool> makeFrameTargetPool() { return std::make_shared<FrameTargetPool>(); }

struct FrameRecorder::Impl {
  Impl(rhi::Device& d, const Scene& scene, std::span<const assets::HudSheet> hudSheets, std::uint32_t w, std::uint32_t h, const core::Clock& c, unsigned slots, AntiAliasing aaMode,
       std::shared_ptr<FrameTargetPool> targets)
      : device(d), clock(c), executor(d, scene, slots * view::kMaxViews), sheets(std::make_shared<const HudSheets>(d, hudSheets)), hudPass(d, sheets, slots * view::kMaxViews), preGradePass(d, sheets, slots * view::kMaxViews),
        upscaler(makeUpscaler(d, aaMode, aaNote)), aa(upscaler ? aaMode : AntiAliasing::Taa), pool(std::move(targets)), sized(makeMain(w, h)), fences(slots, 0) {}

  // The device's vendor resolve a requested mode needs (shared with every other recorder); null for Taa and where the device cannot make it (the reason is the device's: the mode is then Taa).
  static rhi::TemporalUpscaler* makeUpscaler(rhi::Device& d, AntiAliasing requested, std::string& note) {
    if (requested == AntiAliasing::Taa) return nullptr;
    std::string why;
    rhi::TemporalUpscaler* found = d.upscaler(requested == AntiAliasing::Dlaa ? rhi::UpscalerKind::Dlss : rhi::UpscalerKind::Fsr, why);
    if (!found) note = why.empty() ? "the device made no upscaler" : why;
    return found;
  }
  // A sized part. When the vendor resolve cannot be prepared for it (the upscaler refuses the size, a context does not start) the recorder falls back to the own
  // TAA for good: `aa` becomes Taa, `aaNote` says why, and this part and every part made after it use the TAA. That holds for the first part and for any later one (a resize, a
  // split view, the second picture), so nothing throws for a vendor failure. Parts already made with the vendor resolve keep it until their size changes and they are made again.
  // A device loss is not a fallback and is rethrown.
  std::unique_ptr<SizedPasses> makeSized(std::uint32_t w, std::uint32_t h) {
    if (aa != AntiAliasing::Taa) {
      try {
        return std::make_unique<SizedPasses>(device, w, h, aa, upscaler);
      } catch (const rhi::Error& e) {
        if (e.deviceLost) throw;
        aaNote = e.what();
        aa = AntiAliasing::Taa;
      }
    }
    return std::make_unique<SizedPasses>(device, w, h, AntiAliasing::Taa, nullptr);
  }
  // The one-picture part: the pool's of this size and resolve when the recorder shares one (`shareTargets`) and a recorder of it holds one, else made (and, with a pool, given to it).
  std::shared_ptr<SizedPasses> makeMain(std::uint32_t w, std::uint32_t h) {
    if (!pool) return makeSized(w, h);
    if (auto found = pool->find(w, h, aa, aa == AntiAliasing::Taa ? nullptr : upscaler)) return found;
    const AntiAliasing asked = aa;
    std::shared_ptr<SizedPasses> made = makeSized(w, h);   // (the vendor resolve may fail here: `aa` is then Taa, and the part is the TAA's)
    if (aa != asked) {   // fell back: the pool may already hold the TAA's part of this size
      if (auto found = pool->find(w, h, aa, nullptr)) return found;
    }
    pool->add(w, h, aa, aa == AntiAliasing::Taa ? nullptr : upscaler, made);
    return made;
  }
  // Before a picture of the one-picture part: a part another recorder drew with last holds its pictures, so this recorder's resolve starts again (a cut) and the part's own memory of the last picture goes.
  void claimMain() {
    if (sized->user == id) return;
    sized->user = id;
    sized->lastResolve = -1;
    sized->hudBlank = false;
    history = {};
  }
  // After a frame: a vendor resolve that could not do its work during it (its context did not start, its dispatch failed: `AntiAliasingPass::failed`) puts the recorder on the own TAA for
  // good: `aa` becomes Taa with the pass's note, every sized part is made again with the TAA (the GPU is waited for once, here) and the history is dropped (the next picture is a cut).
  // The picture of the frame that failed kept its last content. Parts the recorder does not have yet are made with the TAA when they are needed.
  void checkVendorFailure() {
    if (aa == AntiAliasing::Taa) return;
    const SizedPasses* failedPart = nullptr;
    for (const SizedPasses* part : {sized.get(), second.get()})
      if (part && part->taa->failed()) failedPart = part;
    for (const auto& part : split)
      if (part && part->taa->failed()) failedPart = part.get();
    if (failedPart == nullptr) return;
    aaNote = failedPart->taa->failureNote();
    aa = AntiAliasing::Taa;
    if (const AntiAliasingFallbackSink sink = fallbackSink().load()) sink(aaNote);   // said where it happens: the menus', the demos' and the cinematic's recorders are not the host's to ask
    device.flush();   // the GPU is done with every list that used the old parts
    sized = makeMain(sized->targets.width, sized->targets.height);   // (another recorder of the pool still on the failed vendor part finds its failure after its own next picture)
    if (second) second = makeSized(second->targets.width, second->targets.height);
    for (auto& part : split)
      if (part) part = makeSized(part->targets.width, part->targets.height);
    dropHistory();
  }

  // The one warm-up rule: any picture of a recorder whose scene is in place and whose view holds no vendor context (never made, or given back by the idle release) makes it now (`AntiAliasingPass::warm`), so that
  // the scene's first picture does not. Used by every picture that is not the scene's (a black one, a foreign one), a scene put in place and `prepareViews`. In `inList` (a picture's own list) or, with none, in a
  // list of its own submitted with no wait. The own TAA has nothing to warm; a part whose view holds a context is left alone. After it the caller runs `checkVendorFailure` (a failed warm-up rebuilds the parts and waits once).
  void warmWhereCold(rhi::CommandList* inList = nullptr) {
    if (released || aa == AntiAliasing::Taa || !sceneInPlace || !anyCold()) return;
    rhi::CommandList* cl = inList != nullptr ? inList : device.begin();
    warmParts(*cl);
    if (inList == nullptr) noteSubmit(device.submit(cl));
  }
  bool anyCold() const {
    for (const SizedPasses* part : {sized.get(), second.get()})
      if (part && part->taa->coldContext()) return true;
    for (const auto& part : split)
      if (part && part->taa->coldContext()) return true;
    return false;
  }
  void warmParts(rhi::CommandList& cl) {
    for (SizedPasses* part : {sized.get(), second.get()})
      if (part) part->taa->warm(cl);
    for (const auto& part : split)
      if (part) part->taa->warm(cl);
  }

  // The unit of the executor's and the HUD's per-frame buffers that view `view` of the frame in `slot` uses: the views of one list are recorded into one command list, so each has buffers of its own.
  static unsigned unitOf(unsigned slot, unsigned view) { return slot * static_cast<unsigned>(view::kMaxViews) + view; }
  // The picture of a split screen's view (K6 H1a): the passes and targets of its own size, made on the first split frame (a race of one view holds none) and again when the size changes.
  SizedPasses& splitView(unsigned view, std::uint32_t w, std::uint32_t h) {
    std::unique_ptr<SizedPasses>& passes = split[view];
    if (!passes || passes->targets.width != w || passes->targets.height != h) {
      device.flush();   // the GPU is done with every list that used the old targets
      passes = makeSized(w, h);
      splitHistory[view] = {};
    }
    return *passes;
  }
  core::Status recordPicture(rhi::CommandList& cl, const CommandStream& stream, SizedPasses& passes, const TaaHistory& before, unsigned unit, rhi::Texture& output, bool whole, std::uint32_t x, std::uint32_t y,
                             TaaPlan& plan, core::Nanoseconds& mark, bool preGradeDrawn);
  // What follows the scene pass of a picture (the cinematic's layer, the grade, the fades, the temporal resolve, the HUD and the composition), into the list the scene's last part is in. `preGradeDrawn`: the pre-grade
  // layer's picture was drawn in an early list (`recordPreGradeList`), so only its laying over the scene is left.
  core::Status recordPostScene(rhi::CommandList& cl, const CommandStream& stream, SizedPasses& passes, const TaaHistory& before, unsigned unit, rhi::Texture& output, bool whole, std::uint32_t x, std::uint32_t y,
                               TaaPlan& plan, core::Nanoseconds& mark, bool preGradeDrawn);
  // The cinematic's effects over the finished scene, in the "post" scope: the pre-grade layer's laying over it, the grade, the depth of field, the fades.
  core::Status recordEffects(rhi::CommandList& cl, const CommandStream& stream, SizedPasses& passes, unsigned unit, bool preGradeDrawn);
  static bool hasPreGradeLayer(const CommandStream& stream) { return !stream.preGradeLayer.quads.empty() || !stream.preGradeLayer.triangles.empty(); }
  // The pre-grade layer's picture drawn in a list of its own and submitted at once (K10 cinematic parts): it reads nothing of the scene, so the GPU draws it while the CPU records the scene, as `MenuRecorder::prepare` does
  // the menus' layer. Opens the frame's span like every list of the picture. Sets the slot's fence (its HUD buffers are in use). The CPU time is the HUD's, not the scene's.
  core::Outcome<std::uint64_t> recordPreGradeList(const CommandStream& stream, SizedPasses& passes, unsigned slot, unsigned view, core::Nanoseconds& mark);
  // The times add `pass`'s share: what the CPU spent since `mark`.
  void addTime(LoggedPass pass, core::Nanoseconds& mark) {
    const core::Nanoseconds now = clock.now();
    times.pass[static_cast<std::size_t>(pass)] += static_cast<std::int64_t>(now - mark);
    mark = now;
  }
  // The picture in one list, as before parts, and in `parts` lists each submitted once recorded (`recordWhole`'s two ways).
  core::Outcome<std::uint64_t> recordInOneList(const CommandStream& stream, rhi::Texture& output, std::uint32_t finalUse, SizedPasses& passes, const TaaHistory& before, unsigned slot, unsigned view, TaaPlan& plan,
                                               core::Nanoseconds& mark, bool preGradeDrawn);
  core::Outcome<std::uint64_t> recordInParts(const CommandStream& stream, rhi::Texture& output, std::uint32_t finalUse, SizedPasses& passes, const TaaHistory& before, unsigned slot, unsigned view, TaaPlan& plan,
                                             core::Nanoseconds& mark, const std::vector<ScenePart>& parts, bool preGradeDrawn);
  void dropHistory() {
    history = {};
    splitHistory = {};
    secondHistory = {};
  }
  // The one picture of `output` through `passes` against `before`, in the slot's unit `view` (`record` and `recordSecondPicture`). Returns the fence; the caller adopts `plan.next`.
  core::Outcome<std::uint64_t> recordWhole(const CommandStream& stream, rhi::Texture& output, std::uint32_t finalUse, SizedPasses& passes, const TaaHistory& before, unsigned view, TaaPlan& plan);

  rhi::Device& device;
  const core::Clock& clock;
  Executor executor;
  std::shared_ptr<const HudSheets> sheets;   // the HUD's pictures, uploaded once for both layer passes
  HudPass hudPass;
  HudPass preGradePass;   // the pre-grade layer's own pass (D912)
  std::string aaNote;                                // why the mode asked for fell back to Taa (empty when it did not); set before the upscaler is made
  rhi::TemporalUpscaler* upscaler = nullptr;         // borrowed: the device's, the vendor resolve of the mode asked for, made once (before the sized parts that borrow it, released after them)
  AntiAliasing aa;                                   // the effective mode: what was asked for, or Taa when its upscaler could not be made
  const std::uint64_t id = nextId();   // (never 0: no part's user yet)
  std::shared_ptr<FrameTargetPool> pool;   // `shareTargets`: the one-picture part is the pool's (`makeMain`); before `sized`, released after it
  std::shared_ptr<SizedPasses> sized;      // the one-picture part (shared through `pool` when there is one)
  TaaHistory history;
  std::unique_ptr<SizedPasses> second;   // the second picture's (`recordSecondPicture`): the targets of its own, made at the output's size
  TaaHistory secondHistory;              // and the picture it resolves against
  std::array<std::unique_ptr<SizedPasses>, view::kMaxViews> split;   // the split screen's views
  std::array<TaaHistory, view::kMaxViews> splitHistory;              // each view of a split screen resolves against its own picture
  std::vector<std::uint64_t> fences;   // the last frame to use each executor slot
  std::uint64_t frames = 0;            // frames recorded (the slot of the next is this modulo the slots)
  RecordTimes times;
  std::uint64_t lastSubmit = 0;        // the fence value after the last list the recorder submitted itself (`noteGpuDone` waits for it and for the executor's)
  float fixedInterval = 0.0f;          // `setFixedPictureInterval`: 0 uses the clock
  bool sceneInPlace = false;           // a scene with something in it is in place (the recorder was made with one, or `replaceScene`; `dropScene` takes it away): only then is a context worth warming
  bool released = false;               // `noteGpuDone` was called: nothing is recorded or submitted any more
  unsigned sceneParts = 1;                     // `setSceneParts`: one list until the host asks for more (the windowed run asks for the race's, the menus', the cinematic's and the demos')
  std::uint32_t minPartWeight = kMinWeightPerPart;

  static std::uint64_t nextId() {
    static std::atomic<std::uint64_t> last{0};
    return ++last;
  }

  std::uint64_t noteSubmit(std::uint64_t fence) {
    lastSubmit = std::max(lastSubmit, fence);
    return fence;
  }
  // The recorder after `noteGpuDone`: a use of it is a caller's error, refused.
  void refuseReleased() const {
    if (released) throw std::logic_error("the recorder was released (FrameRecorder::noteGpuDone) and is used again");
  }
};

FrameRecorder::FrameRecorder(rhi::Device& device, const Scene& scene, std::span<const assets::HudSheet> hudSheets, std::uint32_t width, std::uint32_t height, const core::Clock& clock, AntiAliasing aaMode, unsigned frameSlots,
                             std::shared_ptr<FrameTargetPool> targets)
    : impl_(std::make_unique<Impl>(device, scene, hudSheets, width, height, clock, frameSlots, aaMode, std::move(targets))) {
  impl_->sceneInPlace = !scene.meshes.empty();
}

FrameRecorder::~FrameRecorder() = default;

AntiAliasing FrameRecorder::antiAliasing() const { return impl_->aa; }
const std::string& FrameRecorder::antiAliasingNote() const { return impl_->aaNote; }
void FrameRecorder::setFixedPictureInterval(float seconds) { impl_->fixedInterval = seconds; }
void FrameRecorder::setSceneParts(unsigned parts, std::uint32_t minWeight) {
  impl_->sceneParts = parts;
  impl_->minPartWeight = minWeight;
}

std::uint32_t FrameRecorder::width() const { return impl_->sized->targets.width; }
std::uint32_t FrameRecorder::height() const { return impl_->sized->targets.height; }

void FrameRecorder::resize(std::uint32_t width, std::uint32_t height) {
  Impl& m = *impl_;
  m.refuseReleased();
  if (width == m.sized->targets.width && height == m.sized->targets.height) return;
  m.device.flush();   // the GPU is done with every list that used the old targets before they are released
  m.sized = m.makeMain(width, height);
  m.split = {};       // made again at the new size by the next split frame
  m.dropHistory();    // the old picture is of another size: the next one is a cut
}

void FrameRecorder::shareTargets(std::shared_ptr<FrameTargetPool> pool) {
  Impl& m = *impl_;
  m.refuseReleased();
  if (!pool) throw std::logic_error("FrameRecorder::shareTargets: no pool");
  if (pool == m.pool) return;
  m.pool = std::move(pool);
  const std::uint32_t w = m.sized->targets.width, h = m.sized->targets.height;
  const rhi::TemporalUpscaler* upscaler = m.aa == AntiAliasing::Taa ? nullptr : m.upscaler;
  std::shared_ptr<SizedPasses> found = m.pool->find(w, h, m.aa, upscaler);
  if (!found) {   // the first of its size and resolve: the own part becomes the pool's (nothing is made)
    m.pool->add(w, h, m.aa, upscaler, m.sized);
    return;
  }
  if (m.lastSubmit != 0) m.device.flush();   // the GPU is done with every list that used the own part (a recorder that has submitted nothing has not used it)
  m.sized = std::move(found);
  m.dropHistory();
}
void FrameRecorder::uploadSlice(StagedScene& staged, std::uint64_t budget) {
  impl_->refuseReleased();
  impl_->executor.uploadSlice(staged, budget);
}
void FrameRecorder::uploadRest(StagedScene& staged, std::uint32_t maxWaits) {
  impl_->refuseReleased();
  impl_->executor.uploadRest(staged, maxWaits);
}
bool FrameRecorder::stepRayTracing(StagedScene& staged, double budgetMs) {
  impl_->refuseReleased();
  return impl_->executor.stepRayTracing(staged, budgetMs);
}
bool FrameRecorder::sceneReady() const { return impl_->executor.sceneReady(); }

core::Status FrameRecorder::noteGpuDone() {
  Impl& m = *impl_;
  const std::uint64_t lastUse = std::max(m.lastSubmit, m.executor.lastSubmit());   // every list the recorder or its executor submitted (the frames, the blank pictures, the scene's copies)
  core::Status status = core::done();
  try {
    if (m.device.completed() < lastUse) m.device.wait(lastUse);
  } catch (const std::exception& e) {   // a lost device: no list is left to finish, so its destruction may still skip the wait
    status = core::failed(std::string("the recorder's last lists could not be waited for: ") + e.what());
  }
  m.released = true;
  m.executor.noteGpuDone();
  return status;
}

void FrameRecorder::replaceScene(StagedScene& staged) {
  impl_->refuseReleased();
  impl_->executor.replaceScene(staged);
  impl_->dropHistory();   // the old scene's picture: the next one is a cut
  impl_->sceneInPlace = true;
  impl_->warmWhereCold();   // a scene is put in place while its screen is still behind a wait: the vendor context is made here (if the view has none), not by the first picture of the scene. A failed warm-up falls back through
                          // `checkVendorFailure`, which waits for the GPU and rebuilds the sized parts with the own TAA.
  impl_->checkVendorFailure();
}
void FrameRecorder::prepareViews(std::span<const PictureRect> rects) {
  impl_->refuseReleased();
  for (std::size_t i = 0; i < rects.size() && i < static_cast<std::size_t>(view::kMaxViews); ++i) impl_->splitView(static_cast<unsigned>(i), rects[i].width, rects[i].height);
  impl_->warmWhereCold();
  impl_->checkVendorFailure();
}

Scene sceneOfNothing() {
  Scene none;
  none.materials.emplace_back();   // the material table's view must name one row at least (a buffer view of no elements is not valid: the device was removed)
  return none;
}

void FrameRecorder::setCharacterSkin(CharacterSkinPass* pass) {
  impl_->refuseReleased();
  impl_->executor.setCharacterSkin(pass);
}

unsigned FrameRecorder::frameSlots() const { return impl_->executor.frameSlots(); }

void FrameRecorder::dropScene() {
  impl_->refuseReleased();
  impl_->sceneInPlace = false;
  impl_->executor.dropScene();   // (its scene of nothing is made once and kept: about 2 ms the first time on this PC, the debug layer on)
  // These per-slot intermediates are redrawn in full. Retire them behind submitted work, keeping the composed output intact.
  impl_->hudPass.releaseLayerPictures();
  impl_->preGradePass.releaseLayerPictures();
  impl_->dropHistory();
}
void FrameRecorder::enableRayTracing(const Scene& scene, const RtOptions& options, std::shared_ptr<const RtGeometryTable> table) {
  impl_->refuseReleased();
  impl_->executor.enableRayTracing(scene, options, std::move(table));
}
std::uint64_t FrameRecorder::sceneTextureLevels() const { return impl_->executor.sceneTextureLevels(); }
const RtBuildStats* FrameRecorder::rayTracingStats() const { return impl_->executor.rayTracingStats(); }
const RtBakeStats* FrameRecorder::bakeStats() const { return impl_->executor.bakeStats(); }
void FrameRecorder::setRayTracingDebug(RtDebugView view, std::vector<std::uint32_t> materialPalette) { impl_->executor.setRayTracingDebug(view, std::move(materialPalette)); }
std::shared_ptr<rhi::Texture> FrameRecorder::rayTracingDebugPicture() const { return impl_->executor.rayTracingDebugPicture(); }
std::shared_ptr<const HudSheets> FrameRecorder::makeHudSheets(std::span<const assets::HudSheet> hudSheets) const { return std::make_shared<const HudSheets>(impl_->device, hudSheets); }

void FrameRecorder::useHudSheets(std::shared_ptr<const HudSheets> sheets) {
  Impl& m = *impl_;
  m.refuseReleased();
  if (!sheets || sheets == m.sheets) return;
  m.sheets->retire(m.device.mark());   // the frames in flight still draw with them
  m.hudPass.useSheets(sheets);
  m.preGradePass.useSheets(sheets);
  m.sheets = std::move(sheets);
}

std::size_t FrameRecorder::pipelineCount() const { return impl_->executor.pipelineCount(); }

bool FrameRecorder::stencilFromShader() const { return impl_->executor.stencilFromShader(); }
const RecordTimes& FrameRecorder::lastTimes() const { return impl_->times; }
PictureInputs FrameRecorder::readInputs() {
  Impl& m = *impl_;
  m.device.flush();
  const SceneTargets& scene = m.sized->targets;
  PictureInputs out;
  out.width = scene.width;
  out.height = scene.height;
  out.colour = readTexture(m.device, *scene.colour);
  out.motion = readTexture(m.device, *scene.motion);
  out.reactive = readTexture(m.device, *scene.reactive);
  out.hud = readTexture(m.device, *m.sized->hud);
  out.depthPresent = scene.depth != nullptr && sceneTargetsProblem(scene) == nullptr;
  return out;
}

// One view's picture, recorded into `cl`: the scene pass, the cinematic's overlay, grade, depth of field and fades, the temporal resolve against `history`, the HUD and the composition into `output`. `whole` says the
// picture is the whole output (its size is checked against it); otherwise it lies at (`x`, `y`) of it (a split screen's view). `unit` is the view's slot of the executor's and the HUD's buffers. Adds to the times.
core::Status FrameRecorder::Impl::recordPicture(rhi::CommandList& cl, const CommandStream& stream, SizedPasses& passes, const TaaHistory& before, unsigned unit, rhi::Texture& output, bool whole, std::uint32_t x, std::uint32_t y,
                                                TaaPlan& plan, core::Nanoseconds& mark, bool preGradeDrawn) {
  if (auto s = executor.record(cl, stream, passes.targets, unit); !s.ok()) return s;
  addTime(LoggedPass::Scene, mark);
  return recordPostScene(cl, stream, passes, before, unit, output, whole, x, y, plan, mark, preGradeDrawn);
}

core::Outcome<std::uint64_t> FrameRecorder::Impl::recordPreGradeList(const CommandStream& stream, SizedPasses& passes, unsigned slot, unsigned view, core::Nanoseconds& mark) {
  using Result = core::Outcome<std::uint64_t>;
  const core::Nanoseconds from = clock.now();
  SizedPasses::OverlayLayer& overlay = passes.overlayLayer();
  rhi::CommandList* cl = device.begin();
  cl->beginScope(kFrameSpanName);
  const core::Status s = preGradePass.record(*cl, *overlay.picture, stream.preGradeLayer, Impl::unitOf(slot, view));
  cl->endScope();
  const std::uint64_t fence = noteSubmit(device.submit(cl));
  fences[slot] = fence;   // (also after a failure: the list is submitted as recorded and the slot's buffers are in use until it is done)
  const core::Nanoseconds spent = clock.now() - from;
  times.pass[static_cast<std::size_t>(LoggedPass::Hud)] += static_cast<std::int64_t>(spent);
  mark += spent;   // (the scene's time, taken from `mark`, leaves it out)
  if (!s.ok()) return Result::failure(s.error);
  return Result::success(fence);
}

core::Status FrameRecorder::Impl::recordEffects(rhi::CommandList& cl, const CommandStream& stream, SizedPasses& passes, unsigned unit, bool preGradeDrawn) {
  if (hasPreGradeLayer(stream)) {   // the cinematic's effects the game draws into the picture before its post list (D912)
    SizedPasses::OverlayLayer& overlay = passes.overlayLayer();
    if (!preGradeDrawn) {
      if (auto s = preGradePass.record(cl, *overlay.picture, stream.preGradeLayer, unit); !s.ok()) return s;
    }
    if (auto s = overlay.pass.record(cl); !s.ok()) return s;
  }
  if (auto s = passes.grade.record(cl, stream.grade); !s.ok()) return s;   // the cinematic's colour grade: first of the game's post list (docs/behaviour/cinematic.md 3.6)
  if (auto s = passes.dof.record(cl, stream.depthOfField); !s.ok()) return s;   // the flyover's depth of field grades and blurs the scene, before its fades
  return passes.fade.record(cl, stream.fades);   // the flyover's fades go over the finished scene, before the resolve
}

core::Status FrameRecorder::Impl::recordPostScene(rhi::CommandList& cl, const CommandStream& stream, SizedPasses& passes, const TaaHistory& before, unsigned unit, rhi::Texture& output, bool whole, std::uint32_t x,
                                                  std::uint32_t y, TaaPlan& plan, core::Nanoseconds& mark, bool preGradeDrawn) {
  const auto since = [&](LoggedPass pass) { addTime(pass, mark); };
  bool fading = false;
  for (const core::Vec4& fade : stream.fades.colour) fading = fading || fade.w > 0.0f;
  const bool effects = hasPreGradeLayer(stream) || stream.grade.on || stream.depthOfField.roundTrips != 0 || fading;
  if (effects) cl.beginScope(kPostPassName);   // the frame log's post column: a picture with none of them (a race) opens no scope
  const core::Status posted = recordEffects(cl, stream, passes, unit, preGradeDrawn);
  if (effects) cl.endScope();   // (closed whatever happened: a list with one open cannot be submitted)
  if (!posted.ok()) return posted;
  // (the effects' CPU time is timed with the resolve that follows)

  plan = planTaa(stream.frame, before, TaaSettings{});
  TemporalFrame temporal;
  temporal.plan = plan;
  temporal.unjitteredViewProjection = stream.frame.unjitteredViewProjection;
  const core::Nanoseconds resolveAt = clock.now();
  if (fixedInterval > 0.0f) temporal.deltaSeconds = fixedInterval;
  else if (passes.lastResolve >= 0) temporal.deltaSeconds = static_cast<float>(static_cast<double>(resolveAt - passes.lastResolve) * 1e-9);
  passes.lastResolve = resolveAt;
  if (auto s = passes.taa->record(cl, temporal); !s.ok()) return s;
  since(LoggedPass::Resolve);

  const bool emptyLayer = stream.layer.quads.empty() && stream.layer.triangles.empty();
  if (!(emptyLayer && passes.hudBlank)) {   // an empty layer over a target already blank is the same picture: no pass (K10 car selection: 0.07 ms of GPU a menu picture)
    if (auto s = hudPass.record(cl, *passes.hud, stream.layer, unit); !s.ok()) return s;   // clears the HUD target and draws the layer's quads over it
    passes.hudBlank = emptyLayer;
  }
  since(LoggedPass::Hud);

  const rhi::Texture& resolved = *passes.taa->resolved(plan);
  if (whole && stream.mirrored) return core::failed("a mirrored picture is a view of a split frame, never the whole output");
  if (auto s = whole ? passes.compose.record(cl, resolved, output) : passes.compose.record(cl, resolved, output, x, y, stream.mirrored); !s.ok()) return s;
  since(LoggedPass::Compose);
  return core::done();
}

core::Outcome<std::uint64_t> FrameRecorder::Impl::recordWhole(const CommandStream& stream, rhi::Texture& output, std::uint32_t finalUse, SizedPasses& passes, const TaaHistory& before, unsigned view, TaaPlan& plan) {
  using Result = core::Outcome<std::uint64_t>;
  Impl& m = *this;
  if (m.released) return Result::failure(kReleasedUse);
  m.times = {};
  const core::Nanoseconds begin = m.clock.now();
  core::Nanoseconds mark = begin;

  if (auto s = m.executor.check(stream); !s.ok()) return Result::failure(s.error);
  const unsigned slot = static_cast<unsigned>(m.frames % m.fences.size());
  m.device.wait(m.fences[slot]);   // the GPU is done with this slot's buffers

  // The cinematic's pre-grade layer is drawn first, in a list of its own, and the GPU starts on it while the CPU records the scene. A picture with none (every race frame) has no such list.
  const bool preGradeDrawn = hasPreGradeLayer(stream);
  if (preGradeDrawn) {
    const Result early = m.recordPreGradeList(stream, passes, slot, view, mark);
    if (!early.ok()) return early;
    m.times.firstFence = early.value;   // the picture's first list
  }
  const std::vector<ScenePart> parts = planSceneParts(stream, m.sceneParts, m.minPartWeight);   // (from the stream alone: the same on every run)
  const Result fence = parts.size() > 1 ? m.recordInParts(stream, output, finalUse, passes, before, slot, view, plan, mark, parts, preGradeDrawn)
                                        : m.recordInOneList(stream, output, finalUse, passes, before, slot, view, plan, mark, preGradeDrawn);
  if (!fence.ok()) return fence;
  m.fences[slot] = fence.value;
  ++m.frames;
  m.times.frame = static_cast<std::int64_t>(m.clock.now() - begin);
  return fence;
}

core::Outcome<std::uint64_t> FrameRecorder::Impl::recordInOneList(const CommandStream& stream, rhi::Texture& output, std::uint32_t finalUse, SizedPasses& passes, const TaaHistory& before, unsigned slot, unsigned view,
                                                                  TaaPlan& plan, core::Nanoseconds& mark, bool preGradeDrawn) {
  using Result = core::Outcome<std::uint64_t>;
  rhi::CommandList* cl = device.begin();
  cl->beginScope(kFrameSpanName);   // the GPU time of the whole list (the frame log's gpu_frame_span_ns)
  if (auto s = recordPicture(*cl, stream, passes, before, Impl::unitOf(slot, view), output, true, 0, 0, plan, mark, preGradeDrawn); !s.ok()) {
    cl->endScope();
    fences[slot] = noteSubmit(device.submit(cl));   // begin() handed the list out: it goes back as far as it was recorded, and the slot's buffers are in use until it is done
    return Result::failure(s.error);
  }
  cl->use(&output, finalUse);
  cl->endScope();
  const std::uint64_t fence = noteSubmit(device.submit(cl));
  if (times.firstFence == 0) times.firstFence = fence;   // (one list: its first is its last; the pre-grade layer's early list, when there is one, is the picture's first)
  return Result::success(fence);
}

// The scene pass in the lists of `parts`, each submitted as soon as it is recorded; the post passes, the HUD and the composition go in the last one, which gives `output` its final use. Every list opens the frame's span
// scope, so that the frame log's span runs from the first list's first stamp to the last one's last. The slot's fence is the last submit's (the caller sets it); a failure after a part was submitted leaves the picture
// unfinished, as a failure in the one list leaves it: the list that failed is submitted as far as it was recorded and the earlier ones are on the queue.
core::Outcome<std::uint64_t> FrameRecorder::Impl::recordInParts(const CommandStream& stream, rhi::Texture& output, std::uint32_t finalUse, SizedPasses& passes, const TaaHistory& before, unsigned slot, unsigned view,
                                                                TaaPlan& plan, core::Nanoseconds& mark, const std::vector<ScenePart>& parts, bool preGradeDrawn) {
  using Result = core::Outcome<std::uint64_t>;
  const unsigned unit = Impl::unitOf(slot, view);
  if (auto s = executor.beginFrame(stream, passes.targets, unit); !s.ok()) return Result::failure(s.error);   // (checked and the slot's buffers filled before any list is begun, as `record` does)
  std::uint64_t fence = 0;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const bool last = i + 1 == parts.size();
    rhi::CommandList* cl = device.begin();
    cl->beginScope(kFrameSpanName);
    core::Status s = executor.recordPart(*cl, stream, passes.targets, unit, parts[i]);
    if (s.ok() && last) {
      addTime(LoggedPass::Scene, mark);
      s = recordPostScene(*cl, stream, passes, before, unit, output, true, 0, 0, plan, mark, preGradeDrawn);
      if (s.ok()) cl->use(&output, finalUse);
    }
    cl->endScope();
    fence = noteSubmit(device.submit(cl));
    fences[slot] = fence;   // the slot's buffers are in use until this list is done: kept after every submit, so a `device.begin()` that throws for a later part leaves the last real submit
    if (!s.ok()) return Result::failure(s.error);
    if (i == 0 && times.firstFence == 0) times.firstFence = fence;   // (an early list of the picture, when there is one, is its first)
    if (!last) addTime(LoggedPass::Scene, mark);   // (the submit is the scene's cost too)
  }
  return Result::success(fence);
}

core::Outcome<std::uint64_t> FrameRecorder::record(const CommandStream& stream, rhi::Texture& output, std::uint32_t finalUse) {
  KAMATA_ZONE("record frame");
  Impl& m = *impl_;
  TaaPlan plan;
  if (!m.released) m.claimMain();   // (a released recorder's picture is refused below, touching nothing)
  auto fence = m.recordWhole(stream, output, finalUse, *m.sized, m.history, 0, plan);
  if (!fence.ok()) return fence;
  m.history = plan.next;
  m.splitHistory = {};   // a split picture's resolve does not follow a one-view one
  m.checkVendorFailure();
  return fence;
}

core::Outcome<std::uint64_t> FrameRecorder::recordSecondPicture(const CommandStream& stream, rhi::Texture& output, std::uint32_t finalUse) {
  KAMATA_ZONE("record second picture");
  Impl& m = *impl_;
  if (m.released) return core::Outcome<std::uint64_t>::failure(kReleasedUse);
  if (!m.second || m.second->targets.width != output.width() || m.second->targets.height != output.height()) {
    m.device.flush();   // the GPU is done with every list that used the old targets
    m.second = m.makeSized(output.width(), output.height());
    m.secondHistory = {};
  }
  TaaPlan plan;
  auto fence = m.recordWhole(stream, output, finalUse, *m.second, m.secondHistory, 1, plan);
  if (!fence.ok()) return fence;
  m.secondHistory = plan.next;
  m.checkVendorFailure();
  return fence;
}

core::Outcome<std::uint64_t> FrameRecorder::recordViews(const FrameViews& views, rhi::Texture& output, std::uint32_t finalUse) {
  using Result = core::Outcome<std::uint64_t>;
  KAMATA_ZONE("record split frame");
  Impl& m = *impl_;
  if (m.released) return Result::failure(kReleasedUse);
  if (views.count == 0) return Result::failure("a frame of no views is recorded with recordBlank");
  if (views.count == 1) {   // the one picture of the output
    if (views.stream[0] == nullptr || views.rect[0] != PictureRect{0, 0, output.width(), output.height()}) return Result::failure("a frame of one view fills the output");
    return record(*views.stream[0], output, finalUse);
  }
  for (std::uint32_t i = 0; i < views.count; ++i) {
    const PictureRect& r = views.rect[i];
    if (views.stream[i] == nullptr || r.width == 0 || r.height == 0 || r.x + r.width > output.width() || r.y + r.height > output.height()) return Result::failure("a view of the frame has no stream or lies outside the output");
    if (auto s = m.executor.check(*views.stream[i]); !s.ok()) return Result::failure(s.error);
    if (views.stream[i]->frame.renderWidth != r.width || views.stream[i]->frame.renderHeight != r.height) return Result::failure("a view's stream was built for another size than its rectangle");
  }
  std::array<SizedPasses*, view::kMaxViews> passes{};
  for (std::uint32_t i = 0; i < views.count; ++i) passes[i] = &m.splitView(i, views.rect[i].width, views.rect[i].height);   // made before the list is begun: a split view's targets may need the GPU idle
  m.times = {};
  const core::Nanoseconds begin = m.clock.now();
  core::Nanoseconds mark = begin;
  const unsigned slot = static_cast<unsigned>(m.frames % m.fences.size());
  m.device.wait(m.fences[slot]);   // the GPU is done with this slot's buffers

  rhi::CommandList* cl = m.device.begin();
  cl->beginScope(kFrameSpanName);
  std::array<TaaPlan, view::kMaxViews> plans;
  // Each view is a picture of its own, recorded in order into the one list.
  for (std::uint32_t i = 0; i < views.count; ++i) {
    if (auto s = m.recordPicture(*cl, *views.stream[i], *passes[i], m.splitHistory[i], Impl::unitOf(slot, i), output, false, views.rect[i].x, views.rect[i].y, plans[i], mark, false); !s.ok()) {
      cl->endScope();
      m.fences[slot] = m.noteSubmit(m.device.submit(cl));
      return Result::failure(s.error);
    }
  }
  cl->use(&output, finalUse);
  cl->endScope();
  const std::uint64_t fence = m.noteSubmit(m.device.submit(cl));
  m.fences[slot] = fence;
  for (std::uint32_t i = 0; i < views.count; ++i) m.splitHistory[i] = plans[i].next;
  m.history = {};   // the one picture's resolve does not follow a split one
  ++m.frames;
  m.times.frame = static_cast<std::int64_t>(m.clock.now() - begin);
  m.checkVendorFailure();
  return Result::success(fence);
}

core::Outcome<std::uint64_t> FrameRecorder::recordBlank(rhi::Texture& output, std::uint32_t finalUse) {
  Impl& m = *impl_;
  if (m.released) return core::Outcome<std::uint64_t>::failure(kReleasedUse);
  m.times = {};
  const core::Nanoseconds begin = m.clock.now();
  rhi::CommandList* cl = m.device.begin();
  cl->beginScope(kBlankPassName);   // so that the frame log's row for a picture of nothing is finished by its own list
  cl->use(&output, rhi::UseRenderTarget);
  cl->clearColor(&output, output.desc().clear.colour);   // the output's own creation value: its owner chose the blank picture
  cl->use(&output, finalUse);
  cl->endScope();
  // A recorder with its scene in place that is shown a black picture (a wait, a fade, a tick with no camera) makes the context its next real picture needs now, when it has none (the idle release gave it back).
  m.warmWhereCold(cl);
  const std::uint64_t fence = m.noteSubmit(m.device.submit(cl));
  m.checkVendorFailure();
  m.dropHistory();
  m.times.frame = static_cast<std::int64_t>(m.clock.now() - begin);
  return core::Outcome<std::uint64_t>::success(fence);
}

void FrameRecorder::noteForeignPicture() {
  impl_->dropHistory();
  impl_->times = {};
}

void FrameRecorder::warmIfCold() {
  impl_->warmWhereCold();
  impl_->checkVendorFailure();
}

void setAntiAliasingFallbackSink(AntiAliasingFallbackSink sink) { fallbackSink().store(sink); }

}  // namespace kamata::render
