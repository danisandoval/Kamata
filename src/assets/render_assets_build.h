#pragma once
// Making the renderer's assets from the user's game (render_assets.h holds what comes out): the course the race is on and the cars of its grid.
#include <cstdint>
#include <optional>
#include <span>

#include "assets/course_pack.h"
#include "assets/executable_image.h"
#include "assets/game_files.h"
#include "assets/render_assets.h"
#include "assets/scenery_models.h"
#include "assets/texture/car_paint.h"
#include "core/outcome.h"

namespace kamata::assets {

core::Outcome<RenderSun> readCourseSun(const ExecutableImage& image, const LightRelease& light, std::uint32_t group, std::uint32_t sub);

// What the race asks of the car side: its model, body variant, part set (the wheel type), the colour entry (negative: the player's own colours) with those colours, and the number.
struct RaceCarRequest {
  std::int32_t model = 0;
  std::int32_t bodyVariant = 0;
  std::int32_t partSet = 0;   // the wheels' hub faces: bundle `+7` plus it (`0x22C598`), 0 to 2
  std::int32_t colour = 0;
  CarColours ownColours{};  // used when `colour` is negative
  std::optional<std::uint32_t> number;
};

// Reads the course of `courseEntryIndex` (its place in the release's list of course entries) and the cars of the race from the user's game, on `threads` threads (the
// result does not depend on the count). `courseGroup` is the race's course group (it picks the pack whose colour table paints the cars and holds the scenery objects). `scenery` are the types of scenery object
// the race's events name (`SceneryTypeRequest`; none: the race has no scenery). Fails, naming the part.
core::Outcome<RenderAssets> buildRenderAssets(GameFiles& game, const ExecutableImage& image, std::size_t courseEntryIndex, std::uint32_t courseGroup, std::span<const RaceCarRequest> cars,
                                              unsigned threads, std::span<const SceneryTypeRequest> scenery = {});

// Adds `cars` to `assets`: the level-of-detail tables, the wheels' facing points, the models, and the textures painted for each (the pack's colour table `pack` for a request whose `colour` is not negative, which may then be
// null). The scene's other parts are the caller's (`buildRenderAssets` calls this after the course's). Fails, naming the car.
// Sets the cars' reflection map to the sky of the reflection file `entry` alone (the strips' pictures are one black pixel): the opening cinematic's, whose cars reflect the sky picture as it is. Fails, naming the entry.
core::Status addRenderReflectionSky(GameFiles& game, std::uint32_t entry, RenderAssets& assets);

// Sets `assets.menuReflection` to the menus' three maps (the release's `menuCarEntry`, `menuEngineEntry` and `menuAwardEntry` read through `menuTex0`; docs/formats/MENU_REFLECTION.md). Fails, naming the entry.
core::Status addRenderMenuReflection(GameFiles& game, RenderAssets& assets);

// Sets `assets.turntableSweep` to the status report's turntable sweep picture (the release's `turntableSweepEntry` read through `turntableSweepTex0`; docs/behaviour/menus/status_report.md, "The turntable sweep"): a menu
// set that draws the turntable only. Fails, naming the entry.
core::Status addRenderTurntableSweep(GameFiles& game, RenderAssets& assets);

core::Status addRenderCars(GameFiles& game, const ExecutableImage& image, const CoursePack* pack, std::span<const RaceCarRequest> cars, unsigned threads, RenderAssets& assets);

}  // namespace kamata::assets
