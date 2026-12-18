#pragma once
// Contract K6 of K8 (docs/K8_PLAN.md 3.2; docs/status/k8/r1.md 1.1): the one registry of the menus' scene kinds. A screen writes a `MenuSceneRequest` (view/menu_calls.h) with one of these kinds and the
// words listed beside it (a float word is the float's bit pattern); the host (`host::MenuSceneFacts`) reads them back by the same names. The numbers are never on disc; a kind is only ever added, in the block
// of its screen. Before R1 the screens chose their numbers alone and collided (0x30 was the turntable and the course card's letters, 0x40 the car select's camera, the save slots and the class page's letters).
#include <cstddef>
#include <cstdint>

namespace kamata::view {

enum class MenuSceneKind : std::uint16_t {
  // 0x01xx: the main menu and the intro (new entry).
  IntroLayers = 0x0100,       // the opening of New Entry (screen 0x11, `0x23F748`): the five layer writers `0x24B150` to `0x24AC20` and the caption's packets, drawn as inline packets (K8 R5, formats/MENU_INTRO.md): [0] the frame, [1] the fade box's alpha (0 to 255), [2] the cursor's alpha (0 to 0x80, 0: none), [3] the y of the line the cursor sits on
  SilhouetteSetup = 0x0101,   // the main menu's silhouette set-up (`0x2360A0`, on the fade-in's first step): no words (the tick's `Silhouette` request carries the state it starts)
  Silhouette = 0x0102,        // the main menu's silhouette (`0x2364F0`, the figure viewer; formats/MENU_FIGURE_PACK.md): see `silhouette_word'
  IntroSlot = 0x0103,         // one picture of the opening's timeline (`0x23FC28`, a request for each live slot): [0] the picture's index, [1] the ratio (float), [2] x and [3] y (floats: the centre's offset from the screen's, in sixteenths of a layer pixel), [4] width and [5] height in texels, [6] and [7] the picture's texture word (low, high)

  // 0x02xx: the mode pictures (the carousel's and the race mode list's RLE picture).
  Picture = 0x0200,           // `0x274428(set, frame)`: [0] the picture's set, [1] its frame
  PictureSwizzle = 0x0201,    // `0x274528`: the picture's palette reordered

  // 0x03xx: the status report.
  Turntable = 0x0300,         // the team car's turntable: see `turntable_word` ([4] is the car's engine: the car table's second halfword)
  TurntableSet = 0x0301,      // playtest 4: what the turntable's loads read (`0x27E7F8`, `0x27E980`), once a tick from the loads to the end of the leaving half, with a `CarPaint`: see `turntable_set_word`

  // 0x04xx: the course card (the runner's state 3).
  CourseLetters = 0x0400,     // the card's 3D letters `0x2B6088(x, which)`: see `course_letters_word`
  CourseCamera = 0x0401,      // the card's camera: [0] camera index, [1] direction, [2] course, [3] time of day, [4] the eased near cut, [5] the eased fade (quarters)
  CourseLights = 0x0402,      // the card's lights: no words

  // 0x05xx: class and round.
  ClassLetters = 0x0500,      // 3D letters: [0] which, [1] x, [2] y, [3] z (floats)
  ClassMesh = 0x0501,         // a flat model (`0x24C0D0(table, index, mode)`, the ring and the dots; K8 R4, formats/MENU_MODELS.md): [0] mesh index, [1] mode, [2] x, [3] y, [4] scale (floats), [5] the colour word the kit's table held at the draw

  // 0x06xx: the save slots (load game).
  SaveSlots = 0x0600,         // [0] selected slot, [1] bit set of used slots, [2] the turn's angle, [3] ticks

  // 0x07xx: the car select (docs/behaviour/menus/select_car.md).
  CarCamera = 0x0700,         // [0] yaw, [1] pitch, [2] x, [3] y, [4] z (floats), [5] the screen's counter
  CarFloorTile = 0x0701,      // [0] tile, [1] z (float), [2] the colour step, [3] 0
  CarPlatform = 0x0702,       // [0] the car's place in the list, [1] z (float), [2] size (float), [3] the selected place
  CarListCar = 0x0703,        // [0] place, [1] z (float), [2] 0 selected else -1, [3] 0 the car / 1 its reflection, [4] the height's base (float), [5] the angle about y (float), [6] the car's row of the car table (K8 R1, D1460)
  CarListSet = 0x0704,        // the list's cars, once a tick from the screen's car loads to the end of the list (K8 R1, D1460; from the loads since playtest 2.3): [0] the number of cars (up to kMostListSet), [1] the course group whose pack paints them, [2..7] their rows of the car table, by place
  CarPaint = 0x0707,          // the list cars' paint (K8 R1): [0..3] the four colours of the player's team, each red | green << 8 | blue << 16; [4] the team's car number (a signed word), [5] its body variant, [6] its part set (the team's look: issue #29): see `car_paint_word`
  CarChoiceCar = 0x0705,      // [0] place, [1] the list's selected place, [2] class, [3] engine row, [4] mode (2 colour, 3 gearbox), [5] z (float)
  CarEngineCar = 0x0706,      // [0] model, [1] class, [2] the view's counter, [3] gearbox choice, [4] the height's base (float), [5] the angle about y (float): see `car_engine_page_word`
  CarEngineSet = 0x0708,      // the engines the screen's loads read (`0x2694D0` case 4, the files 0x21E + n), named with `CarListSet` from the loads on (playtest 2.4): see `car_engine_set_word`

  // 0x08xx: the race-side screens (the pause, K8 R6: docs/status/k8/r6.md). What their inline packets need that is not an argument of the helper call.
  RaceLetter = 0x0800,        // the flat 3D letter `0x258CD8(table, glyph, mode)` with the pose record the screen wrote before it: see `race_letter_word`
  RaceStrip = 0x0801,         // an untextured four-vertex strip written inline (the sound page's panel at the end of `0x25BB38`): see `race_strip_word`
  ResultsTrophy = 0x0802,     // the Grand Prix standings' trophy (`0x26B030`'s `0x266E00(scale, place, angles, 0)`, K8 U6): see `results_trophy_word`; its camera is a `CarCamera` (the same block 0x1DE0E10)
  RaceTriangle = 0x0803,      // an untextured, alpha-blended triangle written inline (the retire page's arrows, `0x25ED84` to `0x25EF1C`, K10): see `race_triangle_word`

  // 0x09xx: the garage (K8 G1, docs/behaviour/menus/garage.md). Its camera is `CarCamera` (the same block 0x1DE0E10 and view call `0x220E10` as the car select's list: yaw, pitch, eye).
  GarageCar = 0x0900,         // a car of the car view (`0x201540` on the car object `0x1DB2AB0 + slot * 0xEE0` the view poses itself): see `garage_car_word`
  GaragePlatform = 0x0901,    // the platform under a car (`0x2669F0(11.0)` with the pose record at x, z): see `garage_platform_word`
  GarageModel = 0x0902,       // an engine, a trophy or a medal of the views (`0x266E00(model, position, angles, index)`): see `garage_model_word`
  FactoryCar = 0x0903,        // K8 U5: the factory's car page's car (`0x28D288`: `0x201540` on the car object `0x1DB2AB0 + slot * 0xEE0`, painted by `0x22BE78`): see `factory_car_word`; its camera is a `CarCamera`
  FactoryCarSet = 0x0904,     // K8 U5: the car the factory's car page shows, named from the page's loads on (with a `CarPaint`): see `factory_car_set_word`

  // 0x0Axx: what the menus draw as packets of their own (K8 U5: the factory's number editor and car page), drawn by the front end's layers.
  // Each lies among the calls where the screen made it (`MenuSceneRequest::callsBefore`, the chain's place: render/menu/menu_layer.h `menuDrawOrder`), at the text's depth.
  PosedGlyph = 0x0A00,        // one glyph of the menus' 3D letters (font 0) under the whole pose record (`0x2B7198`, `0x2B6EE8`): see `posed_glyph_word`
  FlatQuad = 0x0A01,          // an untextured rectangle with a colour at its top and one at its bottom (the GS packets `0x2C16B8` writes): see `flat_quad_word`
  FlatDisc = 0x0A02,          // a filled ellipse of twelve segments (`0x259B18(x, y, radius, colour)`): see `flat_disc_word`

  // 0x0Bxx: the VS menu's car page (D2009, `0x2B4458`, docs/behaviour/menus/vs_state_05.md).
  VsCar = 0x0B00,             // the page's car (`0x26A8F8`: `0x201540` on the car object `0x1DB2AB0` at the origin, painted by `0x22BE78` when the car has colours) under the camera row `0x220E10` reads: see `vs_car_word`
  VsCarSet = 0x0B01,          // the car the page loaded (`0x274240(model, column, row)`), named while the page draws it (with a `CarPaint` of the player's colour set): see `vs_car_set_word`
};

// Word indices of the opening's requests (`IntroLayers`, `IntroSlot`).
namespace intro_word {
inline constexpr std::size_t kFrame = 0, kBoxAlpha = 1, kCursorAlpha = 2, kCursorY = 3;
inline constexpr std::size_t kPicture = 0, kRatio = 1, kX = 2, kY = 3, kWidth = 4, kHeight = 5, kTextureLow = 6, kTextureHigh = 7;
}  // namespace intro_word
// Word indices of the main menu's silhouette (`Silhouette`, `0x2364F0`; ui/menu/screens/main_menu/silhouette_clock.h): [0] the motion (0 to 4, `DAT_00334B78`: rotation section 5 + m and translation section
// 10 + m of the figure pack), [1] the track frame the tick poses (work + 0xA74C before its step), [2] the ticks since the set-up (`DAT_00334EF8`; the camera's row `0x1E24D60` is it modulo the track's rows),
// [3] the composite's fade (0 to 48, `0x23D038`'s argument). The screen keeps them in its pool (the game's viewer state, not the menu block's words); no oracle walk compares them: the trace does not log the
// viewer, a scene request is not compared (D1266).
namespace silhouette_word {
inline constexpr std::size_t kMotion = 0, kFrame = 1, kTicks = 2, kFade = 3;
}  // namespace silhouette_word
// The viewer's motion count (`0x2360A0`'s `% 5`; the figure pack's rotation sections 5 to 9): the one count the clock, the kit's frame table and the host's figure use (`assets::kMenuFigureMotions` is asserted equal).
namespace silhouette_word {
inline constexpr std::uint32_t kMotions = 5;
}  // namespace silhouette_word
// Word indices of the course card's camera (`CourseCamera`, `0x27E0B8`): [0] the camera's point on its path, [1] the direction (1, or -1 when reversed), [2] the course, [3] the time of day, [4] and [5]
// the near cut and the fade the card has eased this tick (`0x334BDC`, `0x334BE0`: in quarters of the visibility row's bytes; `0x259098` takes them divided by 4).
namespace course_camera_word {
inline constexpr std::size_t kPoint = 0, kDirection = 1, kCourse = 2, kTimeOfDay = 3, kCut = 4, kFade = 5;
}  // namespace course_camera_word
// Word indices of the course card's 3D letters (`CourseLetters`, `0x2B6088(x, which)`): [0] x (float: the pose's screen x before each letter's own place), [1] which (0 to 6 a course's name, from 7 a round's),
// [2] the pose's turn about x (float, radians: the gauge less 90 degrees), [3] the colour word 0xF3 as the kit's table held it at the draw (faded), [4] the name's text (a text reference).
namespace course_letters_word {
inline constexpr std::size_t kX = 0, kWhich = 1, kTurn = 2, kColour = 3, kText = 4, kWords = 5;
}  // namespace course_letters_word
// The course card's scene of a course and direction (docs/formats/COURSE_CARD.md 1): the row `course + 7 * reverse` of the executable's table, the one rule the card (its camera's ring), the host (the
// scenes it reads) and the builder (the scene it draws) share. 14 scenes.
inline constexpr std::uint32_t kCourseCardCourses = 7, kCourseCardScenes = 2 * kCourseCardCourses;
constexpr std::uint32_t courseCardSlot(std::uint32_t course, bool reverse) { return course + (reverse ? kCourseCardCourses : 0); }
// The visibility row of a camera point (`0x27E0B8`: the point divided by the points a row covers, C division); 0 for a scene with no rows' width.
constexpr std::uint32_t courseCardRow(std::uint32_t point, std::uint32_t pointsPerRow) { return pointsPerRow != 0 ? point / pointsPerRow : 0; }
// One tick of `0x27E0B8`'s easing: the held value (in quarters) moves by 1 toward four times the row's byte.
constexpr std::int32_t courseCardEase(std::int32_t held, std::uint8_t target) {
  const std::int32_t goal = static_cast<std::int32_t>(target) << 2;
  return held + (held < goal ? 1 : 0) - (goal < held ? 1 : 0);
}
// The value `0x259098` is passed (the held quarters divided by 4, rounded toward zero as the game's `(x + 3) >> 2` for a negative x does).
constexpr std::int32_t courseCardQuarters(std::int32_t held) { return held / 4; }
// Word indices of the class mesh request (`ClassMesh`).
namespace class_mesh_word {
inline constexpr std::size_t kIndex = 0, kMode = 1, kX = 2, kY = 3, kScale = 4, kColour = 5;
}  // namespace class_mesh_word
// Word indices of the race letter (`RaceLetter`): [0] the glyph index (the character less 0x21), [1] the mode, [2] x, [3] y, [4] scale, [6] the turn about z in radians, [7] the lift's y in the mesh's units
// (floats), [5] the colour word the kit's table held at the draw (after the screen's fade).
namespace race_letter_word {
inline constexpr std::size_t kGlyph = 0, kMode = 1, kX = 2, kY = 3, kScale = 4, kColour = 5, kTurn = 6, kLift = 7;
}  // namespace race_letter_word
// Word indices of the race strip (`RaceStrip`): the corners (x0, y0) and (x1, y1) in screen pixels (signed) and the colour word.
namespace race_strip_word {
inline constexpr std::size_t kX0 = 0, kY0 = 1, kX1 = 2, kY1 = 3, kColour = 4;
}  // namespace race_strip_word
// Word indices of the race triangle (`RaceTriangle`): the three vertices (x, y) in screen pixels (signed, the 640 by 448 composition) and the colour word of all three (red low, the alpha byte high, 0x80 opaque).
namespace race_triangle_word {
inline constexpr std::size_t kX0 = 0, kY0 = 1, kX1 = 2, kY1 = 3, kX2 = 4, kY2 = 5, kColour = 6;
}  // namespace race_triangle_word
// Word indices of the car select's list car (the others are read by position in the table above).
namespace car_list_word {
inline constexpr std::size_t kPlace = 0, kZ = 1, kSelected = 2, kReflection = 3, kBase = 4, kYaw = 5, kCarRow = 6;   // [4] the height's base (the car's y is minus it times 16), [5] the angle about y (floats)
}  // namespace car_list_word
namespace car_floor_word {
inline constexpr std::size_t kTile = 0, kZ = 1, kStep = 2;   // [1] the tile's z (float), [2] the colour step taken off the alpha of the road and curb entries
}  // namespace car_floor_word
namespace car_platform_word {
inline constexpr std::size_t kPlace = 0, kZ = 1, kSize = 2, kSelected = 3;   // [1] the platform's z and [2] the size of one of its 8 by 8 quads (floats)
}  // namespace car_platform_word
namespace car_set_word {
inline constexpr std::size_t kCount = 0, kCourseGroup = 1, kFirstRow = 2;
inline constexpr std::size_t kMost = 6;   // the game loads six cars at most (`0x22C730` six times, W1 ticks 1961 to 1990)
}  // namespace car_set_word
namespace car_engine_set_word {
inline constexpr std::size_t kCount = 0, kFirst = 1;
inline constexpr std::size_t kMost = 6;   // the words of a request after the count (the six engine files of W1's case 4, ticks 1991 to 2002)
}  // namespace car_engine_set_word
namespace car_choice_word {
inline constexpr std::size_t kPlace = 0, kSelected = 1, kClass = 2, kEngine = 3, kMode = 4, kZ = 5;   // [3] the engine's number (the file `menuEngineFirst + n`), [5] the engine's z (float)
}  // namespace car_choice_word
namespace car_engine_page_word {
inline constexpr std::size_t kModel = 0, kClass = 1, kCounter = 2, kGear = 3, kBase = 4, kYaw = 5;   // [4] the height's base (as the list car's word 4) and [5] the angle about y, floats; the page's place is its platform request's word 0
}  // namespace car_engine_page_word
namespace car_camera_word {
inline constexpr std::size_t kYaw = 0, kPitch = 1, kX = 2, kY = 3, kZ = 4, kCounter = 5;
}  // namespace car_camera_word
// The garage's words (K8 G1). A car: [0] its slot (its place in the class's list), [1] its row of the car table, [2] 1 for its reflection (`0x266730`'s mirrored draw), [3] x, [4] the height's base (the car's y is
// minus its lift plus this, times 16, as the list car's), [5] the angle about y, [6] z (floats).
namespace garage_car_word {
inline constexpr std::size_t kSlot = 0, kCarRow = 1, kReflection = 2, kX = 3, kBase = 4, kYaw = 5, kZ = 6;
}  // namespace garage_car_word
// A platform: [0] x, [1] z, [2] the size of one of its 8 by 8 quads (floats), [3] the slot it stands under.
namespace garage_platform_word {
inline constexpr std::size_t kX = 0, kZ = 1, kSize = 2, kSlot = 3;
}  // namespace garage_platform_word
// A model of the views: [0] the view's state (0x10 engine, 0x12 trophy, 0x13 medal), [1] its index in the view's list, [2] its number (the engine's file is 0x21E plus it; a trophy's or a medal's resource
// entry 0x280 plus twice it), [3] x, [4] y, [5] z, [6] the angle about y (floats).
// The factory's car (`FactoryCar`): [0] the car table's row of the page's car, [1] the angle about y (float, the page's spin). The car object stands at (0, -10, -2000) (`0x28D288`'s stores).
namespace factory_car_word {
inline constexpr std::size_t kRow = 0, kYaw = 1;
}  // namespace factory_car_word
// The cars' paint (`CarPaint`), the team's look every car of a menu scene takes (issue #29, D1464: the game's loads take the record's for every car they build, `0x2694D0` the list's six, `0x274240` a page's
// one): [0..3] the four colours, [4] the car number (a signed word), [5] the body variant (the paint's pattern), [6] the part set (the wheel type).
namespace car_paint_word {
inline constexpr std::size_t kNumber = 4, kBodyVariant = 5, kPartSet = 6;
}  // namespace car_paint_word
// The factory's car set (`FactoryCarSet`): [0] the car table's row. The paint is the tick's `CarPaint` (the record's colour set, number, style and wheel type).
namespace factory_car_set_word {
inline constexpr std::size_t kRow = 0;
}  // namespace factory_car_set_word
// The VS car page's car (`VsCar`): [0] the car table's row, which also names the camera row `0x220E10` takes (the host's `assets::vsCameraRowOfCar`), [1] the angle about y (float), [2] 1 when the car is
// painted (`0x22BE78`: the rows below 0x12). The car stands at the origin with no turn about x or z.
namespace vs_car_word {
inline constexpr std::size_t kRow = 0, kYaw = 1, kPainted = 2;
}  // namespace vs_car_word
// The VS car page's set (`VsCarSet`): [0] the car table's row, [1] the paint's column and [2] its row (the load's second and third arguments). The paint is the tick's `CarPaint` (the player's colour set).
namespace vs_car_set_word {
inline constexpr std::size_t kRow = 0, kPaintColumn = 1, kPaintRow = 2;
}  // namespace vs_car_set_word
// A posed glyph (`PosedGlyph`): [0] the glyph (its character less 0x21), [1] the colour word (red low, the alpha byte high, 0x80 opaque), [2] x and [3] y of the pose (floats, the 640 by 448 composition), [4] the scale,
// [5] the turn about x (radians) and [6] the lift's z (floats): a vertex (x, y squeezed, 0) is moved by (0, 0, lift), turned about x and squeezed, then scaled and placed (docs/status/k8/u5.md 11).
namespace posed_glyph_word {
inline constexpr std::size_t kGlyph = 0, kColour = 1, kX = 2, kY = 3, kScale = 4, kTurn = 5, kLift = 6;
}  // namespace posed_glyph_word
// A flat rectangle (`FlatQuad`): [0] x0, [1] y0, [2] x1, [3] y1 (signed, the 640 by 448 composition), [4] the colour at the top and [5] at the bottom (colour words).
namespace flat_quad_word {
inline constexpr std::size_t kX0 = 0, kY0 = 1, kX1 = 2, kY1 = 3, kTop = 4, kBottom = 5;
}  // namespace flat_quad_word
// A flat disc (`FlatDisc`): [0] the centre's x and [1] y (signed), [2] the radius (the y radius is 96 % of it), [3] the colour word.
namespace flat_disc_word {
inline constexpr std::size_t kX = 0, kY = 1, kRadius = 2, kColour = 3;
}  // namespace flat_disc_word
namespace garage_model_word {
inline constexpr std::size_t kView = 0, kIndex = 1, kNumber = 2, kX = 3, kY = 4, kZ = 5, kYaw = 6;
inline constexpr std::uint32_t kEngineView = 0x10, kTrophyView = 0x12, kMedalView = 0x13;   // word 0's values (the garage's states)
}  // namespace garage_model_word
// Word indices of the standings' trophy (`ResultsTrophy`): [0] the award model's number (resource entry 0x280 plus twice it, the garage's numbering), [1] x, [2] y, [3] z, [4] the angle about y, [5] the uniform scale (floats).
namespace results_trophy_word {
inline constexpr std::size_t kModel = 0, kX = 1, kY = 2, kZ = 3, kYaw = 4, kScale = 5;
}  // namespace results_trophy_word
// Word indices of the status report's turntable (`Turntable`, docs/behaviour/menus/status_report.md): [0] the phase (`turntable_word::kPhase*`), [1] the driver's frame (`0x1E3081C`), [2] the record's selected car (its row of
// the car table), [3] its model, [4] its engine, [5] the pose (the selection word in the game's state 0x15, else 0), [6] the colour slot, [7] the emblem.
namespace turntable_word {
inline constexpr std::size_t kPhase = 0, kFrame = 1, kCarRow = 2, kModel = 3, kEngine = 4, kPose = 5, kColourSlot = 6, kEmblem = 7;
inline constexpr std::uint32_t kPhaseCar = 1, kPhaseEngine = 2, kPhaseEngineSetup = 3, kPhaseTeardown = 4;   // 1 the car (`0x229B38`), 2 the engine (`0x22A4D8`), 3 and 4 no draw
}  // namespace turntable_word
// Word indices of the turntable's set (`TurntableSet`): [0] the car's row of the car table, [1] its model (the car path is 0x346 plus it), [2] its engine (the model 0x24A + 2 n, the path 0x35B + n), [3] 1 when
// the garage's demo runs the turntable (its states 0x14 to 0x1B: it returns to the view it left, whose set the host keeps), 0 for the status report.
namespace turntable_set_word {
inline constexpr std::size_t kCarRow = 0, kModel = 1, kEngine = 2, kGarageDemo = 3;
}  // namespace turntable_set_word
constexpr std::uint16_t kindOf(MenuSceneKind kind) { return static_cast<std::uint16_t>(kind); }

}  // namespace kamata::view
