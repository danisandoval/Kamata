#include "load/disc_game.h"
#include "core/race_mode.h"

#include "assets/hud/hud_art_build.h"

#include <string>
#include <vector>

#include "assets/geometry/course_geometry.h"
#include "assets/render_assets_build.h"
#include "load/camera_constants_load.h"
#include "load/car_model_load.h"
#include "load/draw_data_load.h"
#include "load/fog_data_load.h"
#include "load/intro_path_load.h"
#include "load/light_data_load.h"
#include "load/pad_data_load.h"
#include "load/race_tables_load.h"
#include "load/reflection_data_load.h"
#include "load/scenery_data_load.h"
#include "load/specification_load.h"

namespace kamata::load {

core::Outcome<std::unique_ptr<DiscGame>> DiscGame::open(const std::filesystem::path& disc, std::span<const std::filesystem::path> mods) {
  using Result = core::Outcome<std::unique_ptr<DiscGame>>;
  auto files = assets::GameFiles::open(disc, mods);
  if (!files.ok()) return Result::failure("opening the disc: " + files.error);
  auto bytes = assets::readWholeFile(files.value->files(), files.value->release().bootExecutable);
  if (!bytes.ok()) return Result::failure("reading the executable: " + bytes.error);
  auto image = assets::ExecutableImage::parse(std::move(bytes.value));
  if (!image.ok()) return Result::failure("parsing the executable: " + image.error);
  return Result::success(std::unique_ptr<DiscGame>(new DiscGame(std::move(files.value), std::move(image.value))));
}

core::Outcome<LoadedRace> DiscGame::raceData(const RaceSelection& selection) {
  using Result = core::Outcome<LoadedRace>;
  auto race = loadRaceData(release(), image_, selection, archiveEntryReader(*files_));
  if (!race.ok()) return race;
  auto pad = loadPadData(image_);
  if (!pad.ok()) return Result::failure("the pad driver's tables: " + pad.error);
  race.value.data->pad = std::move(pad.value);
  return race;
}

core::Outcome<std::array<std::int32_t, sim::kDemoRampGroups>> DiscGame::demoCars() {
  using Result = core::Outcome<std::array<std::int32_t, sim::kDemoRampGroups>>;
  const EntryReader readEntry = archiveEntryReader(*files_);
  std::array<std::int32_t, sim::kDemoRampGroups> cars{};
  // Only the groups the selector's list holds (0 to 6) have a demo; group 7's entry is no demo's class table (its first word is 15) and the selector never picks it, so its count stays 0.
  for (std::uint32_t group = 0; group < sim::kDemoListSize; ++group) {
    const std::string name = "the demo of group " + std::to_string(group);
    const auto number = classTableEntry(image_, {core::RaceMode::Demo, 0, 0, static_cast<std::int32_t>(group)});
    if (!number.ok()) return Result::failure(name + ": " + number.error);
    if (!number.value) return Result::failure(name + " has no class table");
    const auto table = readEntry(*number.value);
    if (!table.ok()) return Result::failure(name + ": the class table (entry " + std::to_string(*number.value) + "): " + table.error);
    const auto count = classCountOf(table.value);
    if (!count.ok()) return Result::failure(name + ": " + count.error);
    if (count.value != 10 && count.value != 12) return Result::failure(name + ": no measured wait for " + std::to_string(count.value) + " cars (the loads measured have 10 or 12)");
    cars[group] = count.value;
  }
  return Result::success(cars);
}

core::Outcome<std::array<std::int32_t, sim::kDemoRampGroups>> DiscGame::previewCars() {
  using Result = core::Outcome<std::array<std::int32_t, sim::kDemoRampGroups>>;
  const EntryReader readEntry = archiveEntryReader(*files_);
  std::array<std::int32_t, sim::kDemoRampGroups> cars{};
  for (std::uint32_t group = 0; group < sim::kDemoListSize; ++group) {
    const std::string name = "the music player's preview of group " + std::to_string(group);
    const auto number = classTableEntry(image_, {core::RaceMode::Demo, 0, 1, static_cast<std::int32_t>(group)});
    if (!number.ok()) return Result::failure(name + ": " + number.error);
    if (!number.value) continue;
    const auto table = readEntry(*number.value);
    if (!table.ok()) return Result::failure(name + ": the class table (entry " + std::to_string(*number.value) + "): " + table.error);
    const auto count = classCountOf(table.value);
    if (count.ok() && count.value > 0) cars[group] = count.value;
  }
  return Result::success(cars);
}

core::Outcome<sim::SoundData> DiscGame::soundData(const SoundLoadRequest& request) {
  return loadSoundData(image_, request, archiveEntryReader(*files_));
}

core::Outcome<sim::ViewData> DiscGame::viewData(const RaceSelection& selection) {
  using Result = core::Outcome<sim::ViewData>;
  const auto course = assets::courseIndexOf(release(), selection.group, selection.courseSub);
  if (!course.ok()) return Result::failure("the view's course: " + course.error);
  const auto file = files_->archive().readUnpacked(release().geometry.courseEntries[course.value]);
  if (!file.ok()) return Result::failure("the course file: " + file.error);
  auto lifted = assets::geometry::liftCourse(assets::geometry::FileView::stored(file.value));
  if (!lifted.ok()) return Result::failure("the course geometry: " + lifted.error);
  auto draw = loadDrawData(lifted.value.visibility, image_);
  if (!draw.ok()) return Result::failure("the draw data: " + draw.error);
  auto camera = loadCameraConstants(image_);
  if (!camera.ok()) return Result::failure("the camera's constants: " + camera.error);
  const std::uint32_t courseKey = assets::courseKeyOf(release(), selection.group, selection.courseSub);
  const auto lightEntry = lightEntryOf(release(), image_, courseKey);
  if (!lightEntry.ok()) return Result::failure(lightEntry.error);
  const auto lightFile = files_->archive().readUnpacked(lightEntry.value);
  if (!lightFile.ok()) return Result::failure("the light file: " + lightFile.error);
  auto light = loadLightData(lightFile.value, image_, release().light);
  if (!light.ok()) return Result::failure("the light data: " + light.error);
  draw.value.light = std::move(light.value);
  draw.value.cull.projectionYScale = camera.value.projectionYScale;
  auto fog = loadFogData(image_, release().fog, courseKey);
  if (!fog.ok()) return Result::failure("the fog data: " + fog.error);
  draw.value.fog = std::move(fog.value);
  auto reflection = loadReflectionData(image_, release().reflection);
  if (!reflection.ok()) return Result::failure("the reflection modes: " + reflection.error);
  draw.value.reflection = std::move(reflection.value);
  auto billboard = loadBillboardTint(image_, courseKey);
  if (!billboard.ok()) return Result::failure("the billboards' colour weight: " + billboard.error);
  draw.value.billboard = billboard.value;
  const auto pathFile = readRaceCameraPath(release(), image_, selection, archiveEntryReader(*files_));
  if (!pathFile.ok()) return Result::failure(pathFile.error);
  auto intro = loadIntroPath(pathFile.value);
  if (!intro.ok()) return Result::failure("the flyover's shots: " + intro.error);
  const auto sceneryPack = files_->archive().readUnpacked(release().scenery.firstPackEntry + static_cast<std::uint32_t>(selection.group));
  if (!sceneryPack.ok()) return Result::failure("the scenery pack: " + sceneryPack.error);
  // A viewed run is never a demo or a replay (`sim::isViewed`), so the race's table of events is the one it reads.
  const SceneryRequest sceneryRequest{static_cast<std::uint32_t>(selection.group), static_cast<std::uint32_t>(selection.courseSub), selection.reverse, selection.mode == core::RaceMode::Demo, draw.value.light.nodeCount};   // the demo reads the silent table (scenery-objects.md 1.4)
  auto scenery = loadSceneryData(release(), image_, sceneryPack.value, sceneryRequest);
  if (!scenery.ok()) return Result::failure(scenery.error);
  auto demo = loadDemoPath(pathFile.value);
  if (!demo.ok()) return Result::failure("the demo camera's shots: " + demo.error);
  sim::ViewData view;
  view.camera = camera.value;
  view.scenery = std::move(scenery.value);
  view.intro = std::move(intro.value);
  view.demo = std::move(demo.value);
  view.draw = std::move(draw.value);
  return Result::success(std::move(view));
}

core::Outcome<sim::CarModel> DiscGame::carModel(std::int32_t model) {
  using Result = core::Outcome<sim::CarModel>;
  const assets::GeometryRelease& cars = release().geometry;
  if (model < 0 || model >= static_cast<std::int32_t>(cars.carModels)) return Result::failure("the car model " + std::to_string(model) + " is not one of the disc's " + std::to_string(cars.carModels));
  const auto body = files_->archive().readUnpacked(bodyEntryOf(cars, model));
  if (!body.ok()) return Result::failure("the body file of car model " + std::to_string(model) + ": " + body.error);
  return loadCarModel(body.value);
}

core::Outcome<assets::RenderAssets> DiscGame::renderAssets(const RaceSelection& selection, const GridEntries& entries, unsigned threads) {
  using Result = core::Outcome<assets::RenderAssets>;
  if (const core::Status valid = validateSelection(selection); !valid.ok()) return Result::failure(valid.error);
  const auto course = assets::courseIndexOf(release(), selection.group, selection.courseSub);
  if (!course.ok()) return Result::failure(course.error);

  std::vector<assets::RaceCarRequest> cars;
  for (std::int32_t n = 0; n < selection.carCount; ++n) {
    const CarEntry& car = entries[static_cast<std::size_t>(n)];
    assets::RaceCarRequest request;
    request.model = car.model;
    request.bodyVariant = car.bodyVariant;
    request.partSet = car.partSet;   // the wheel type (issue #29)
    request.colour = car.colour;
    if (car.number >= 0) request.number = static_cast<std::uint32_t>(car.number);
    if (car.colour < 0) {
      if (n >= selection.playerCount) return Result::failure("car " + std::to_string(n) + " is a computer car with no colour entry");
      const PlayerMenu& menu = selection.players[static_cast<std::size_t>(n)];
      for (std::size_t i = 0; i < request.ownColours.size(); ++i) {
        for (std::size_t c = 0; c < request.ownColours[i].size(); ++c) {
          const std::int32_t value = menu.ownColours[i][c];
          if (value < 0 || value > 255) return Result::failure("player " + std::to_string(n) + "'s own colour " + std::to_string(i) + " has the channel " + std::to_string(c) + " at " + std::to_string(value) + ", not a byte");
          request.ownColours[i][c] = static_cast<std::uint8_t>(value);
        }
      }
    }
    cars.push_back(request);
  }
  // The same table of events `viewData` loads (a viewed run is never a demo or a replay).
  const auto scenery = sceneryTypeRequests(release(), image_, static_cast<std::uint32_t>(selection.group), selection.reverse, selection.mode == core::RaceMode::Demo);
  if (!scenery.ok()) return Result::failure(scenery.error);
  return raceRenderAssets(course.value, static_cast<std::uint32_t>(selection.group), cars, threads, scenery.value);
}

core::Outcome<assets::RenderAssets> DiscGame::raceRenderAssets(std::size_t courseIndex, std::uint32_t group, std::span<const assets::RaceCarRequest> cars, unsigned threads, std::span<const assets::SceneryTypeRequest> scenery) {
  using Result = core::Outcome<assets::RenderAssets>;
  const auto modes = loadReflectionData(image_, release().reflection);
  if (!modes.ok()) return Result::failure("the reflection modes: " + modes.error);
  auto built = assets::buildRenderAssets(*files_, image_, courseIndex, group, cars, threads, scenery);
  if (!built.ok()) return built;
  if (const core::Status picture = checkModeThreePicture(modes.value, group, built.value.reflection.hasModeThree); !picture.ok()) return Result::failure(picture.error);
  return built;
}

core::Outcome<assets::HudArt> DiscGame::hudArt(const RaceSelection& selection, std::int32_t kind) {
  // The HUD's map is the race's group's, not the course key's (the original hands the hub's group word to the HUD's loader, `0x251710`, which keeps it for the map markers' row and the
  // map file; observed against Fukami's frame of the owner's race, group 2: docs/behaviour/hud.md 9.4).
  if (selection.group < 0) return core::Outcome<assets::HudArt>::failure("the race's group is " + std::to_string(selection.group));
  return assets::buildHudArt(*files_, image_, kind, static_cast<std::uint32_t>(selection.group), static_cast<std::uint32_t>(rankTableEntry(selection)));
}

core::Outcome<LogoData> DiscGame::logoData() {
  using Result = core::Outcome<LogoData>;
  auto file = assets::loadLogoFile(*files_);
  if (!file.ok()) return Result::failure("the logo's file: " + file.error);
  auto words = assets::readLogoWords(image_, release());
  if (!words.ok()) return Result::failure("the logo's words: " + words.error);
  auto sceneWords = assets::readLogoSceneWords(image_, release());
  if (!sceneWords.ok()) return Result::failure("the logo's scene words: " + sceneWords.error);
  return Result::success(LogoData{std::move(file.value), words.value, sceneWords.value});
}

core::Outcome<TitleData> DiscGame::titleData() {
  using Result = core::Outcome<TitleData>;
  const auto words = assets::readTitleWords(image_, release());
  if (!words.ok()) return Result::failure("the title's words: " + words.error);
  auto art = assets::readTitleArt(image_, release());
  if (!art.ok()) return Result::failure(art.error);
  return Result::success(TitleData{words.value, std::move(art.value)});
}

core::Outcome<assets::LoadingArt> DiscGame::loadingData() { return assets::readLoadingArt(image_, release()); }

}  // namespace kamata::load
