#pragma once
// The menus' 3D scenes as the renderer's facts (K8 R1, docs/status/k8/r1.md 1.2): a pure function from the tick's scene requests (`view::MenuCallFrame::scenes`, plan decision 10) to the `view::ViewFacts` that the
// race's and the cinematic's pictures are built from: a camera, the cars of the list posed and lit, the scene's fill as the background. No GPU, no disc: what the game's executable and the car models give (the
// light set of the list, the cars' wheel mounts and centre offsets) comes in as plain values (`MenuSceneLook`, `MenuCarShape`). The loader that makes the car assets for the plan is `MenuCarSet`.
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "assets/vs_camera_rows.h"
#include "core/vec4.h"
#include "render/frontend/menu_floor_frame.h"
#include "view/menu_calls.h"
#include "view/view_facts.h"

namespace kamata::host {

// Playtest 4: the status report's turntable (`TurntableSet`): the car's model (its path is `turntableCarPathFirst + model`) and its engine (the two-entry model `turntableEngineFirst + 2 engine`, the path
// `turntableEnginePathFirst + engine`). K8 U5: `garageDemo`, the garage's demo runs it (`turntable_set_word::kGarageDemo`): the demo returns to the view it left, whose set is kept meanwhile (`menuParkedAction`).
struct MenuTurntablePlan {
  std::uint32_t model = 0, engine = 0;
  bool garageDemo = false;
  friend bool operator==(const MenuTurntablePlan&, const MenuTurntablePlan&) = default;
};

// The team's look every car of a menu scene takes, as the game's loads take it (the list's six by `0x2694D0`, a page's one by `0x274240`: `0x22C730(model, bodyVariant, partSet)`, then `0x22BC28` the
// number): the paint's pattern, the wheel type and the number (issue #29, D1464), from the tick's `CarPaint`.
struct MenuCarStyle {
  std::int32_t bodyVariant = 0, partSet = 0, number = 0;
  friend bool operator==(const MenuCarStyle&, const MenuCarStyle&) = default;
};

// The cars a list asks for, by place in the list: the rows of the game's car table (`0x304A48`, 12 bytes a car) and the course group whose pack's colour table paints them.
struct MenuCarPlan {
  std::vector<std::uint32_t> rows;
  std::uint32_t courseGroup = 0;
  std::array<std::array<std::uint8_t, 3>, 4> colours{};   // the player's team colours the cars are painted with
  std::vector<std::uint32_t> engines;   // the engines the set also holds (K8 R1 part 4): their numbers, ascending, each once; a list's own plan has those of its `CarEngineSet` (the screen's loads, playtest 2.4)
  std::vector<std::uint32_t> awards;    // playtest 4: the awards (trophies and medals) the set also holds, by model number (R5.ALL `menuAwardFirst + 2 n`), ascending, each once
  std::optional<MenuTurntablePlan> turntable;   // playtest 4: the status report's car (`rows` holds its row) and engine, and their paths
  MenuCarStyle style;                           // K8 U5, issue #29, D1464: the cars' pattern, wheel type and number (the team's)
  bool singleCar = false;                       // K8 U5: a page of one car, the factory's (`FactoryCarSet`) or D2009's VS car page (`VsCarSet`): its car keeps drawing while a new paint of it is built (D1946)
  friend bool operator==(const MenuCarPlan&, const MenuCarPlan&) = default;
};

// What a slot's car is made of, from its model's measures (`sim::buildCarGeometry`): the wheels' places in the car's mesh frame and the centre offset the body's matrix shifts the mesh by.
struct MenuCarShape {
  std::uint8_t model = 0;
  std::array<core::Vec4, 4> wheelAnchors{};
  core::Vec4 centreOffset{};
  float lift = 0.0f;   // the car object's word 0x24E: the lift of its third wheel (`sim::WheelBody::lift`), which the list stands the car above the platform by (plus a constant)
};

// The game's constants of the menus' scene (read from the executable by `readMenuSceneLook`), and the choices of ours (the projection).
struct MenuSceneLook {
  view::LightFacts carLight;           // the list car's light set (`0x266650`)
  view::LightFacts reflectionLight;    // the set its reflection is lit with (`0x266730`), with the directions' y negated for the mirrored world matrices (`render::MenuMirroredCar`)
  view::LightFacts engineLight;        // the colour and gearbox pages' engine's light set (`0x266810`)
  float engineScaleTwo = 0.0f, engineScaleOne = 0.0f;   // the uniform scale of the engine's model matrix (`0x266F40` passes the word at gp - 0x706C when two engines show and the class is above 11, else gp - 0x7068)
  float garageEngineScale = 0.0f;      // K8 G2: the garage's engine view passes the word at 0x333744 to `0x266E00` (the trophies' 0x333748, the medals' 0x33374C)
  float garageTrophyScale = 0.0f, garageMedalScale = 0.0f;   // playtest 4: those two words
  view::LightFacts turntableLight;     // playtest 4: the turntable's set (`0x27E738`, the paint load's end: immediates and the words at 0x3337D0 to 0x3337E0), the car's and the engine's
  view::LightFacts sceneLight;         // K8 U5: the menus' scene set-up's set (`0x25A950`), which the factory's car page's car is lit by (the page sets no other)
  view::LightFacts awardLight;         // playtest 4: the awards' light set (`0x2668F0`: immediates and the words at 0x333540, 0x333544), which the standings' loads and the garage's award views set
  std::vector<assets::VsCameraRow> vsCameras;   // D2009: the VS car page's camera rows, read from the executable once (`readMenuSceneLook`)
  float lampCeiling = 0.0f;          // playtest 4 (O2): the ceiling of the turntable car's lamp record (the status table's first, index 0: `0x2288F8` and `0x2289F8` look it up)
  float verticalFieldOfView = 0.0f;    // radians
  float horizontalFieldOfView = 0.0f;  // at 4:3; the renderer widens it for a wider output
  float nearDistance = 0.0f, farDistance = 0.0f;
};

// Playtest 4: the plan of the tick's `TurntableSet` (the car's row, the team's paint of the tick's `CarPaint`, the model and the engine), none when the tick has none.
std::optional<MenuCarPlan> menuTurntablePlan(const view::MenuCallFrame& frame);

// The camera of the menus' scenes from the game's camera block words (`0x1DE0E10`: the pitch, the yaw and the eye; `0x220E10` builds the view from them): the pose turns about x by the pitch and then about y by the yaw.
view::CameraFacts menuCamera(float yaw, float pitch, const core::Vec4& eye, const MenuSceneLook& look, std::uint32_t cut);

// A car of the menus at the car object's place `position` (its +0, in the car's units) turned about y by `yaw` (its +0x20 angles' y), lit by `light`, reflecting the menus' cars' map.
view::CarFacts menuCarAt(float yaw, const core::Vec4& position, const MenuCarShape& shape, const view::LightFacts& light, std::uint32_t cut);

// Two plans name the same cars (the engines and awards aside: the rows, the course group, the paint, the turntable).
bool menuSameCars(const MenuCarPlan& a, const MenuCarPlan& b);
// K8 U5: two plans of the factory's car page for the same car (another paint or pattern): the old set may stand in for the new while it is built (D1946).
bool menuSameFactoryCar(const MenuCarPlan& a, const MenuCarPlan& b);
// `have` holds what `want` asks for: the same cars and every engine and award of `want`.
bool menuPlanCovers(const MenuCarPlan& have, const MenuCarPlan& want);

// K8 U5: the garage's demo returns to the view it left, and that return loads nothing in the game, so the view's set must be there at once. The painter keeps (parks) the set in place while the demo's turntable
// set is drawn when `menuParksSet(incoming, inPlace)`: the incoming plan is the garage demo's turntable and the set in place is a list's (no turntable).
bool menuParksSet(const MenuCarPlan& incoming, const std::optional<MenuCarPlan>& inPlace);
// What a tick's plan does to a parked set: Keep while the demo's turntable is named; Unpark (put it back in place) when it covers the plan and the set in place does not; Drop for any other plan (another
// list, the awards, a turntable that is not the demo's: the demo is over or the screen is left). A tick that names no plan changes nothing (the demo names none for a tick or two between its halves).
enum class MenuParkedAction : std::uint8_t { Keep, Unpark, Drop };
MenuParkedAction menuParkedAction(const MenuCarPlan& parked, const std::optional<MenuCarPlan>& inPlace, const MenuCarPlan& tick);

// What the plan of a tick carries from the ticks before it (`menuTickPlan`): the last list a screen named (the colour and gearbox pages carry on with its cars), the engines and the awards asked lately (oldest first),
// and the kind of the last plan: a change of kind (a list, a turntable, awards alone) drops the histories, which were the other kind's.
struct MenuPlanMemory {
  enum class Kind : std::uint8_t { None, List, Turntable, Awards };
  std::optional<MenuCarPlan> list;
  std::vector<std::uint32_t> engineHistory, awardHistory;
  Kind kind = Kind::None;
};

// The plan a tick's picture asks the set for (playtest 4 gathers what K8 R1 to G2 did in the painter): a `TurntableSet` without a list names the turntable's plan; awards without a list (the standings) a plan of
// awards alone; else the last list's cars with the engines of its `CarEngineSet` and those asked now and lately (`menuModelHistory`, `kMaxMenuModels`). Awards asked now and lately join any plan. None before any
// screen names a set, and none for a tick with no scene request (`memory` untouched).
std::optional<MenuCarPlan> menuTickPlan(const view::MenuCallFrame& frame, MenuPlanMemory& memory);

// The plan of the tick's `CarListSet` request (with its `CarPaint` and the engines of its `CarEngineSet`, ascending, each once), none when the tick has none.
std::optional<MenuCarPlan> menuCarPlan(const view::MenuCallFrame& frame);

// The engines the tick's colour and gearbox pages draw (`CarChoiceCar`'s word 3), ascending, each once.
std::vector<std::uint32_t> menuEngineIndices(const view::MenuCallFrame& frame);

// How many engines a set keeps besides those a tick asks for (D1481, a soft limit): an engine is about 18 MB of pictures, and a player can step through all 18.
inline constexpr std::size_t kMaxMenuModels = 4;

// The engines a set is asked for, oldest asked first: `asked` (this tick's engines) are the newest, an engine already in `history` is moved up to there, and the oldest engines that are not asked are dropped while more than
// `cap` remain. The engines asked this tick are never dropped, so a page that shows more than `cap` still gets them all. `asked` lists each engine once.
std::vector<std::uint32_t> menuModelHistory(std::vector<std::uint32_t> history, std::span<const std::uint32_t> asked, std::size_t cap);

// The engines of a picture's plan (playtest 2.4): the list's own (`MenuCarPlan::engines` of its `CarEngineSet`, which the history's cap never drops) and the history's, ascending, each once.
std::vector<std::uint32_t> menuPlanEngines(std::span<const std::uint32_t> list, std::span<const std::uint32_t> history);

// Fills `out.models` (cleared first) from the tick's `CarChoiceCar` requests: the engine's model matrix of `0x266E00` (the identity turned about y by -1.57079, scaled uniformly by `look`'s scale, moved to (0, -17, z)),
// lit by `look.engineLight`. `held` are the engine numbers the set holds, in slot order; a request for an engine it lacks draws nothing.
void menuEngineFrames(const view::MenuCallFrame& frame, const MenuSceneLook& look, std::span<const std::uint32_t> held, render::MenuFloorFrame& out);

// Playtest 4: the awards the tick draws (the standings' `ResultsTrophy` and the garage's `GarageModel` of the trophy and medal views), by model number, ascending, each once.
std::vector<std::uint32_t> menuAwardIndices(const view::MenuCallFrame& frame);

// Playtest 4: appends to `out.models` the tick's awards (`0x266E00` as for the garage's engines: the identity turned about y by the request's angle, scaled uniformly by the request's scale (the standings') or the view's
// (the garage's trophies 0x333748, medals 0x33374C), at the request's place), lit by `look.awardLight`, their environment pass reading the awards' map. `held` are the award numbers the set holds, in slot order,
// after `firstSlot` slots of the scene's (the set's engines come first); a request for an award it lacks draws nothing.
void menuAwardFrames(const view::MenuCallFrame& frame, const MenuSceneLook& look, std::span<const std::uint32_t> held, std::uint32_t firstSlot, render::MenuFloorFrame& out);

// The slot of the car the engine page (`0x268BD8`, request `CarEngineCar`) draws: the page's place, which is word 0 of the page's own platform request, in the set's `shapes` when that slot's model is the one the page names.
// None when the tick has no engine page, no platform request, or the slot is not that car.
std::optional<std::size_t> menuEnginePageSlot(const view::MenuCallFrame& frame, std::span<const MenuCarShape> shapes);

// Fills `facts` (a view of one picture) from the tick's requests: the camera of `CarCamera`, the list cars (`CarListCar`) and the engine page's car (`menuEnginePageSlot`). `shapes[place]` is the shape of the plan's car at that place.
// Returns false, touching nothing, when the tick has no camera request (nothing is drawn in 3D). `cut` is the picture's generation (a new entry of the screen).
// D2009: the VS car page (`VsCar`) takes the camera row of its car's row (`MenuSceneLook::vsCameras`, `assets::vsCameraRowOfCar`); a tick with both a `CarCamera` and a `VsCar` takes the `CarCamera` (no page makes
// both), and a `VsCar` with no camera row (an empty table) draws nothing (false: `menuMissingVsCamera` says which car).
bool menuViewFacts(const view::MenuCallFrame& frame, const MenuSceneLook& look, std::span<const MenuCarShape> shapes, std::uint32_t cut, view::ViewFacts& facts);

// The car row of the tick's `VsCar` request when the table has no camera row for it and the tick has no `CarCamera` (what makes `menuViewFacts` false for the VS page), for the caller's note.
std::optional<std::uint32_t> menuMissingVsCamera(const view::MenuCallFrame& frame, const MenuSceneLook& look);

}  // namespace kamata::host
