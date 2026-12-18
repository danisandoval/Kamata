#include "host/menu_scene_facts.h"

#include <algorithm>
#include <cstring>

#include "core/rotation.h"
#include "view/menu_scene_kinds.h"

namespace kamata::host {

namespace {

namespace set = view::car_set_word;
namespace list = view::car_list_word;
namespace cam = view::car_camera_word;
namespace choice = view::car_choice_word;
namespace page = view::car_engine_page_word;

constexpr float kFactoryCarY = -10.0f, kFactoryCarZ = -2000.0f;   // 0xC1200000 and 0xC4FA0000: the factory's car object's +4 and +8 (`0x28D288`)
constexpr float kEnginePageZ = -1800.0f;   // 0xC4E10000: the car object's z on the engine page and the platform's

// `0x266F40` mode 2 and 3 build the engine's pose from immediates: the turn about y (0xBFC90FA6) and the height (0xC1880000, minus 17).
constexpr float kEngineYaw = -1.5707900524139404f, kEngineY = -17.0f;

float real(std::uint32_t word) {
  float v;
  std::memcpy(&v, &word, sizeof v);
  return v;
}

// K8 G2: a garage model request of the engine view.
bool isGarageEngine(const view::MenuSceneRequest& request) {
  return request.kind == view::kindOf(view::MenuSceneKind::GarageModel) && request.words[view::garage_model_word::kView] == view::garage_model_word::kEngineView;
}

// Playtest 4: a garage model request of the trophy or the medal view.
bool isGarageAward(const view::MenuSceneRequest& request) {
  namespace model = view::garage_model_word;
  return request.kind == view::kindOf(view::MenuSceneKind::GarageModel) && (request.words[model::kView] == model::kTrophyView || request.words[model::kView] == model::kMedalView);
}

// `0x266E00`'s matrix: the identity turned about y by `yaw` (`0x2CA7C0` over the angles (0, yaw, 0)), its rows scaled by `scale` (`0x2227A0`: the scale applies to the model, not to the translation), at `place`.
core::Mat4 modelMatrixOf(float yaw, float scale, const core::Vec4& place) {
  core::Mat4 world = core::turnedAboutY(yaw);
  for (std::size_t row = 0; row < 3; ++row) world.row[row] = core::scale(world.row[row], scale);
  world.row[3] = place;
  return world;
}

constexpr float kRideScale = 16.0f;                // the car's scale of its ride vector (`sim::kRideScale`): the list car's y is its height times it
constexpr std::uint8_t kLampOne = 0x80;             // the alpha lane of a lamp's colour: one
constexpr std::size_t kFirstLampType = 10, kGlowType = 15;   // the table's blocks are the types 10 to 16; 15 is the glow's

// The camera of the list: the pose is the game's turn by the pitch about x and then the yaw about y (`0x2CA680`, `0x2CA720`), the eye the request's, in the cars' units.
view::CameraFacts cameraOf(const view::MenuSceneRequest& request, const MenuSceneLook& look, std::uint32_t cut) {
  return menuCamera(real(request.words[cam::kYaw]), real(request.words[cam::kPitch]), {real(request.words[cam::kX]), real(request.words[cam::kY]), real(request.words[cam::kZ]), 1.0f}, look, cut);
}

// D2009: the VS car page's camera, the row of the executable `0x220E10` reads (`0x220C88`): the angles about x, y and z at +0, +4 and +8 and the eye at +0x10 (the camera block's layout, as `cameraOf`'s words).
view::CameraFacts vsCameraOf(const assets::VsCameraRow& row, const MenuSceneLook& look, std::uint32_t cut) {
  return menuCamera(row.yaw, row.pitch, {row.eye[0], row.eye[1], row.eye[2], 1.0f}, look, cut);
}

}  // namespace

view::CameraFacts menuCamera(float yaw, float pitch, const core::Vec4& eye, const MenuSceneLook& look, std::uint32_t cut) {
  view::CameraFacts out;
  // The view matrix `0x220C88` builds from the block at 0x1DE0E10 turns the identity about y by minus the yaw and then about x by minus the pitch (and about z by minus the roll, 0 here); the camera's pose, its inverse, turns about x by the
  // pitch first and then about y by the yaw (the order the screen builds its own eye offset in, `0x266F40`): the first slice had the two turns the other way round, which tilts a camera that looks along x instead of raising it.
  const core::Mat4 turn = core::rotateRows(core::rotationY(yaw), core::turnedAboutX(pitch));
  out.pose = turn;
  out.pose.row[3] = {eye.x, eye.y, eye.z, 1.0f};
  out.verticalFieldOfView = look.verticalFieldOfView;
  out.horizontalFieldOfView = look.horizontalFieldOfView;
  out.nearDistance = look.nearDistance;
  out.farDistance = look.farDistance;
  out.cut = cut;
  return out;
}

namespace {

// The matrix the car pass puts in the draw record (`sim::bodyMatrix` for angles (0, yaw, 0) and a unit scale; the test compares the two; `host` may not include both the simulation and the view here): the centre offset negated
// and times the ride scale as a translation, turned about y by minus the yaw, moved by the position.
core::Mat4 bodyMatrixOf(float yaw, const core::Vec4& position, const core::Vec4& centreOffset) {
  const core::Vec4 offset = core::scale({-centreOffset.x, -centreOffset.y, -centreOffset.z, 1.0f}, kRideScale);
  core::Mat4 m = core::translated(core::identity(), offset);
  m = core::rotateRows(core::rotationY(-yaw), m);
  return core::translated(m, position);
}

// A list car: the body's matrix of a car at (0, y, z) turned about y by the request's angle (the game's car object holds the position at +0 and the three angles at +0x20), lit by the list's lights.
// `x`: the garage's cars stand along x (K8 G1: the car object's +0 is the place times 150); the car select's at 0.
view::CarFacts carOf(float yaw, float base, float z, const MenuCarShape& shape, const MenuSceneLook& look, std::uint32_t cut, float x = 0.0f) {
  return menuCarAt(yaw, {x, -(shape.lift + base) * kRideScale, z, 1.0f}, shape, look.carLight, cut);
}

}  // namespace

view::CarFacts menuCarAt(float yaw, const core::Vec4& position, const MenuCarShape& shape, const view::LightFacts& light, std::uint32_t cut) {
  view::CarFacts car;
  car.model = shape.model;
  car.visible = true;
  car.wheelFacingTest = false;   // the menus draw through `0x201540` with a force of 0 (side flag 0: every wheel the whole wheel part); the list's other cars set it (below)
  car.cut = cut;
  car.pose = bodyMatrixOf(yaw, position, shape.centreOffset);
  for (std::size_t wheel = 0; wheel < 4; ++wheel) car.wheels[wheel].anchor = shape.wheelAnchors[wheel];
  car.light = light;
  // The lamp table as the cinematic's cars have it (docs/behaviour/cinematic.md 3.8: the boot values, `0x228CF0` is not called): the types 10 to 14 and 16 black at alpha one, the glow's white at alpha 0.
  for (view::TableColour& colour : car.tableColours) colour = {0, 0, 0, kLampOne};
  car.tableColours[kGlowType - kFirstLampType] = {0xFF, 0xFF, 0xFF, 0};
  // The environment pass reads the menus' cars' map (the file `0x22C430` registers, `0x266F40` plays before the pass with `0x222C48`: docs/formats/MENU_REFLECTION.md), modulated by the lit colour (TFX 0) and added (ALPHA 0x8000000068).
  car.reflection.mode = view::ReflectionMode::Menu;
  return car;
}

namespace {

// The team's look of the tick's `CarPaint` (the record's number, style and wheel type, a VS player's own), the default when the tick has no paint.
MenuCarStyle styleOf(const view::MenuCallFrame& frame) {
  namespace word = view::car_paint_word;
  MenuCarStyle style;
  for (const view::MenuSceneRequest& paint : frame.scenes) {
    if (paint.kind != view::kindOf(view::MenuSceneKind::CarPaint)) continue;
    style = {static_cast<std::int32_t>(paint.words[word::kBodyVariant]), static_cast<std::int32_t>(paint.words[word::kPartSet]), static_cast<std::int32_t>(paint.words[word::kNumber])};
  }
  return style;
}

// The team's paint of the tick's `CarPaint` (each colour red | green << 8 | blue << 16), all zero without one.
std::array<std::array<std::uint8_t, 3>, 4> paintOf(const view::MenuCallFrame& frame) {
  std::array<std::array<std::uint8_t, 3>, 4> colours{};
  for (const view::MenuSceneRequest& paint : frame.scenes) {
    if (paint.kind != view::kindOf(view::MenuSceneKind::CarPaint)) continue;
    for (std::size_t c = 0; c < 4; ++c) colours[c] = {static_cast<std::uint8_t>(paint.words[c]), static_cast<std::uint8_t>(paint.words[c] >> 8), static_cast<std::uint8_t>(paint.words[c] >> 16)};
  }
  return colours;
}

}  // namespace

std::optional<MenuCarPlan> menuTurntablePlan(const view::MenuCallFrame& frame) {
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind != view::kindOf(view::MenuSceneKind::TurntableSet)) continue;
    namespace set = view::turntable_set_word;
    MenuCarPlan plan;
    plan.rows = {request.words[set::kCarRow]};
    plan.colours = paintOf(frame);
    plan.turntable = MenuTurntablePlan{request.words[set::kModel], request.words[set::kEngine], request.words[set::kGarageDemo] != 0};
    plan.style = styleOf(frame);
    return plan;
  }
  return std::nullopt;
}

namespace {

// D2009: the VS car page's set (`VsCarSet`): its one car by row, the tick's paint and look (the page paints only a car with colours, a class car: its load's column and row are the style and the wheel type;
// a car with none has no `CarPaint`, so the default look; the game forces column and row to 0 for a model above 11, `0x274240`, which `MenuCarSet` does for every car).
std::optional<MenuCarPlan> vsCarPlan(const view::MenuCallFrame& frame) {
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind != view::kindOf(view::MenuSceneKind::VsCarSet)) continue;
    MenuCarPlan plan;
    plan.rows = {request.words[view::vs_car_set_word::kRow]};
    plan.style = styleOf(frame);
    plan.colours = paintOf(frame);
    plan.singleCar = true;   // the old paint's set stands in while a new one is built, as on the factory's page
    return plan;
  }
  return std::nullopt;
}

}  // namespace

std::optional<MenuCarPlan> menuCarPlan(const view::MenuCallFrame& frame) {
  if (std::optional<MenuCarPlan> vs = vsCarPlan(frame)) return vs;
  for (const view::MenuSceneRequest& request : frame.scenes) {   // K8 U5: the factory's car page names one car (D1946)
    if (request.kind != view::kindOf(view::MenuSceneKind::FactoryCarSet)) continue;
    namespace factory = view::factory_car_set_word;
    MenuCarPlan plan;
    plan.rows = {request.words[factory::kRow]};
    plan.style = styleOf(frame);
    plan.colours = paintOf(frame);
    plan.singleCar = true;
    return plan;
  }
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind != view::kindOf(view::MenuSceneKind::CarListSet)) continue;
    MenuCarPlan plan;
    plan.courseGroup = request.words[set::kCourseGroup];
    const std::size_t count = request.words[set::kCount] < set::kMost ? request.words[set::kCount] : set::kMost;
    for (std::size_t i = 0; i < count; ++i) plan.rows.push_back(request.words[set::kFirstRow + i]);
    plan.colours = paintOf(frame);
    plan.style = styleOf(frame);   // D1464: the list's six cars carry the team's number, style and wheel type (`0x2694D0`'s load of each)
    for (const view::MenuSceneRequest& engines : frame.scenes) {
      namespace engine_set = view::car_engine_set_word;
      if (engines.kind != view::kindOf(view::MenuSceneKind::CarEngineSet)) continue;
      const std::size_t n = engines.words[engine_set::kCount] < engine_set::kMost ? engines.words[engine_set::kCount] : engine_set::kMost;
      for (std::size_t i = 0; i < n; ++i) plan.engines.push_back(engines.words[engine_set::kFirst + i]);
    }
    std::sort(plan.engines.begin(), plan.engines.end());
    plan.engines.erase(std::unique(plan.engines.begin(), plan.engines.end()), plan.engines.end());
    return plan;
  }
  return std::nullopt;
}

bool menuSameCars(const MenuCarPlan& a, const MenuCarPlan& b) {
  return a.rows == b.rows && a.courseGroup == b.courseGroup && a.colours == b.colours && a.turntable == b.turntable && a.style == b.style && a.singleCar == b.singleCar;
}

bool menuSameFactoryCar(const MenuCarPlan& a, const MenuCarPlan& b) { return a.singleCar && b.singleCar && a.rows == b.rows; }

bool menuPlanCovers(const MenuCarPlan& have, const MenuCarPlan& want) {
  return menuSameCars(have, want) && std::includes(have.engines.begin(), have.engines.end(), want.engines.begin(), want.engines.end()) &&
         std::includes(have.awards.begin(), have.awards.end(), want.awards.begin(), want.awards.end());
}

bool menuParksSet(const MenuCarPlan& incoming, const std::optional<MenuCarPlan>& inPlace) {
  return incoming.turntable && incoming.turntable->garageDemo && inPlace && !inPlace->turntable;
}

MenuParkedAction menuParkedAction(const MenuCarPlan& parked, const std::optional<MenuCarPlan>& inPlace, const MenuCarPlan& tick) {
  if (tick.turntable && tick.turntable->garageDemo) return MenuParkedAction::Keep;
  if (menuPlanCovers(parked, tick) && !(inPlace && menuPlanCovers(*inPlace, tick))) return MenuParkedAction::Unpark;
  return MenuParkedAction::Drop;
}

std::optional<MenuCarPlan> menuTickPlan(const view::MenuCallFrame& frame, MenuPlanMemory& memory) {
  using Kind = MenuPlanMemory::Kind;
  // A tick with no scene request draws no 3D picture: it names no plan (the last list is not built again behind a 2D screen, such as the status report's pages after the standings, which would hold up the
  // turntable's set behind six cars nobody shows).
  if (frame.scenes.empty()) return std::nullopt;
  const std::optional<MenuCarPlan> listNow = menuCarPlan(frame);
  if (listNow) {
    if (!memory.list || !menuSameCars(*memory.list, *listNow)) {   // another list: the engines and awards asked for the old one are not wanted again
      memory.engineHistory.clear();
      memory.awardHistory.clear();
    }
    memory.list = listNow;
  }
  const std::vector<std::uint32_t> awardsAsked = menuAwardIndices(frame);
  const std::optional<MenuCarPlan> turntableNow = listNow ? std::nullopt : menuTurntablePlan(frame);
  const Kind kind = turntableNow ? Kind::Turntable : (!listNow && !awardsAsked.empty()) ? Kind::Awards : memory.list ? Kind::List : Kind::None;
  if (kind != memory.kind) {   // the histories were another kind of plan's
    memory.engineHistory.clear();
    memory.awardHistory.clear();
    memory.kind = kind;
  }
  std::optional<MenuCarPlan> plan;
  if (kind == Kind::Turntable) {
    plan = *turntableNow;
  } else if (kind == Kind::Awards) {
    plan = MenuCarPlan{};   // the standings' trophy names no list: the last list's cars are another screen's
  } else if (kind == Kind::List) {
    plan = *memory.list;
    memory.engineHistory = menuModelHistory(std::move(memory.engineHistory), menuEngineIndices(frame), kMaxMenuModels);
    // The list's own engines (the screen's loads, playtest 2.4) stay in the plan whatever the history holds: a page that shows one of them finds it built with the cars, and the set is not built again.
    plan->engines = menuPlanEngines(memory.list->engines, memory.engineHistory);
  }
  if (plan) {   // the awards asked now and lately (the garage's views step through them), kept as the engines are
    memory.awardHistory = menuModelHistory(std::move(memory.awardHistory), awardsAsked, kMaxMenuModels);
    plan->awards = memory.awardHistory;
    std::sort(plan->awards.begin(), plan->awards.end());
  }
  return plan;
}

std::vector<std::uint32_t> menuEngineIndices(const view::MenuCallFrame& frame) {
  std::vector<std::uint32_t> out;
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind == view::kindOf(view::MenuSceneKind::CarChoiceCar)) out.push_back(request.words[choice::kEngine]);
    if (isGarageEngine(request)) out.push_back(request.words[view::garage_model_word::kNumber]);
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

std::vector<std::uint32_t> menuModelHistory(std::vector<std::uint32_t> history, std::span<const std::uint32_t> asked, std::size_t cap) {
  const auto isAsked = [&](std::uint32_t engine) { return std::find(asked.begin(), asked.end(), engine) != asked.end(); };
  history.erase(std::remove_if(history.begin(), history.end(), isAsked), history.end());
  history.insert(history.end(), asked.begin(), asked.end());
  for (auto it = history.begin(); history.size() > cap && it != history.end();) {
    if (isAsked(*it)) ++it;
    else it = history.erase(it);
  }
  return history;
}

std::vector<std::uint32_t> menuPlanEngines(std::span<const std::uint32_t> list, std::span<const std::uint32_t> history) {
  std::vector<std::uint32_t> out(list.begin(), list.end());
  out.insert(out.end(), history.begin(), history.end());
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

void menuEngineFrames(const view::MenuCallFrame& frame, const MenuSceneLook& look, std::span<const std::uint32_t> held, render::MenuFloorFrame& out) {
  out.models.clear();
  std::size_t asked = 0;
  for (const view::MenuSceneRequest& request : frame.scenes) asked += request.kind == view::kindOf(view::MenuSceneKind::CarChoiceCar) ? 1 : 0;
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind != view::kindOf(view::MenuSceneKind::CarChoiceCar)) continue;
    const auto at = std::find(held.begin(), held.end(), request.words[choice::kEngine]);
    if (at == held.end()) continue;
    // `0x266E00`: the identity turned by (0, -1.57079, 0) (`0x2CA7C0`, the tile's pose rule) with the translation (0, -17, z) set in the matrix, then `0x2227A0` multiplies a diagonal scale matrix in front of it (`0x2CA250`: the
    // scale first, then the pose), so the rows' xyz are scaled and the translation is not.
    const float scale = asked == 2 && request.words[choice::kClass] > 0xB ? look.engineScaleTwo : look.engineScaleOne;
    core::Mat4 world = core::turnedAboutY(kEngineYaw);
    for (std::size_t row = 0; row < 3; ++row) world.row[row] = core::scale(world.row[row], scale);
    world.row[3] = {0.0f, kEngineY, real(request.words[choice::kZ]), 1.0f};
    out.models.push_back({static_cast<std::uint32_t>(at - held.begin()), world, look.engineLight});
  }
  // K8 G2: the garage's engine view (`0x27C6F0` case 0x10, `0x266E00(0x333744's scale, place, angles, index)`): the identity turned about y by the view's spin, scaled, at the request's place; lit by `0x266810`'s set.
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (!isGarageEngine(request)) continue;
    namespace model = view::garage_model_word;
    const auto at = std::find(held.begin(), held.end(), request.words[model::kNumber]);
    if (at == held.end()) continue;
    core::Mat4 world = core::turnedAboutY(real(request.words[model::kYaw]));
    for (std::size_t row = 0; row < 3; ++row) world.row[row] = core::scale(world.row[row], look.garageEngineScale);
    world.row[3] = {real(request.words[model::kX]), real(request.words[model::kY]), real(request.words[model::kZ]), 1.0f};
    out.models.push_back({static_cast<std::uint32_t>(at - held.begin()), world, look.engineLight});
  }
}

std::vector<std::uint32_t> menuAwardIndices(const view::MenuCallFrame& frame) {
  std::vector<std::uint32_t> out;
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind == view::kindOf(view::MenuSceneKind::ResultsTrophy)) out.push_back(request.words[view::results_trophy_word::kModel]);
    if (isGarageAward(request)) out.push_back(request.words[view::garage_model_word::kNumber]);
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

void menuAwardFrames(const view::MenuCallFrame& frame, const MenuSceneLook& look, std::span<const std::uint32_t> held, std::uint32_t firstSlot, render::MenuFloorFrame& out) {
  const auto slotOf = [&](std::uint32_t number) -> std::optional<std::uint32_t> {
    const auto at = std::find(held.begin(), held.end(), number);
    if (at == held.end()) return std::nullopt;
    return firstSlot + static_cast<std::uint32_t>(at - held.begin());
  };
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind == view::kindOf(view::MenuSceneKind::ResultsTrophy)) {   // the standings' points page (`0x26B030`'s `0x266E00(scale, place, angles, 0)`)
      namespace trophy = view::results_trophy_word;
      const auto slot = slotOf(request.words[trophy::kModel]);
      if (!slot) continue;
      const core::Vec4 place{real(request.words[trophy::kX]), real(request.words[trophy::kY]), real(request.words[trophy::kZ]), 1.0f};
      out.models.push_back({*slot, modelMatrixOf(real(request.words[trophy::kYaw]), real(request.words[trophy::kScale]), place), look.awardLight, render::MenuModelMap::Award});
    } else if (isGarageAward(request)) {   // the garage's trophy and medal views (`0x27C6F0` cases 0x12 and 0x13)
      namespace model = view::garage_model_word;
      const auto slot = slotOf(request.words[model::kNumber]);
      if (!slot) continue;
      const float scale = request.words[model::kView] == model::kTrophyView ? look.garageTrophyScale : look.garageMedalScale;
      const core::Vec4 place{real(request.words[model::kX]), real(request.words[model::kY]), real(request.words[model::kZ]), 1.0f};
      out.models.push_back({*slot, modelMatrixOf(real(request.words[model::kYaw]), scale, place), look.awardLight, render::MenuModelMap::Award});
    }
  }
}

std::optional<std::size_t> menuEnginePageSlot(const view::MenuCallFrame& frame, std::span<const MenuCarShape> shapes) {
  const view::MenuSceneRequest* page = nullptr;
  const view::MenuSceneRequest* platform = nullptr;
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind == view::kindOf(view::MenuSceneKind::CarEngineCar)) page = &request;
    if (request.kind == view::kindOf(view::MenuSceneKind::CarPlatform) && platform == nullptr) platform = &request;
  }
  if (page == nullptr || platform == nullptr) return std::nullopt;
  // The page's place is the car object's row (`0x268BD8`'s first argument), which the page also gives its platform's request as word 0; the car must be the model the page names.
  const std::size_t slot = platform->words[view::car_platform_word::kPlace];
  if (slot >= shapes.size() || slot >= view::kMaxCars || shapes[slot].model != page->words[page::kModel]) return std::nullopt;
  return slot;
}

std::optional<std::uint32_t> menuMissingVsCamera(const view::MenuCallFrame& frame, const MenuSceneLook& look) {
  std::optional<std::uint32_t> missing;
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind == view::kindOf(view::MenuSceneKind::CarCamera)) return std::nullopt;
    if (request.kind == view::kindOf(view::MenuSceneKind::VsCar) && assets::vsCameraRowOfCar(look.vsCameras, request.words[view::vs_car_word::kRow]) == nullptr) missing = request.words[view::vs_car_word::kRow];
  }
  return missing;
}

bool menuViewFacts(const view::MenuCallFrame& frame, const MenuSceneLook& look, std::span<const MenuCarShape> shapes, std::uint32_t cut, view::ViewFacts& facts) {
  const view::MenuSceneRequest* camera = nullptr;
  const view::MenuSceneRequest* vsCar = nullptr;
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind == view::kindOf(view::MenuSceneKind::CarCamera)) camera = &request;
    if (request.kind == view::kindOf(view::MenuSceneKind::VsCar)) vsCar = &request;
  }
  const assets::VsCameraRow* vsRow = vsCar != nullptr ? assets::vsCameraRowOfCar(look.vsCameras, vsCar->words[view::vs_car_word::kRow]) : nullptr;
  if (camera == nullptr && vsRow == nullptr) return false;
  facts = {};
  facts.camera = camera != nullptr ? cameraOf(*camera, look, cut) : vsCameraOf(*vsRow, look, cut);
  facts.sceneCut = cut;
  facts.carCount = static_cast<std::uint8_t>(shapes.size() < view::kMaxCars ? shapes.size() : view::kMaxCars);
  for (std::size_t slot = 0; slot < facts.carCount; ++slot) {
    facts.cars[slot].model = shapes[slot].model;   // an undrawn slot keeps its model: the renderer checks it against the scene's car
    facts.cars[slot].visible = false;
  }
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind != view::kindOf(view::MenuSceneKind::CarListCar) || request.words[list::kReflection] != 0) continue;
    const std::size_t place = request.words[list::kPlace];
    if (place >= facts.carCount) continue;
    facts.cars[place] = carOf(real(request.words[list::kYaw]), real(request.words[list::kBase]), real(request.words[list::kZ]), shapes[place], look, cut);
    // `0x266F40` passes force 0 for the selected car (`0x268464`) and -1 for the others (`0x268478`): the others are drawn by `0x226EB0`, which passes side flag 1 (the facing test).
    facts.cars[place].wheelFacingTest = static_cast<std::int32_t>(request.words[list::kSelected]) < 0;
  }
  // The garage's car view (K8 G1, `0x27C6F0` case 0x11): the class's cars by slot, each at its own x (the reflection is the floor's: `menuFloorFrame`).
  for (const view::MenuSceneRequest& request : frame.scenes) {
    namespace garage = view::garage_car_word;
    if (request.kind != view::kindOf(view::MenuSceneKind::GarageCar) || request.words[garage::kReflection] != 0) continue;
    const std::size_t slot = request.words[garage::kSlot];
    if (slot >= facts.carCount) continue;
    facts.cars[slot] = carOf(real(request.words[garage::kYaw]), real(request.words[garage::kBase]), real(request.words[garage::kZ]), shapes[slot], look, cut, real(request.words[garage::kX]));
  }
  // K8 U5: the factory's car page (`0x28D288`): the set's one car, its object at (0, -10, -2000) turned about y by the page's spin (D1946).
  for (const view::MenuSceneRequest& request : frame.scenes) {
    if (request.kind != view::kindOf(view::MenuSceneKind::FactoryCar) || facts.carCount == 0) continue;
    facts.cars[0] = menuCarAt(real(request.words[view::factory_car_word::kYaw]), {0.0f, kFactoryCarY, kFactoryCarZ, 1.0f}, shapes[0], look.sceneLight, cut);
    break;
  }
  // D2009: the VS car page (`0x26A8F8`): the set's one car at the origin turned about y by the page's angle, lit by the list's set (the page calls `0x266650`).
  if (vsCar != nullptr && facts.carCount > 0) facts.cars[0] = menuCarAt(real(vsCar->words[view::vs_car_word::kYaw]), {0.0f, 0.0f, 0.0f, 1.0f}, shapes[0], look.carLight, cut);
  // The engine page (`0x268BD8`): one car, the list's car at the page's place, on the platform at z = -1800 (the immediate 0xC4E10000 the page stores in the car object's +8), its height and angle the page's two floats.
  if (const std::optional<std::size_t> slot = menuEnginePageSlot(frame, shapes)) {
    for (const view::MenuSceneRequest& request : frame.scenes) {
      if (request.kind != view::kindOf(view::MenuSceneKind::CarEngineCar)) continue;
      facts.cars[*slot] = carOf(real(request.words[page::kYaw]), real(request.words[page::kBase]), kEnginePageZ, shapes[*slot], look, cut);
      break;
    }
  }
  return true;
}

}  // namespace kamata::host
