#pragma once
// One frame, from a command stream to a picture in a target (docs/behaviour/render-frame.md): the executor's scene passes, the temporal resolve, the HUD's pass and the
// composition, recorded into one command list and submitted. It owns what a frame needs between frames (the scene on the GPU, the targets, the two history textures, the
// HUD target, the resolve's `TaaHistory`, the fence of the last frame in each of its slots) and decides nothing about the picture: the stream is the frontend's, the
// resolve's plan is `planTaa`'s. The destination is any RGBA8 render target of the render size (a swap chain's buffer, an offscreen texture for `--shot`), so the same
// recorder serves the window and the deterministic mode; only the presenter differs.
//
// A frame is: wait for the GPU to be done with the slot's last use, begin a list, record the four passes, give the destination its last use (`finalUse`: present for a
// swap chain buffer, copy source for a readback), submit. The history is adopted only when the list was submitted. Not thread safe: the submit thread's.
#include <array>
#include <cstdint>
#include <memory>
#include <vector>
#include <span>
#include <string>

#include "core/clock.h"
#include "assets/hud/hud_art.h"
#include "core/outcome.h"
#include "core/status.h"
#include "render/execute/executor.h"
#include "render/frontend/command_stream.h"
#include "render/frontend/frame_views.h"
#include "render/frontend/scene.h"
#include "render/post/anti_aliasing.h"
#include "render/present/plan/frame_log.h"
#include "rhi/gpu.h"

namespace kamata::render {

class HudSheets;   // render/hud_pass/hud_pass.h

// Where a recorder says, with the reason, that its vendor resolve failed during the run and it went on with the own TAA (any recorder, any thread; the host sets it once, before the recorders draw; none: silent).
using AntiAliasingFallbackSink = void (*)(const std::string& note);
void setAntiAliasingFallbackSink(AntiAliasingFallbackSink sink);

// The CPU time the last frame spent recording each pass, by the clock the recorder was given (nanoseconds).
struct RecordTimes {
  std::int64_t frame = 0;
  std::array<std::int64_t, kLoggedPassCount> pass{};
  std::uint64_t firstFence = 0;   // the fence of the frame's first list (the last one's when the frame is one list: then both are the fence `record` returns); 0 for a frame that is no picture's (a blank one)
};

// The targets of the last picture that the temporal resolve and the composition read, read back to the CPU as tightly packed rows (`render::readTexture`): the scene's colour (RGBA16F),
// motion vectors (RG16F) and reactive mask (R8), and the HUD target (RGBA8). The depth cannot be read back (D32S8): only whether its target is there.
struct PictureInputs {
  std::uint32_t width = 0, height = 0;
  std::vector<std::uint8_t> colour, motion, reactive, hud;
  bool depthPresent = false;
};

// A scene of nothing a recorder can hold until a scene is put in place (`FrameRecorder::dropScene`; the window's player recorder before its first race, docs/status/k8/memory.md P2): no mesh, no texture, one
// material. Nothing may be drawn with it.
Scene sceneOfNothing();

// The output-sized parts (the scene targets, the temporal resolve and its history pictures, the grade, the depth of field, the HUD target and the composition) that the recorders given the same pool
// share (memory audit 2026-12-10, D: the window's race, demo, menus' and cinematic recorders each held a set; one draws at a time). A part is shared by every recorder of the same size and resolve, and lives
// while one of them holds it. A recorder whose part was last drawn by another drops its resolve history: its next picture is a cut. The split screen's views and the second picture keep parts of their own.
// Submit thread (a recorder released on another thread only lets its part go). Made by `makeFrameTargetPool`.
class FrameTargetPool;
std::shared_ptr<FrameTargetPool> makeFrameTargetPool();

class FrameRecorder {
 public:
  // Uploads the scene and the HUD's pictures (`hudSheets`: `HudArt::sheets`), builds the pipelines and makes the targets and passes for a `width` x `height` picture; `frameSlots`
  // frames may be in flight. Throws rhi::Error for a
  // device failure. `device`, `scene` and `clock` must outlive the recorder. `targets` (none: a part of its own): the one-picture part is the pool's from the start (`shareTargets`), so a recorder
  // made where its size's part is already held makes none.
  FrameRecorder(rhi::Device& device, const Scene& scene, std::span<const assets::HudSheet> hudSheets, std::uint32_t width, std::uint32_t height, const core::Clock& clock, AntiAliasing aaMode, unsigned frameSlots = 2,
                std::shared_ptr<FrameTargetPool> targets = nullptr);
  ~FrameRecorder();
  FrameRecorder(const FrameRecorder&) = delete;
  FrameRecorder& operator=(const FrameRecorder&) = delete;

  std::uint32_t width() const;
  std::uint32_t height() const;
  std::size_t pipelineCount() const;
  // Whether the scene draws with the stencil reference written by the pixel shader (`Executor::stencilFromShader`): the device allows it and its driver made the pipelines.
  bool stencilFromShader() const;

  // Makes the sized part (the scene targets, the temporal resolve, the HUD target and the composition) for a new picture size, after the GPU has finished every frame in flight, and
  // drops the history, so that the next picture is a cut. The scene on the GPU and the pipelines stay. Does nothing for the size it has. Throws rhi::Error for a device failure, and the recorder is then as it was (the new part is made before the old is released).
  // The streams after it must be built for the new size.
  void resize(std::uint32_t width, std::uint32_t height);

  // Takes the recorder's one-picture part from `pool` from now on (`FrameTargetPool`; now and at every resize): the pool's part of its size and resolve in place of its own (after the GPU has finished with
  // its own when the recorder has submitted a list; then the history is dropped), or, when the pool has none, its own given to the pool. Makes nothing. Submit thread.
  void shareTargets(std::shared_ptr<FrameTargetPool> pool);

  // Puts a scene made away from the frames (`StagedScene`, on any thread) in place of the one the recorder was made with (the attract's next demo has another course and cars): its copies are submitted and the
  // next frame draws it, with no wait for the GPU; the HUD's pass, the sized part, the slots and the clock are kept (the HUD's sheets too: a race whose HUD pictures differ also calls `useHudSheets`), and the
  // history is dropped. Submit thread. Throws rhi::Error for a device failure.
  void replaceScene(StagedScene& staged);
  // The pictures a split frame (`recordViews`) will have, told by a host that knows them before the first (a two-player race: its two halves): the views' passes and targets are made now (waiting for the GPU once) and
  // their vendor contexts warmed, so that the first split frame does neither. A recorder that is not told keeps making them at its first split frame. At most `view::kMaxViews`; a rectangle of another size than the
  // frame's views will have is made again then. With no rectangle it only warms the whole picture's vendor context (a recorder made with its scene, not given one by `replaceScene`). Submit thread; throws rhi::Error for a device failure.
  void prepareViews(std::span<const PictureRect> rects);
  // Puts a scene of nothing in place of the one drawn (docs/status/k8/memory.md P6, P3, P4: a scene no picture shows until the next `replaceScene`), with no wait for the GPU: the old scene's resources go to the
  // retire queue as at a swap, and so are the HUD's layer pictures (the next record makes them again). **Nothing may be drawn with the recorder until the next `replaceScene`**: a stream that names a mesh or a material fails its check (`Executor::check`). Submit thread. Throws
  // rhi::Error for a device failure.
  void dropScene();   // (the executor's own scene of nothing, made at the first drop and kept: `Executor::dropScene`)
  // The pass that skins the opening cinematic's character on the GPU, for the scene in place (`Executor::setCharacterSkin`; null: none). A scene put in place after it has none.
  void setCharacterSkin(CharacterSkinPass* pass);   // (borrowed: the caller's owner outlives the recorder)
  unsigned frameSlots() const;
  // Ray tracing (K9 RT1): the ray-traced world of the scene in place (`Executor::enableRayTracing`: built at once, waiting for the GPU: the load's). The caller passes `rtOptionsOf(settings)` (on when `Settings::rayShadows` or `rayReflections` is); default off, and a recorder that never calls it holds and records nothing of it. Submit thread.
  void enableRayTracing(const Scene& scene, const RtOptions& options, std::shared_ptr<const RtGeometryTable> table = nullptr);   // `table` as for `StagedScene`
  const RtBuildStats* rayTracingStats() const;   // null: no ray-traced world
  const RtBakeStats* bakeStats() const;          // RT lighting (L2a): the load's bake of the course's light; null: none
  // The dev check picture of the ray-traced world (`Executor::setRayTracingDebug`, RT M4): with a view set each frame also draws it; `rayTracingDebugPicture()` is the last one (the render size, RGBA8; null before the first).
  void setRayTracingDebug(RtDebugView view, std::vector<std::uint32_t> materialPalette = {});
  std::shared_ptr<rhi::Texture> rayTracingDebugPicture() const;
  std::uint64_t sceneTextureLevels() const;      // the mip levels of the scene's pictures on the GPU, summed
  // The time a vendor resolve is told passed since the last picture, instead of the clock's (seconds; the default 0 keeps the clock's): a deterministic run sets the tick's share (1/60 s over the pictures drawn in a tick), as
  // the wall clock's time between its pictures is not reproducible.
  void setFixedPictureInterval(float seconds);
  // The anti-aliasing the recorder resolves with: the mode it was made with, or Taa when that one's upscaler could not be made (decided once, at construction).
  AntiAliasing antiAliasing() const;
  // Why the mode asked for fell back to Taa, from the device (empty when it did not): for the host to log once at window open.
  const std::string& antiAliasingNote() const;
  // The HUD's pictures of another race (playtest 2 A: the player's next race, whose course has its own map and whose car may have another kind), in two steps so that a swap is whole or not at all:
  // `makeHudSheets` uploads them (one copy list, waited for: a few sheets, at the end of the race's black wait) and changes nothing the frames draw with; `useHudSheets` puts them in place for both layer passes
  // from the next frame, and the old sheets go to the device's retire queue for the frames in flight (no wait). Submit thread. `makeHudSheets` throws rhi::Error for a device failure.
  std::shared_ptr<const HudSheets> makeHudSheets(std::span<const assets::HudSheet> hudSheets) const;
  void useHudSheets(std::shared_ptr<const HudSheets> sheets);
  // The copies of `replaceScene` alone, in slices: submits the next `budget` bytes now (no wait) while the old scene is still the one drawn, so that `replaceScene` has little left to submit. Submit thread.
  void uploadSlice(StagedScene& staged, std::uint64_t budget);
  // The copies left, now, waiting for the copy ring's room at most `maxWaits` times (`Executor::uploadRest`). Submit thread.
  void uploadRest(StagedScene& staged, std::uint32_t maxWaits = ~std::uint32_t{0});
  // The ray-traced world's builds in slices with no wait once the copies are all submitted (`Executor::stepRayTracing`, K9 RT2); true when there is nothing left (or no ray-traced world). Submit thread.
  bool stepRayTracing(StagedScene& staged, double budgetMs);
  // Whether the scene in place is whole on the GPU. The simulation never waits on this: a caller draws a picture of nothing until it is (`RecorderSink`).
  bool sceneReady() const;
  // Ends the recorder's use (submit thread): waits until the GPU is past every list it or its executor submitted (no wait when it already is), then latches it, so that its destruction makes no device
  // call and may run on any thread (`Executor::noteGpuDone`; nothing else of it waits or submits as it goes). After it, `record`, `recordSecondPicture`, `recordViews` and `recordBlank` fail and `resize`,
  // `uploadSlice`, `replaceScene` and `useHudSheets` throw std::logic_error. Fails, latched all the same, when the wait finds the device lost (nothing is left to wait for).
  core::Status noteGpuDone();

  // Draws `stream` (built for this size) into `output` and gives `output` the usage `finalUse`. Returns the fence value the GPU reaches after the frame (a part of a pool last drawn by another recorder drops the history first: `FrameTargetPool`). Fails, with the history as it was before the frame,
  // for a stream or an output the passes refuse; the list begun for it is submitted as far as it was recorded (the executor has already used the slot's buffers), so no list is left open.
  core::Outcome<std::uint64_t> record(const CommandStream& stream, rhi::Texture& output, std::uint32_t finalUse);

  // How many command lists a one-view picture's scene pass is recorded in at most (K10 deck pacing, `planSceneParts`): each part is submitted as soon as it is recorded, so the GPU starts on the first draws while the CPU records
  // the rest; the picture is the same whatever the number (the same draws in the same order). A picture with few draws takes fewer parts, down to one list (today's path), and 0 or 1 asks for the one list always. Default
  // Not for the split screen's views (one list). **A recorder is made with one list**: only the host's windowed run asks for more (`kDefaultSceneParts` on Direct3D 12, one list on Metal, unless `--scene-parts` says: `host::live::defaultSceneParts`) for the race's, the menus', (K10 cinematic parts) the cinematic's and (K10 demo race) the demos' recorder; the
  // tools' and the deterministic run's draw in one list unless asked. A picture with a pre-grade layer (the cinematic's) draws that layer in a list of its own first, whatever the number (`RecordTimes::firstFence` is that list's). `minWeight` is the least weight of a part (`kMinWeightPerPart`; a test makes it small to cut a small stream). Submit thread; takes effect from the next picture.
  void setSceneParts(unsigned parts, std::uint32_t minWeight = kMinWeightPerPart);

  // A second picture of the same scene beside `record`'s (the menus' dissolve between two car shots, playtest 4): drawn with targets and a resolve history of its own (made at the output's size), in the view-1 unit of the
  // slot's buffers, and touching the one picture's history in no way, so that neither picture is a cut of the other. The same scene, no second upload. Fails as `record` does.
  core::Outcome<std::uint64_t> recordSecondPicture(const CommandStream& stream, rhi::Texture& output, std::uint32_t finalUse);

  // Draws the views of a frame (`FrameViews`): one view fills the output and is `record`'s; two are each a picture of their own size drawn into their rectangle of `output` (K6 H1a, the split screen:
  // the scene pass, the resolve against the view's own history, the HUD and the composition per view, all in one command list). Each stream must have been built for its rectangle's size. Fails as `record` does.
  core::Outcome<std::uint64_t> recordViews(const FrameViews& views, rhi::Texture& output, std::uint32_t finalUse);

  // A picture of nothing (a tick with no camera: the intro's, the demo's): `output` cleared to black and given `finalUse`, the history dropped so that the next picture is a cut.
  core::Outcome<std::uint64_t> recordBlank(rhi::Texture& output, std::uint32_t finalUse);

  // A picture that was not the scene's (the Namco logo's, from `LogoRecorder`) was drawn into the target: the history is dropped, so that the next scene picture is a cut, and the times of the last picture
  // (`lastTimes`) are cleared, because nothing of it was timed by pass.
  void noteForeignPicture();
  // For the recorder that is on screen when it draws no scene this picture (a fade, a tick with no pose): makes its vendor contexts now when it has a scene in place and they were given back by the idle release, so
  // that its next scene picture does not (`recordBlank` does the same for a black picture). Not for a recorder that is parked: nothing warms from `noteForeignPicture`, which the sink calls for the recorders not shown.
  // Submit thread.
  void warmIfCold();

  // Waits for the GPU and reads back the inputs of the last picture (`PictureInputs`), for the check of the resolve's. Throws rhi::Error for a device failure.
  PictureInputs readInputs();

  // What `record` or `recordBlank` just spent on the CPU.
  const RecordTimes& lastTimes() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace kamata::render
