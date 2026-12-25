#pragma once
// A menu layer, recorded and submitted: a `Layer2d` (the menus' `render::menu::buildMenuLayer`) drawn by the HUD pass into a target of its own and put over an output with `MenuOverPass`. The
// output keeps what it holds (the frozen race behind the pause: the loop has just drawn it) or is cleared to black first (the menus). It owns the HUD's pictures it draws the glyphs from (the font's sheet), its
// target (made for the output's size at its first use and again when the size changes, after the GPU has finished with the old) and the slots of the HUD pass's buffers. It touches no scene's history. Not thread safe: the submit thread's.
#include <cstdint>
#include <memory>
#include <span>

#include "assets/hud/hud_art.h"
#include "core/outcome.h"
#include "render/frontend/course_card_trail.h"
#include "render/frontend/layer2d.h"
#include "render/frontend/menu_figure_draw.h"
#include "rhi/gpu.h"

namespace kamata::render {

class MenuRecorder {
 public:
  // Uploads `sheets` (`HudArt::sheets`; texture id `kFirstHudTexture + i` is sheet i). `frameSlots` menus may be in flight. Throws rhi::Error for a device failure. `device` must outlive the recorder.
  MenuRecorder(rhi::Device& device, std::span<const assets::HudSheet> sheets, unsigned frameSlots = 2);
  ~MenuRecorder();
  MenuRecorder(const MenuRecorder&) = delete;
  MenuRecorder& operator=(const MenuRecorder&) = delete;

  // Writes `sheet` over sheet `index` of the sheets the recorder was made with (the same size; K8 H2: the mode band's picture). Waits for the menus still in flight first, so that it may be called between two `draw`s.
  // Throws rhi::Error for an index or size that does not fit or a device failure.
  void replaceSheet(std::size_t index, const assets::HudSheet& sheet);

  // The output-sized pictures go: the HUD target, the layer's pictures, the course card trail's and the silhouette's (memory audit 2026-12-10, C: a race holds none of the menus' pictures). Waits for the menus
  // still in flight first. The next draw makes what it needs again; the trail begins black, as after its `reset`. The sheets stay.
  void releasePictures();

  // How many layers were not drawn again because the HUD target already held them (quads only, nothing bound).
  std::uint64_t reusedLayers() const;

  // Draws `layer` (built for `output`'s aspect) over `output` (RGBA8), cleared to black first when `clearFirst`, and gives `output` `finalUse`. Returns the fence value the GPU reaches after it. Fails, with nothing drawn, for a layer the
  // HUD pass refuses.
  core::Outcome<std::uint64_t> draw(const Layer2d& layer, bool clearFirst, rhi::Texture& output, std::uint32_t finalUse);

  // The same with the pictures other passes draw for the layer. The menus' course card trail (K8 U6, course_card_trail.h): on a new game tick (`newTick`) the trail is reset when the record says so and advanced
  // when it holds a view; every draw then binds the trail's latest buffers as the layer's bound pictures (`kBoundPicture0` A, `kBoundPicture1` B). A draw between two ticks (a faster output) shows the same
  // buffers. The main menu's silhouette (menu_figure_draw.h): a figure with triangles is drawn into a coverage picture on a new game tick (or when the picture has none for this size yet) and bound as
  // `kBoundPicture0` on every draw (a build has a card view or a figure, never both). Fails, with nothing drawn, for a layer the HUD pass refuses, a record over a pass's capacity, or a drawn trail and a figure together.
  core::Outcome<std::uint64_t> draw(const Layer2d& layer, const CourseCardTrail& trail, const MenuFigureDraw& figure, bool newTick, bool clearFirst, rhi::Texture& output, std::uint32_t finalUse);

  // The same picture in two lists, for a menu whose 3D scene is recorded between them (K10 car selection): `prepare` draws the layer (and the trail's and the figure's pictures) into the HUD target of a `width` x `height`
  // output and submits it at once, so the GPU draws it while the CPU records the scene; `compose` then puts it over `output` (cleared to black first when `clearFirst`; `output`'s size is the prepared one's) and gives
  // `output` `finalUse`. Each returns the fence of its list. One `compose` follows each `prepare`; a `prepare` that is not followed by one (a picture that failed in between) is dropped. The same pictures as `draw`.
  core::Outcome<std::uint64_t> prepare(const Layer2d& layer, const CourseCardTrail& trail, const MenuFigureDraw& figure, bool newTick, std::uint32_t width, std::uint32_t height);
  core::Outcome<std::uint64_t> compose(bool clearFirst, rhi::Texture& output, std::uint32_t finalUse);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace kamata::render
