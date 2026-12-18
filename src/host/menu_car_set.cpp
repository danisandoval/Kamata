#include "host/menu_car_set.h"

#include <algorithm>
#include <string>
#include <utility>

#include "assets/course_pack.h"
#include "assets/menu_engine.h"
#include "assets/render_assets.h"
#include "assets/render_assets_build.h"
#include "assets/texture/car_chain_bundle.h"
#include "assets/texture/car_paint.h"
#include "assets/texture/car_texture_file.h"
#include "assets/turntable_path.h"
#include "assets/vs_camera_rows.h"
#include "core/atan.h"
#include "core/square_root.h"
#include "load/car_model_load.h"
#include "load/game_constants_load.h"
#include "sim/car_build.h"
#include "sim/car_draw_frame.h"

namespace kamata::host {

namespace {

// The menus' projection (D1462, corrected in part 2): `0x25A8C0` (the menus' set-up) writes the focal 512 (0x1DE0CB0, which the car select writes again at its case 2), the x scale 1 and the y scale 0.46 (the word at gp - 0x7244);
// the planes cover the cars (units of 1/16 metre) and the floor.
constexpr float kFocal = 512.0f, kYScale = 0.46f, kHalfLines = 112.0f, kHalfColumns = 320.0f;
constexpr float kNear = 4.0f, kFar = 30000.0f;
constexpr std::uint32_t kCarRowBytes = 12;   // the car table's rows (`MenuTableRelease::carTable`): halfword 0 the model, halfword 2 the engine

using LookResult = core::Outcome<MenuSceneLook>;

assets::RenderTexture onePixel() {
  assets::RenderTexture texture;
  texture.width = texture.height = 1;
  texture.levels.push_back({0u});
  return texture;
}

// A light's direction as the car draw takes it (towards the light): the block's vector normalised by `0x25A818` (`0x2CA2E0`), then times -1 and normalised again by `0x2CA8E8` (the same fix-up the course's light file gets, draw-select.md 4).
core::Vec4 towardsLight(float x, float y, float z) {
  const float length = core::squareRoot(x * x + y * y + z * z);
  const float ux = x / length, uy = y / length, uz = z / length;
  const float back = core::squareRoot(ux * ux + uy * uy + uz * uz);
  return {-ux / back, -uy / back, -uz / back, 0.0f};
}

template <std::size_t N>
std::array<float, N> floatsAt(assets::ImageReader& reader, std::uint32_t address) {
  std::array<float, N> out{};
  for (std::size_t i = 0; i < N; ++i) out[i] = reader.f32(address + 4u * static_cast<std::uint32_t>(i));
  return out;
}

// `0x266650`: light 0 points along (k0, 1, k0) with colour (k1, k1, k1); light 1 along (1, k4, -1) with colour (k3, k3, k0); light 2 along (k5, k2, k6) with colour (k0, k0, k0); the ambient is (k2, k2, k2).
// Those vectors point the way the light travels (y runs down); the car draw takes the direction towards the light, so each is normalised and negated (`towardsLight`).
view::LightFacts listLightOf(const std::array<float, 7>& k) {
  view::LightFacts light;
  light.count = 3;
  light.directional[0] = {towardsLight(k[0], 1.0f, k[0]), {k[1], k[1], k[1]}};
  light.directional[1] = {towardsLight(1.0f, k[4], -1.0f), {k[3], k[3], k[0]}};
  light.directional[2] = {towardsLight(k[5], k[2], k[6]), {k[0], k[0], k[0]}};
  light.ambient = {k[2], k[2], k[2]};
  return light;
}

// `0x266810`, the engine's set (the colour and gearbox pages): seven floats c0 .. c6. Light 0 along (c0, 1, c0) in colour c1; light 1 along (1, c3, -1) in (c2, c2, c0); light 2 along (c4, c5, c6) in c0; the
// ambient c2. Not the list's rule (its vectors and colours take other floats); the same fix-up (`towardsLight`).
view::LightFacts engineLightOf(const std::array<float, 7>& c) {
  view::LightFacts light;
  light.count = 3;
  light.directional[0] = {towardsLight(c[0], 1.0f, c[0]), {c[1], c[1], c[1]}};
  light.directional[1] = {towardsLight(1.0f, c[3], -1.0f), {c[2], c[2], c[0]}};
  light.directional[2] = {towardsLight(c[4], c[5], c[6]), {c[0], c[0], c[0]}};
  light.ambient = {c[2], c[2], c[2]};
  return light;
}

// `0x266730`, the second set the reflection is lit with: the same vectors as the first but light 0's colour and the ambient, from the six floats a (the first set's k0), b, c, d, e, f. Light 0 along (a, 1, a) in colour b;
// light 1 along (1, b, -1) in (c, c, a); light 2 along (d, e, f) in a; the ambient a. The reflection is the car drawn through a mirrored screen matrix, its normals lit before the mirror: here the mirror is in the world
// matrices, so the directions' y is negated.
view::LightFacts reflectionLightOf(const std::array<float, 6>& m) {
  const auto mirrored = [](core::Vec4 direction, view::Colour colour) {
    direction.y = -direction.y;
    return view::DirectionalLight{direction, colour};
  };
  view::LightFacts light;
  light.count = 3;
  light.directional[0] = mirrored(towardsLight(m[0], 1.0f, m[0]), {m[1], m[1], m[1]});
  light.directional[1] = mirrored(towardsLight(1.0f, m[1], -1.0f), {m[2], m[2], m[0]});
  light.directional[2] = mirrored(towardsLight(m[3], m[4], m[5]), {m[0], m[0], m[0]});
  light.ambient = {m[0], m[0], m[0]};
  return light;
}

// `0x2668F0`, the awards' set (playtest 4): light 0 along (35, 25, 60) in 0.5; light 1 along (-70, 12, 0) in `dim`; light 2 along (35, 0, -60) in `grey`, which is also the ambient. Immediates of the function, the
// vectors normalised and negated as the list's are (`0x25A818`, `towardsLight`).
view::LightFacts awardLightOf(float grey, float dim) {
  view::LightFacts light;
  light.count = 3;
  light.directional[0] = {towardsLight(35.0f, 25.0f, 60.0f), {0.5f, 0.5f, 0.5f}};
  light.directional[1] = {towardsLight(-70.0f, 12.0f, 0.0f), {dim, dim, dim}};
  light.directional[2] = {towardsLight(35.0f, 0.0f, -60.0f), {grey, grey, grey}};
  light.ambient = {grey, grey, grey};
  return light;
}

// `0x27E738`, the turntable's set (playtest 4), written into the light block word by word (not through `0x25A818`): light 0 along (2, 2, -2) in (0.5, 0.5, w2); light 1 along (2, 2, 2) in (w0, w0, w3); light 2 along
// (-2, 2, -2) in (w1, w1, w4); the ambient (0.25, 0.25, w0). `0x220ED0` normalises the vectors as the others' are.
view::LightFacts turntableLightOf(const std::array<float, 5>& w) {
  view::LightFacts light;
  light.count = 3;
  light.directional[0] = {towardsLight(2.0f, 2.0f, -2.0f), {0.5f, 0.5f, w[2]}};
  light.directional[1] = {towardsLight(2.0f, 2.0f, 2.0f), {w[0], w[0], w[3]}};
  light.directional[2] = {towardsLight(-2.0f, 2.0f, -2.0f), {w[1], w[1], w[4]}};
  light.ambient = {0.25f, 0.25f, w[0]};
  return light;
}

// `0x25A950`, the menus' scene set-up's set (K8 U5, the factory's car page): light 0 along (0.5, 1, 0.5) in w0; light 1 along (1, w3, -1) in (w2, w2, w1); light 2 along (w4, w5, w6) in w1; the ambient w7.
// Through `0x25A818` as the others' are (`towardsLight`). [read @ 0x25A950]
view::LightFacts sceneLightOf(const std::array<float, 8>& w) {
  view::LightFacts light;
  light.count = 3;
  light.directional[0] = {towardsLight(0.5f, 1.0f, 0.5f), {w[0], w[0], w[0]}};
  light.directional[1] = {towardsLight(1.0f, w[3], -1.0f), {w[2], w[2], w[1]}};
  light.directional[2] = {towardsLight(w[4], w[5], w[6]), {w[1], w[1], w[1]}};
  light.ambient = {w[7], w[7], w[7]};
  return light;
}

// Each slot's shape from its model's measures (`sim::buildCarGeometry`).
core::Outcome<MenuCarShape> shapeOf(assets::GameFiles& game, std::int32_t model) {
  using Result = core::Outcome<MenuCarShape>;
  const auto body = game.archive().readUnpacked(load::bodyEntryOf(game.release().geometry, model));
  if (!body.ok()) return Result::failure("the body file of car model " + std::to_string(model) + ": " + body.error);
  const auto measures = load::loadCarModel(body.value);
  if (!measures.ok()) return Result::failure("the measures of car model " + std::to_string(model) + ": " + measures.error);
  const sim::BuiltCar built = sim::buildCarGeometry(measures.value, sim::kGameCarBuildConstants, 0);
  MenuCarShape shape;
  shape.model = static_cast<std::uint8_t>(model);
  shape.centreOffset = built.centreOffset;
  shape.lift = built.wheels[2].lift;   // the car object's word 0x24E (+0x938 is the third wheel record's lift, +0xB8): the height `0x266F40` stands the list car at
  for (std::size_t wheel = 0; wheel < 4; ++wheel) shape.wheelAnchors[wheel] = sim::wheelDrawAnchor(built.wheels[wheel], built.wheels[wheel].rideVector.y);
  return Result::success(shape);
}

}  // namespace

core::Outcome<MenuSceneLook> readMenuSceneLook(const assets::ExecutableImage& image, const assets::MenuSceneRelease& release) {
  assets::ImageReader reader(image);
  MenuSceneLook look;
  look.carLight = listLightOf(floatsAt<7>(reader, release.carLight));
  look.reflectionLight = reflectionLightOf(floatsAt<6>(reader, release.reflectionLight));
  look.engineLight = engineLightOf(floatsAt<7>(reader, release.engineLight));
  look.awardLight = awardLightOf(reader.f32(release.awardLightGrey), reader.f32(release.awardLightDim));
  look.turntableLight = turntableLightOf(floatsAt<5>(reader, release.turntableLightWords));
  look.sceneLight = sceneLightOf(floatsAt<8>(reader, release.sceneLightWords));
  look.lampCeiling = reader.f32(load::kStatusCeilingTable);   // the first record's index is 0
  look.engineScaleTwo = reader.f32(release.engineScaleTwo);
  look.engineScaleOne = reader.f32(release.engineScaleOne);
  look.garageEngineScale = reader.f32(release.garageEngineScale);
  look.garageTrophyScale = reader.f32(release.garageTrophyScale);
  look.garageMedalScale = reader.f32(release.garageMedalScale);
  if (!reader.status().ok()) return LookResult::failure("the menus' scene constants: " + reader.status().error);
  auto cameras = assets::readVsCameraRows(image, release);
  if (!cameras.ok()) return LookResult::failure(cameras.error);
  look.vsCameras = std::move(cameras.value);
  look.verticalFieldOfView = 2.0f * core::arctangent(kHalfLines / (kYScale * kFocal));
  look.horizontalFieldOfView = 2.0f * core::arctangent(kHalfColumns / kFocal);
  look.nearDistance = kNear;
  look.farDistance = kFar;
  return LookResult::success(look);
}

core::Outcome<std::unique_ptr<FrameBuilder>> makeEmptyMenuFrames(const render::Settings& settings) {
  assets::RenderAssets none;
  none.smoke.mask = none.smoke.layerOne = none.smoke.layerTwo = onePixel();
  none.reflection.sky = onePixel();
  none.reflection.strips.fill(onePixel());   // (a scene holds the cars' reflection pictures whether or not it has cars)
  return FrameBuilder::make(none, assets::HudArt{}, settings, render::MipRule::Lifted, true);
}

core::Status MenuCarSet::addCars(assets::GameFiles& game, const assets::ExecutableImage& image, unsigned threads, assets::RenderAssets& assets) {
  const assets::ReleaseInfo& release = game.release();
  const auto packFile = game.archive().readUnpacked(release.entries.coursePackFirst + plan_.courseGroup);
  if (!packFile.ok()) return core::failed("the course pack of group " + std::to_string(plan_.courseGroup) + ": " + packFile.error);
  const auto pack = assets::parseCoursePack(packFile.value, plan_.courseGroup);
  if (!pack.ok()) return core::failed("the course pack of group " + std::to_string(plan_.courseGroup) + ": " + pack.error);
  std::vector<assets::RaceCarRequest> requests;
  assets::ImageReader reader(image);
  for (std::size_t i = 0; i < plan_.rows.size(); ++i) {
    const std::uint32_t row = plan_.rows[i];
    assets::RaceCarRequest request;
    request.model = reader.u16(release.menu.tables.carTable + row * kCarRowBytes);
    // K8 U5, issue #29, D1464: every car takes the team's look for a model under 12 (`0x2694D0` and `0x274240` load a special car with style and wheel type 0, and paint no number on it: `0x22BC28` is
    // called for a model under 12 only). A number under 0 is taken as 0 (a car under 12 must carry one: its file's number packets name no data), and a style or wheel type past 0 to 2 as 0: only a
    // hand-edited save holds one, and the menus never fail for a save's byte (a race's load refuses it, `menu_race_start.cpp`).
    const bool styled = request.model < assets::kFirstSpecialCarModel;
    const auto below = [](std::int32_t v, std::int32_t count) { return v >= 0 && v < count ? v : 0; };
    request.bodyVariant = styled ? below(plan_.style.bodyVariant, assets::kCarBodyVariants) : 0;
    request.partSet = styled ? below(plan_.style.partSet, assets::kCarPartSets) : 0;
    request.colour = -1;   // the player's own colours: the cars are painted in the team's (the record's colour slot)
    request.ownColours = plan_.colours;
    if (styled) request.number = static_cast<std::uint32_t>(std::max(plan_.style.number, 0));
    requests.push_back(request);
  }
  if (!reader.status().ok()) return core::failed("the car table: " + reader.status().error);
  if (const core::Status cars = assets::addRenderCars(game, image, &pack.value, requests, threads, assets); !cars.ok()) return core::failed("the cars: " + cars.error);
  for (const assets::RaceCarRequest& request : requests) {
    const auto shape = shapeOf(game, request.model);
    if (!shape.ok()) return core::failed(shape.error);
    shapes_.push_back(shape.value);
  }
  return core::done();
}

core::Status MenuCarSet::addEngines(assets::GameFiles& game, unsigned threads, assets::RenderAssets& assets) {
  for (const std::uint32_t engine : plan_.engines) {   // the engines of the colour and gearbox pages: the viewer files `0x2694D0` case 4 loads
    const auto file = game.archive().readUnpacked(game.release().entries.menuEngineFirst + engine);
    if (!file.ok()) return core::failed("the file of menu engine " + std::to_string(engine) + ": " + file.error);
    auto lifted = assets::liftMenuEngine(file.value, threads);
    if (!lifted.ok()) return core::failed(lifted.error + " (engine " + std::to_string(engine) + ")");
    // The car select's GS stream `pt3-w1-cap2` field 2347: ALPHA 0x44 and TEST 0x5140D before the engines' base run (docs/status/k8/results-scenes.md 6.1). The garage's engine view adds its engines here
    // too: no capture of it; it draws them through the same `0x266E00`, which writes neither register, and its driver `0x27C6F0` writes none either (docs/status/k8/u5.md 13).
    lifted.value.base = assets::MenuModelBase::Blended;
    assets.menuModels.push_back(std::move(lifted.value));
    engines_.push_back(engine);
  }
  return core::done();
}

core::Status MenuCarSet::addTurntable(assets::GameFiles& game, unsigned threads, assets::RenderAssets& assets) {
  if (!plan_.turntable) return core::done();
  // Playtest 4: the status report's paths and its engine's model (`0x27E7F8` step 3, `0x27E980` steps 0 and 3), after the list's engines.
  const assets::EntryNumbers& entries = game.release().entries;
  auto carPath = assets::readTurntablePath(game, entries.turntableCarPathFirst + plan_.turntable->model, true);
  if (!carPath.ok()) return core::failed(carPath.error);
  auto enginePath = assets::readTurntablePath(game, entries.turntableEnginePathFirst + plan_.turntable->engine, false);
  if (!enginePath.ok()) return core::failed(enginePath.error);
  auto engine = assets::readMenuModel(game, entries.turntableEngineFirst + 2 * plan_.turntable->engine, threads);
  if (!engine.ok()) return core::failed(engine.error + " (the turntable's engine " + std::to_string(plan_.turntable->engine) + ")");
  turntable_ = MenuTurntableScene{std::move(carPath.value), std::move(enginePath.value), static_cast<std::uint32_t>(assets.menuModels.size())};
  // The status report's GS stream `pt4-w7-cap` field 1725 (an engine frame): ALPHA 0x8000000044 and TEST 0x5140D to both contexts, then the engine's base runs (prim 0x27C, context 2, blended), then the
  // environment pass (TEST 0x51001, ALPHA 0x68) and the 747 run (docs/behaviour/menus/status_report.md, "The turntable sweep"). The garage's demo runs the same driver `0x27F8F8` and engine draw `0x22A0D0`
  // (which writes no ALPHA or TEST of its own); no capture of the garage (docs/status/k8/u5.md 13).
  engine.value.base = assets::MenuModelBase::Blended;
  assets.menuModels.push_back(std::move(engine.value));
  // O3: the sweep's picture (entry 747), which the turntable's last run reads; only a set that draws the turntable has it (and the scene its sweep parts).
  return assets::addRenderTurntableSweep(game, assets);
}

core::Status MenuCarSet::addAwards(assets::GameFiles& game, unsigned threads, assets::RenderAssets& assets) {
  firstAward_ = static_cast<std::uint32_t>(assets.menuModels.size());   // playtest 4: the awards (the standings' trophy, the garage's trophies and medals), after the engines in the scene's slots
  for (const std::uint32_t award : plan_.awards) {
    auto lifted = assets::readMenuModel(game, game.release().entries.menuAwardFirst + 2 * award, threads);
    if (!lifted.ok()) return core::failed(lifted.error + " (award " + std::to_string(award) + ")");
    // The 99 Trial's GS stream `rs-trialcap-a` field 5701: ALPHA 0x44 and TEST 0x5140D before the trophy's base run (results-scenes.md 6.1). The garage's trophy and medal views add their awards here too:
    // no capture of the garage; the same `0x266E00` draws them, and neither it nor the garage's driver `0x27C6F0` writes ALPHA or TEST (docs/status/k8/u5.md 13).
    lifted.value.base = assets::MenuModelBase::Blended;
    assets.menuModels.push_back(std::move(lifted.value));
    awards_.push_back(award);
  }
  return core::done();
}

core::Outcome<std::unique_ptr<MenuCarSet>> MenuCarSet::make(assets::GameFiles& game, const assets::ExecutableImage& image, const std::vector<std::uint32_t>& colours, const MenuCarPlan& plan, const render::Settings& settings,
                                                             unsigned threads, const TextureCompressionLoad& compression) {
  using Result = core::Outcome<std::unique_ptr<MenuCarSet>>;
  std::unique_ptr<MenuCarSet> set(new MenuCarSet());
  set->plan_ = plan;
  auto floor = readMenuFloorArt(game, image, colours);
  if (!floor.ok()) return Result::failure(floor.error);
  set->floor_ = std::move(floor.value);
  assets::RenderAssets assets;
  assets.menuPlatform = set->floor_.platform;
  assets.menuFloorTile = set->floor_.tileMesh;   // the floor's static meshes: the scene holds them and a frame draws them at the tick's tiles and platforms (K10 car selection)
  assets.menuPlatformGrid = set->floor_.platformGrid;
  assets.smoke.mask = assets.smoke.layerOne = assets.smoke.layerTwo = onePixel();   // the scene always carries the smoke's pictures; nothing of the menus draws them
  // The menus' cars and engines reflect the menus' own maps (`ReflectionMode::Menu`, docs/formats/MENU_REFLECTION.md), never a course's: the race's four pictures are one pixel each.
  assets.reflection.sky = onePixel();
  assets.reflection.strips.fill(onePixel());
  if (const core::Status maps = assets::addRenderMenuReflection(game, assets); !maps.ok()) return Result::failure("the menus' reflection maps: " + maps.error);
  // The scene's slots: the list's cars, then the car select's engines, the turntable's engine and the awards, in that order (each step stops the set at its first failure).
  if (const core::Status cars = set->addCars(game, image, threads, assets); !cars.ok()) return Result::failure(cars.error);
  if (const core::Status engines = set->addEngines(game, threads, assets); !engines.ok()) return Result::failure(engines.error);
  if (const core::Status turntable = set->addTurntable(game, threads, assets); !turntable.ok()) return Result::failure(turntable.error);
  if (const core::Status awards = set->addAwards(game, threads, assets); !awards.ok()) return Result::failure(awards.error);
  auto frames = FrameBuilder::make(assets, assets::HudArt{}, settings, render::MipRule::Lifted, true);
  if (!frames.ok()) return Result::failure(frames.error);
  set->frames_ = std::move(frames.value);
  set->frames_->prepareTextureFiltering();   // the player's choice (`settings.textureFiltering`): the cars and models read through the anisotropic sampler over full mip chains, the floor and the platform as the game has them; before the scene is staged or uploaded
  set->frames_->compressTextures(compression);   // last: after the mip levels filtering adds (`settings.textureCompression`; the cars' textures a race finds in the store too)
  return Result::success(std::move(set));
}

}  // namespace kamata::host
