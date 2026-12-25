#pragma once
// The contract between the simulation and the picture (docs/behaviour/view.md 1; K3 plan 3.1): what one tick looks like, as plain data.
// `ViewFacts` is filled by one adapter (host/view_adapter) from the simulation's records and read by the renderer; neither layer includes
// the other, both include this and `core`.
//
// FROZEN (the merge date is recorded in docs/status/k3-s1.md) for the camera, the cars, the course blocks and `sceneCut`: no field is removed,
// retyped or reordered (one exception: `CarFacts::tint` went under version 34, D75). The light, the fog and the HUD are PROVISIONAL: their shape is assumed until draw selection and the HUD port decode
// the values (docs/behaviour/view.md 4, 5), and they may be retyped, always under a version bump. Every change bumps `kViewFactsVersion`, goes
// into `hashViewFacts` in the same change (each hasher unpacks its struct by structured binding, so a new member stops the build) and is
// announced to the consumers (render, host, the HUD, draw selection) before it merges.
//
// Conventions: the game's own right-handed vectors and row matrices (`core::Mat4`: a point is a row, `core::transform` applies the
// matrix; row 3 holds the translation, lane w of a point is 1). A matrix here is a pose that takes its own space to the world: its three upper
// rows are the axes of that space in the world (a rotation, no scale) and row 3 its origin. Angles are radians. A float is hashed by its bits, so -0 and 0 differ.
#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/race_mode.h"
#include "core/vec4.h"

namespace kamata::view {

constexpr std::uint32_t kViewFactsVersion = 34;   // 34: `CarFacts::tint` is removed (read by no pass; the paint is in the textures, D75; the owner approved the removal from the frozen cars part 2026-11-25); 33: a car's reflection mode 3 is its own value (`ReflectionMode::OpenThird`: the third strip picture; D1133); 32: the props carry the animated textures' choice (`PropFacts::smallFrame`, `bigPicture`; D65, D170, K3b B4); 31: a view may be the rear mirror's, shown reversed (`ViewFacts::mirrored`; ours, parked behind the developer's --rear-mirror); 30: each car carries its shadow's frame (`CarFacts::shadow`, the car pass's `+0x50` matrix: the wheels' roll, pitch and drop; playtest 6, D149, D313); 29: a car the 4:3 window's left or right side alone hid carries that and its span (`CarFacts::sideHidden`, `spanLeft`, `spanRight`; D77, playtest 2.1); 28: the HUD record adds the duel's rival markers (`kRivalMarker`, markers 6), the duel's opponent word, the section sign's section and stored times, and the two-player HUD's car class and variant (K6 M4, D1111 to D1113); 27: a frame is a list of views (`FrameFacts`; each `ViewFacts` adds, at its end, its index, its viewport and whether the listener follows it; K6 M2, D1095); 26: a car carries the turns of its model's extra pieces (`CarFacts::extra`, docs/behaviour/car-draw-passes.md 10; D962); 25: the night beacon carries its colour record, read from the executable (K3b W6 review S2, docs/behaviour/scenery-objects.md 4.4); 24: the scenery objects' lamps and the night beacon (K3b W6 piece 3, docs/behaviour/scenery-objects.md 4); 23: the scenery objects, each with its part matrices, light and generation (K3b W6 piece 2, docs/behaviour/scenery-objects.md 5); 22: the cars' lamp glow (`CarFacts::glow`, docs/behaviour/car-lamp-glow.md); 21: the depth of field of the race-start flyover's shots (K3b flyover F5, docs/behaviour/depth-of-field.md); 20: the screen fades of the race-start flyover (K3b flyover F4, docs/behaviour/intro.md 7); 19: the HUD record adds whether the HUD is on the screen, which it is not in the race-start flyover (K3b flyover F3, docs/behaviour/intro-camera.md 5); 18: the bursts of sparks still alive (K3b sparks PR B, D454, docs/behaviour/render-sparks.md); 17: the race's tick count, the clock the course glares and lamps blink by (K3b lamps, docs/behaviour/course-lamps.md 5); 16: each car carries its light trails' ring (K3b B3d, docs/behaviour/render-trails.md); 15: the camera adds the game's horizontal field of view (K3b car, the projection's x scale; docs/behaviour/view.md 4); 14: the HUD record adds the start countdown's clock (K3b W5b, docs/behaviour/hud.md 9.14); 13: the live particles of the pool (K3b W8 B3a, docs/behaviour/render-smoke.md); 12: the props' lit state, the start signal's fades and the signs' ids (K3b W5, docs/behaviour/course-draw-passes.md 9); 11: the billboards' colour weight (K3b W4, docs/behaviour/course-draw-passes.md 8); 10: the fog carries the depth its byte leaves 255 (K3b W1b, docs/behaviour/course-draw-passes.md 5); 9: each wheel carries the camber and the aim the draw turns its frame by, each car its table colours (K3b W2, D101, D115, D117); 8: each car carries its reflection map's facts (K3b B1, docs/formats/ENV_MAP.md 3); 7: the HUD record adds the message line's timer, the WRONG WAY animation (K3 R5); 6: the HUD record adds the course map's two car markers (K3 R5); 5: the cars' pose and wheel anchors are the draw record's frame and the camera is in the cars' units (K3 G, D100); 4: the HUD record adds the lap and the lap count (K3 R5); 3: the HUD block is the HUD record (K3 R5); 2: each car carries its own light (K3 S4, docs/behaviour/view.md 4)

constexpr int kMaxCars = 14;      // the cars of a race (the pool of the simulation)
constexpr int kWheelsPerCar = 4;
// The room of the course block list: above the largest block count of any course of the disc (468 for the course of entry 41; 6,844 blocks over the 15
// courses, docs/formats/COURSE_MODEL.md). A list longer than this is refused by the adapter, never cut.
constexpr int kMaxDrawnBlocks = 1024;
constexpr int kMaxLights = 4;     // the original lights a car with three lights and an ambient (docs/behaviour/draw-select.md 4); the room is one more, provisional

// Each `cut` below is a generation counter, not a flag: the simulation adds one whenever the thing jumped (a set-up, a reset, a teleport, a
// change of camera mode, a lap wrap of the camera) and never takes one away, so a jump inside a tick the host stepped over without drawing
// still shows between the two ViewFacts the renderer holds. Two facts with different counters are not to be interpolated.
using CutGeneration = std::uint32_t;

struct Colour {
  float red = 0.0f, green = 0.0f, blue = 0.0f;
};

// The race camera: what the game's camera block holds that the picture needs, and what V4 compares (K3 plan 3A; the screen scale and offset of
// the view-to-screen matrices are the graphics chip's and are not here, 3.8). The eye is `pose.row[3]`, with near and far in the course's units (the cars' too); row 0 is the view's x (right on the screen), row 1 its y (down
// on the screen: the game's y runs down) and row 2 the direction it looks (camera to world, in the game's own axes, docs/behaviour/view.md 1).
struct CameraFacts {
  core::Mat4 pose;
  float verticalFieldOfView = 0.0f;
  float horizontalFieldOfView = 0.0f;   // the game's own, 2 atan(320 / (xScale * focal)): 640 columns across the picture's width at 4:3 pixels of the field (docs/behaviour/view.md 4)
  float nearDistance = 0.0f;
  float farDistance = 0.0f;
  std::uint8_t mode = 0;            // the game's camera mode number (docs/behaviour/view.md 4 names them as they are decoded)
  CutGeneration cut = 0;
};

// Whether the camera has a pose: the tick is a picture of the race. An unposed camera (the intro's ticks, which are K6's) is an identity pose with no field of view and no planes, so the
// field of view says it. The one place the convention is named: the adapter makes it, the frame builder reads it.
inline constexpr bool isPosed(const CameraFacts& camera) { return camera.verticalFieldOfView > 0.0f; }

struct DirectionalLight {
  core::Vec4 direction;             // towards the light, in the world, lane w 0
  Colour colour;
};

struct LightFacts {
  std::uint8_t count = 0;
  std::array<DirectionalLight, kMaxLights> directional;   // only the first `count` count (and are hashed)
  Colour ambient;
};

// One wheel in the car's own frame. The four are in the simulation's wheel order (`sim::Wheels`); the steering is the front pair's only.
// The spin turns about the wheel's axle (the car's x axis) and is positive when the car rolls forward. The simulation's steering angle is not a fact: the draw turns the front wheels
// by what the orientation step makes of it (`yaw`), and the camber is a constant of the car's class.
struct WheelFacts {
  core::Vec4 anchor;                // where the wheel's centre is in the car's mesh frame, the suspension's height included: the vector the draw adds (`sim::wheelDrawAnchor`), not `sim::Wheel::anchor`
  float spin = 0.0f;                // the wheel's angle about its axle, modulo 2 pi
  float spinStep = 0.0f;            // how far it turned in the tick that ended here: a signed angle of at most half a turn (the game folds a tick's step
                                    // about a per-class unit that is at most pi), so that the interpolation runs the wheel the way it turned
  float yaw = 0.0f;                 // what the draw turns the frame about the car's up axis by (its negative): the steering as the orientation step aims it (`sim::wheelAim`; zero for a rear wheel)
  float camber = 0.0f;              // what the draw turns the frame about the car's z axis by, as it is (the game's few degrees of camber; zero for a car of a class without it)
};

// What the car's reflection map is made from (`sim::CarReflection`, docs/formats/ENV_MAP.md 3), the game's own integers: where the car is on the course picks the mode (`None`: no map, the
// environment pass draws nothing; `Tunnel`: the strips of mode 1; `Open`: the sky and the open road's strips; `Sky`: the sky picture alone), the fade of the strips' colour (0 to 128, 0x80 is one) and the two offsets that scroll the
// panorama (1/16 texel, V from the car's place across the road, U from its progress), the course's heading at the car turns the map about its centre, and `decal` says the environment pass
// replaces the surface's colour instead of multiplying it. The picture's own matrix (the car's view of the camera) is the renderer's: it is made from the camera and the car's pose.
// `Sky`: the map is the sky's picture as it is, no strips and no fade (the opening cinematic's cars, docs/behaviour/cinematic.md 3.8; added without a version bump: no existing fact changes). `Menu`: the map is the menus' cars' picture as
// it is (the car select's and the garage's cars, docs/formats/MENU_REFLECTION.md; added without a version bump for the same reason).
// `OpenThird`: the game's mode 3, which is `Open` with the strips' third picture (docs/formats/ENV_MAP.md 2; D1133; ViewFacts 33). The values are not the game's modes: the facts carry a mode by its meaning, and the renderer maps each to the game's
// picture and shader mode (`render::detail::carConstantsOf`). Appended last so the earlier values keep their numbers.
enum class ReflectionMode : std::uint8_t { None, Tunnel, Open, Sky, Menu, OpenThird };

struct ReflectionFacts {
  std::int32_t fade = 0;            // the strips' and the sky's colour, 0 to 128 (0x80 is one)
  float angle = 0.0f;               // radians, the course's heading at the car (-pi to pi)
  std::int32_t vOffset = 0;         // the strips' V offset in 1/16 texel (from the car's place across the road, 0x800 at the middle)
  std::int32_t uOffset = 0;         // the strips' U offset in 1/16 texel, 0 to 0x2000 (from its progress along the course)
  ReflectionMode mode = ReflectionMode::None;
  bool decal = false;
};

// One entry of the car's colour table: the vertex colour of the blocks of one type from 10 to 16 (`sim::lampTable`, the game's own bytes: 0x80 is one for the colour as it is for the alpha).
struct TableColour {
  std::uint8_t red = 0, green = 0, blue = 0, alpha = 0;
};
constexpr int kFirstTableType = 10;   // the first block type whose colour the table holds
constexpr int kTableTypes = 7;          // the types 10 to 16

// A car's light trails (docs/behaviour/render-trails.md): the eight past entries of its ring, newest at `newest` and older ones at the indices before it (modulo 8), each the car's matrix of its tick
// in the view of that tick's camera (x, y and z lanes moved towards the eye by the original's depth bias) and the level of each of the three lamp channels; `written` has bit e set when entry e holds
// a matrix (a ring the car pass has not filled yet has none, and its ribbons end there); whether each channel's ribbons are finished (every level fell to zero) and whether the car's ribbons are drawn
// this tick (the camera has a pose and a channel is not finished). Not interpolated: the newer tick's, as the original draws them once a tick.
constexpr int kTrailEntries = 8;
constexpr int kTrailChannels = 3;
struct TrailFacts {
  std::array<core::Mat4, kTrailEntries> localToView;
  std::array<std::array<std::uint8_t, kTrailChannels>, kTrailEntries> level;   // by entry, then channel
  std::array<std::uint8_t, kTrailChannels> finished;
  std::uint8_t newest = 0;
  std::uint8_t written = 0;
  bool drawn = false;
};

// The car's lamp glow (docs/behaviour/car-lamp-glow.md 2): what the game's gate (`0x228D98`) reads that is the car's own, for the renderer to make the glow of the frame's camera. `lamps` 0: no glow
// (the lamps are off, or the car has no class of the table).
struct GlowFacts {
  std::array<float, 3> point{};   // the lamp's place in the car's own frame (the second lamp's x is the negative)
  float push = 0.0f;              // added to the place's z for the depth the glow is tested at
  std::uint16_t level = 0;        // the lamps' level (the status record's first level, 0 to 255)
  std::uint8_t lamps = 0;         // 0, 1 (the class with one lamp on the car's middle) or 2
  std::uint8_t divisor = 1;       // what the disc's alpha is divided by: 6 for the class 0x10, else 1
};

// Frames a car is drawn at when its own matrices come from somewhere other than the simulation's wheels (the opening cinematic's car rigs: `0x23E870` copies ten bone matrices into the draw record, docs/behaviour/cinematic.md 3.8):
// the world matrix of each frame the draw uses, in the order of `render::CarFrame`: the car's own, the four spinning wheels, then the four fixed pieces. When present they replace the composition from `pose` and `wheels`
// (which still give the wheels' places in the car's frame). A race's car has none, and a car with none hashes as it did before the field existed (no version moved).
struct RiggedFrames {
  bool present = false;
  std::array<core::Mat4, 9> frames{};
};

// What the car draw turns a model's extra pieces by (`0x227298`, docs/behaviour/car-draw-passes.md 10), in radians, for every car: the amount of the car's status record (`sim::PlayerStatus::slotAmount`), which
// the lamps that come up on the models 4, 5 and 8 are turned about their hinge by, and the car's steering angle, which the steering wheel of the models 16 and 17 follows. Which of the two a piece reads, if the
// model has one, is the hinge's (`render::SceneCarHinge::turn`).
struct ExtraPieceFacts {
  float lampTurn = 0.0f;
  float steering = 0.0f;
};

// Where the car's shadow hangs in the car's frame (the car pass `0x201540`'s matrix at the draw record's `+0x50`, `sim::shadowFrame`): the identity turned about z by `roll`, then about x by `pitch`, then moved
// `drop` along y (the mesh's units), all before the car's `pose`. The four suspensions' travels make it, so the shadow's cap follows the wheels' contact with the road, not the body's roll and pitch.
// `endDrop` is how far below the cap the volume ends, straight down in the world (the game's `0x223E98`: the position scale times the draw record's `+4`, the car's ground height plus 0.7); the car draw draws
// no shadow when it is not above zero.
// `present` false (the menus', the cinematic's and the tools' cars, which have no suspension): the renderer hangs the shadow from the wheels' anchors as before.
struct ShadowFacts {
  bool present = false;
  float roll = 0.0f;
  float pitch = 0.0f;
  float drop = 0.0f;
  float endDrop = 0.0f;
};
struct CarFacts {
  core::Mat4 pose;                  // the car's matrix as the draw has it (`sim::bodyMatrix`: the position in the course's units, the mesh shifted by the centre offset), not `carMatrix`
  std::array<WheelFacts, kWheelsPerCar> wheels;
  std::uint8_t model = 0;           // which of the car models of the disc
  std::uint8_t detail = 0;          // the level of detail, 0 the nearest (for a `sideHidden` car, the level it is drawn at in a wider picture)
  bool visible = false;             // the car is in the race and its body is to be drawn in the game's 4:3 picture
  // D77: the game's cull hid the car only by the 4:3 window's left or right side (in front of the eye, not by the top or bottom, within the cull distance). `spanLeft` and `spanRight` are the x span of its corners in
  // front of the eye in half-widths of the 4:3 window from its centre (-1 and 1 are its edges). A picture `widening` times as wide as the game's draws it while the span reaches into [-widening, widening]: `carDrawn`.
  bool sideHidden = false;
  // The side flag of the game's car draw (`0x227298`'s fourth argument): 1 (true) when the draw picks each wheel's part from its facing in the picture (the race's own draw `0x226EB0`; the car select's list cars that
  // are not the selected one: `0x201540` with a force below 0), 0 when every wheel is the whole wheel part (`0x201540` with a force of 0 or more: the selected list car, the garage, the engine page, the factory).
  bool wheelFacingTest = true;
  float spanLeft = 0.0f, spanRight = 0.0f;
  CutGeneration cut = 0;
  LightFacts light;                 // what the car is lit with (`count` 0: the simulation lit none, the draw data has no light): the game lights each car by where it is on the course
  ReflectionFacts reflection;       // the map the environment pass reflects (`None` for a car the draw selection did not hand to the car pass)
  std::array<TableColour, kTableTypes> tableColours;   // the colours of the blocks of types 10 to 16 (the lamps and the marks of the glass), as the car pass leaves them for the builder
  TrailFacts trail;                 // the car's light trails (not interpolated)
  GlowFacts glow;                   // the car's lamp glow (the newer tick's)
  RiggedFrames rig;                 // the cinematic's cars only
  ExtraPieceFacts extra;            // the newer tick's (not interpolated)
  ShadowFacts shadow;               // blended with the wheels
};

// Whether a picture `widening` times as wide as the game's 4:3 picture (1 or more: a picture no wider than the game's draws the game's set) draws the car: the game's `visible`, or a `sideHidden` car whose span
// reaches into the wider window. The one test every consumer of a car's visibility uses (the renderer's draws, the interpolation's presence).
inline bool carDrawn(const CarFacts& car, float widening) {
  return car.visible || (car.sideHidden && car.spanRight >= -widening && car.spanLeft <= widening);
}

// Whether the car may be drawn in some picture (the game's set and the side-hidden ones): what the interpolation, which knows no picture, treats as present.
inline bool carMayBeDrawn(const CarFacts& car) { return car.visible || car.sideHidden; }

// One block of the course to draw, and the version of it (0 the nearest).
struct DrawnBlock {
  std::uint16_t block = 0;
  std::uint8_t detail = 0;
};

struct CourseFacts {
  std::uint16_t blockCount = 0;
  std::array<DrawnBlock, kMaxDrawnBlocks> blocks;   // only the first `blockCount` count (and are hashed)
};

struct FogFacts {
  float nearDistance = 0.0f;
  float farDistance = 0.0f;
  Colour colour;
  float rampStart = 0.0f;   // the view depth from which the fog applies: it is 0 at `farDistance` and linear in the depth, from `rampStart` (docs/behaviour/course-draw-passes.md 5.2)
};

// The roadside trees' colour: each billboard carries two colours and the program blends them by this weight, 0 to 1 (how far the camera's heading is from the course's angle; `sim::billboardWeight`,
// docs/behaviour/course-draw-passes.md 8.2).
struct BillboardFacts {
  float weight = 0.0f;
};

// The lit state of the course's props: the start signal's three lamps (the fade of each, 0 to 0x80, the original's words `0x334AC4`, `0x334AC8` and `0x334ACC`: red, green and yellow), the part the gantry's
// board shows (`message`, `0x334AB8`: 7, 8 and 9 for the start's 3, 2 and GO; 10 and 11 the lap's signs; -1 none) and the roadside sign's part (`sign`, `0x334ABC`: 12 to 19, -1 none). The two ids
// are the part numbers of the props file (`render::propPartOf`). `reverse`: the hub's reverse word `0x1DBFCF0` is not zero (`sim::Race::reverse` is nonzero), which makes the draw take the records of kinds 0x14 and 0x15 for the board and the sign and skip those of kinds 7 and 0xC.
// The animated textures' choice ranges (the chains of each patch less the default, `PropFacts`): written in the simulation (`sim::kAnimatedSmallFrames`, `kAnimatedBigPictures`), here, the scene (`render::variantCount`) and
// the props file's chain counts (assets); each pair is asserted equal by the one layer that sees both (host/view_adapter.cpp: sim and view; render/frontend/scene_animation.cpp: view, scene and assets).
inline constexpr std::int32_t kPropSmallFrames = 8, kPropBigPictures = 14;

struct PropFacts {
  std::int32_t redFade = 0, greenFade = 0, yellowFade = 0;
  std::int32_t message = -1;
  std::int32_t sign = -1;
  bool reverse = false;
  // The animated textures (version 32; `sim::animatedPropsChoice`, docs/formats/COURSE_MODEL.md 9): which chain of each patch the draw `0x221770` has sent this tick, the index in the patch's own group, 0 the default.
  // `smallFrame` 0 to 8 (the 28 x 12 patch: `p[0]`, then the frames `p[1]` to `p[8]`), `bigPicture` 0 to 14 (the 96 x 64 patch: `p[9]`, then the track's picture `p[10 + trackChoice]`).
  std::int32_t smallFrame = 0, bigPicture = 0;
};

// One live particle of the simulation's pool (`sim::ParticleRecord`), as the smoke draw reads it (docs/behaviour/render-smoke.md 1): where it is in the world (the adapter turned a particle
// still near its car by the car's matrix, as the original's draw does, and divided the point by its w lane, which drifts above 1 for a body particle: render-smoke.md 3.4; the version tracks the layout, so the
// values' change of meaning is no bump), the size its sprite grows by (over that w too), the three tint bytes and the alpha byte `0x208BE0` left it, and the offsets of the
// two layer sprites' texture in 1/16 texel (each within +-511). The order is the pool's (the small ring, then the large), which is the order the original draws them in.
struct ParticleFact {
  core::Vec4 position;
  float size = 0.0f;
  std::array<std::uint8_t, 3> colour{};
  std::uint8_t alpha = 0;
  std::array<std::int16_t, 4> texture{};
};

// The pool has 0x380 records (0x200 and 0x180: `sim::kParticleCount`); a fact is made for each that is alive.
constexpr int kMaxParticles = 0x380;

struct ParticleFacts {
  std::uint16_t count = 0;
  std::array<ParticleFact, kMaxParticles> particles;   // only the first `count` count (and are hashed)
};

// One burst of sparks still alive (docs/behaviour/render-sparks.md 1): where the car threw it (`origin`, in the car's own units as the draw's body position, 1/16 of a world unit), the direction it went (against the car's
// velocity, normalised), the C library's generator before the burst's draws (the picture replays the burst's 72 launches from it, D34) and how many ticks ago it started (0 on the tick of the burst). Plain values:
// the sparks of a burst are a pure function of these (`view/effects/spark_age.h`).
struct SparkBurstFact {
  std::uint32_t age = 0;
  core::Vec4 origin;
  core::Vec4 direction;
  std::uint32_t libraryRandomBefore = 0;
};

// The original has eight slots of sparks, and so the room is eight (a ninth burst takes the place of the oldest: `sim::SparkBurstLog`).
constexpr int kMaxSparkBursts = 8;

// The bursts alive, oldest first (the order a fresh original fills its slots in), not interpolated: the newer tick's.
struct SparkFacts {
  std::uint8_t count = 0;
  std::array<SparkBurstFact, kMaxSparkBursts> bursts;   // only the first `count` count (and are hashed)
};

// A scenery object (docs/behaviour/scenery-objects.md): the helicopter, an aeroplane, a bird or a vehicle beside the course. `slot` is its place in the simulation's pool and `generation` counts the times the slot was given to a
// new object or the object's animation started over, so two facts with the same slot and generation are one object moving continuously and any other pair is a jump (never interpolated: the same rule as a car's
// cut). `type` is the game's (0 to 0x13); the object draws `partCount` parts, part `i` at `parts[i]`, a pose in the world as a car's (row 3 is the part's origin), and is lit as a car is. `light.count` 0: the
// simulation lit it with none (the frame's light is used). `lamps` are the lamps of the object that show on this field (docs/behaviour/scenery-objects.md 4.2), drawn at their place in part 0's frame.
constexpr std::size_t kSceneryTypeCount = 0x14;   // the game's types, 0 to 0x13 (`sim::kSceneryTypeCount`; docs/behaviour/scenery-objects.md 2.1)
constexpr int kMaxSceneryObjects = 64;   // the game's pool (`sim::kSceneryPool`)
constexpr int kMaxSceneryParts = 5;      // the most parts a type of object draws
constexpr int kMaxSceneryLamps = 5;      // the most lamps a type of object carries (`sim::kSceneryLampsMax`)

// One lamp of a scenery object that shows on this field (docs/behaviour/scenery-objects.md 4.2, 4.3): the glow the game draws with `0x23B8C8` at `place` in the frame of the object's first part (bone 0), with
// the glow's disc colour, the ring's and the star's alpha bytes (`levelA`, `levelB`: as they are for a lamp with `facing` false, else to be scaled by how squarely the part's z axis faces the camera) and the
// glow's two sizes (its scale is `max(sizeMul / w, sizeMin)`, `w` the view depth over the focal length). Not interpolated: the newer tick's.
struct SceneryLampFacts {
  std::array<float, 3> place{};
  std::array<std::uint8_t, 3> colour{};
  bool facing = false;
  std::uint16_t levelA = 0, levelB = 0;
  float sizeMin = 0.0f, sizeMul = 0.0f;
};

struct SceneryObjectFacts {
  std::uint8_t slot = 0;
  std::uint8_t type = 0;
  std::uint8_t partCount = 0;
  std::uint8_t lampCount = 0;                        // the lamps that show: the first `lampCount` of `lamps` count (and are hashed)
  CutGeneration generation = 0;
  LightFacts light;
  std::array<core::Mat4, kMaxSceneryParts> parts;   // only the first `partCount` count (and are hashed)
  std::array<SceneryLampFacts, kMaxSceneryLamps> lamps;
};

// The night beacon (docs/behaviour/scenery-objects.md 4.4): one lamp of the course, drawn at the origin of `world` (the world matrix of its bone, whose z axis is the way it faces) when `lit`, if the facing value
// is at least `facing` (the executable's 0.8, which is also the size of its second glow), with the glow's colour record (the executable's: red, green, blue and the disc's centre alpha). `world` is interpolated as a pose is (the turn about y the shorter way round); the rest is the newer tick's.
struct SceneryBeaconFacts {
  bool lit = false;
  float facing = 0.0f;
  std::array<std::uint8_t, 4> colour{};
  core::Mat4 world;
};

// The live objects in the order the game draws them: by type, then by slot. Not blended between objects that differ in slot or generation; the pose of the same object is, like a car's.
struct SceneryFacts {
  std::uint8_t count = 0;
  std::array<SceneryObjectFacts, kMaxSceneryObjects> objects;   // only the first `count` count (and are hashed)
  SceneryBeaconFacts beacon;
};

// The most lap-time rows the HUD lists (the lap in progress and up to four before it; docs/behaviour/hud.md 2).
constexpr int kHudLapRows = 5;

// The sign the HUD driver asked for on the tick (`kind` -1: none). The kinds, values and timers are the original's own (docs/behaviour/hud.md 1): the lap, gain, time, section and
// first-lap signs, the number or time each shows and how long it has been up.
constexpr std::int32_t kBannerLap = 0, kBannerGain = 1, kBannerTime = 2, kBannerSection = 3;   // the other signs
constexpr std::int32_t kBannerFirstLap = 4;   // the first-lap sign's kind ("QUALIFYING RANK"; the others are listed in docs/behaviour/hud.md 1)

struct HudBannerFacts {
  std::int32_t kind = -1;
  std::int32_t value = 0;
  std::int32_t timer = 0;
};

// One car marker of the HUD's course map, as the original's marker routine (`0x253568`) reads its car: the car's place on the course (`x`, `z`) and the turn of the car's own plane
// (the original's matrix of the car's angles: the x and z lanes of its x and z rows), which turns the marker's triangle. `shown` is false when there is no such car.
constexpr int kPlayerMarker = 0, kLeaderMarker = 1, kRivalMarker = 2, kMaxRivals = 4, kMapMarkers = kRivalMarker + kMaxRivals;   // the places of `HudFacts::markers`: the player, the leading computer car (the yellow one: never the player, hud.md 9.4), then the duel's rivals (the computer cars 0 to 3)

struct MapMarkerFacts {
  bool shown = false;
  float x = 0.0f, z = 0.0f;
  float acrossX = 0.0f, acrossZ = 0.0f;   // the matrix's row 0, lanes x and z
  float depthX = 0.0f, depthZ = 0.0f;     // its row 2, lanes x and z
};

// The values the HUD shows, as the HUD's record holds them (the simulation's calls folded by the adapter, docs/behaviour/view.md 5): numbers, no layout and no formatting. Times are
// milliseconds, 0 or less for none. The number of cars is `ViewFacts::carCount`. The persistent part (the dynamics, the place and the times) is the record's value after the tick; the
// banner, the message flag and the results are what the tick asked for (they are cleared on a tick that asks for none). Interpolation takes the newer tick's (nothing blends).
struct HudFacts {
  std::int32_t kind = 0;            // the HUD kind of the race (the car's tachometer and panel set; the owner's race is 0): the host's choice
  std::int32_t lapRowCount = 0;     // the lap rows listed, 0 to kHudLapRows
  core::RaceMode raceMode = core::RaceMode::GrandPrix;  // the race's mode (view.md 5); PROVISIONAL: the layout may ask for view-level facts instead
  std::int32_t manual = 0;          // the car's gearbox word (AT or MT)
  std::int32_t gear = 0;
  std::int32_t place = 0;           // 1 for the first
  std::int32_t lap = 0;             // the player's car's lap (the row labels and, in the section race, the place digit show it)
  std::int32_t lapThreshold = 0;    // the race's laps (the row labels are clamped against it)
  std::int32_t shownSpeed = 0;      // the record's word: the speed as an integer (the digits are the layout's)
  std::int32_t revs = 0;            // the record's word: the engine's revs as an integer (the pointer's angle is the layout's)
  std::array<MapMarkerFacts, kMapMarkers> markers;   // the course map's markers: the first player's car, the leading computer car (the lowest rank of the computer list), then the computer cars 0 to 3 (the duel's rivals: `0x2538F0` marks them in race mode 1)
  std::int32_t opponent = 0;        // the duel's opponent (hub +0xC, `RaceConfig::classWord`; 0 outside the duel): it names the single rival's marker colour
  std::int32_t rivals = 0;          // the markers of `kRivalMarker` on: 0 outside the duel, 1 in a duel, `kMaxRivals` in Battle Royal (derived by the adapter from `sim::isBattleRoyal`)
  std::int32_t section = 0;         // the first player's car's word +0x208 (`Car::standing`): the section sign names the section from it, `(section + 2) % 3`
  std::array<std::int32_t, 3> bestSections{};   // `DAT_01DC09A4`, the best lap's section times before the lap was beaten (`Race::bestLapSectionsBefore`): the section sign's difference row and stored time (D203)
  std::int32_t player = 0;          // whose record this is: 0, or 1 for the second player's HUD of the two-player race (its elements are laid out `player * 0xE0` rows down, `0x2538F0`)
  std::int32_t timeLimit = 0;       // the race's time limit in frames (`Race::timeLimit`, hub +0xA14): the two-player race's timer panel shows it as minutes and seconds (`0x217E78`)
  std::int32_t carClass = 0;        // the player's car's class and variant words (the class and variant words of the player's menu block, hub +0xC0 + 0x70 p: the menu's choice): the two-player tachometer's red zone is read from them (kind 0x1B)
  std::int32_t carVariant = 0;
  bool lit = false;                 // true when the car is in the dark (node bits bit 1): the pointer and the panels light up
  std::int32_t bestLap = 0;
  std::int32_t total = 0;
  std::int32_t countdown = -1;      // the time left shown by a checkpoint race (milliseconds, plus the original's 999), -1 when none
  std::array<std::int32_t, kHudLapRows> lapRows{};
  HudBannerFacts banner;
  bool message = false;             // the message line is asked for (gates its clock only: the line is drawn when `messageShown` is not -1)
  std::int32_t results = -1;        // the results' overlay: the world count it is asked with, -1 when not asked
  std::int32_t messageTimer = 0;    // the message line's own clock after the tick (the record's +0x84: counts the ticks the line has been up, 0 to 0xEF, back to 0)
  std::int32_t messageShown = -1;   // the clock's value this tick's message line is drawn at, -1 when no line is drawn (the animation: hud.md 9.6)
  std::int32_t startClock = 0;      // the start countdown's clock: the game's frame counter less 0xB4 while the countdown routine runs (1 to 0x11A, 0 when it does not: hud.md 9.14)
  bool shown = false;               // the HUD is on the screen: the race's mode is above 0. The flyover that comes before the countdown has none (the HUD driver, 0x218060, is not called: hud.md 1)
};

// A full-screen blend of one colour over the finished picture: the race-start flyover's black fade in and its white end (docs/behaviour/intro.md 7). Alpha 0 is no fade, 128 is opaque (the game's 0x80).
// Up to `kMaxScreenFades` run at once, drawn in order; interpolation takes the newer tick's.
constexpr int kMaxScreenFades = 2;
constexpr std::uint8_t kScreenFadeOpaque = 128;
struct ScreenFadeFact {
  std::array<std::uint8_t, 3> colour{};   // red, green, blue
  std::uint8_t alpha = 0;                 // 0 to `kScreenFadeOpaque`
};
struct ScreenFadeFacts {
  std::array<ScreenFadeFact, kMaxScreenFades> fades;
};

// The depth of field the flyover's shot asks for this tick (the game's 0x2429D0 through 0x240CB0; docs/behaviour/depth-of-field.md): the passes over the picture (0: none, as in every race tick), the planes of the
// depth of field's own projection (it has its own: the picture's depth is converted by it) and the rectangle's four numbers, all in the camera's units: the far band starts at `rect[0]` and runs `rect[2]`
// away from the camera, the near band starts at `rect[1]` and runs `rect[3]` towards it. Interpolation takes the newer tick's.
struct DepthOfFieldFacts {
  std::uint8_t roundTrips = 0;
  float projectionNear = 0.0f, projectionFar = 0.0f;
  std::array<float, 4> rect{};
};

// The colour grade of the opening cinematic (the game's 0x2478C0; docs/behaviour/cinematic.md 3.6): the six numbers of its call. A tone curve (a cubic of the colour, set by `curveA` and `curveB`) is applied to each of
// the picture's red, green and blue, then three lerped colour words mix the three results into the output (`blend` 1 keeps the channels, 0 turns them into the luminance mix 0.297, 0.586, 0.117) and
// `gain` scales each output channel. `on` is false for every picture that has no grade; interpolation takes the newer tick's.
struct ColourGradeFacts {
  bool on = false;
  std::array<float, 3> gain{};
  float blend = 0.0f;
  float curveA = 0.0f, curveB = 0.0f;
  float flashAdd = 0.0f;   // white added to the scene before the curve (the camera flash `0x23CC88`: its fixed alpha over 128); the game's flashes are in the picture the grade then takes (docs/behaviour/cinematic.md 3.6)
  float flashMix = 0.0f;   // the scene's lerp towards white before the curve, after the added flash (shot 37's `0x245F10` quad: its alpha over 128)
};

// Where a view is on the output picture, as fractions of its width and height from the top left (the original's mode 6 draws its two views in the top and the bottom half, docs/behaviour/view.md 10): a
// one-player race's view fills the picture. The renderer's projection takes its aspect from this and the output's size; the picture's own size is the host's.
struct ViewportFacts {
  float x = 0.0f, y = 0.0f, width = 1.0f, height = 1.0f;
};

// Whether the sound's listener follows this view's car and camera: the game's listener is one record per player (`0x1E37360` and its neighbour) and the mono sound of the two-player race is panned against one of them
// (docs/behaviour/view.md 10: not settled, view 0 assumed). Exactly one view of a frame has it.
struct ListenerFacts {
  bool follows = false;
};

// One view of a frame: the camera, the course blocks the draw selection chose for it, its light and fog, the HUD it shows and what the cars look like from it (their level of detail, whether they are drawn, their light trails in
// its camera's space), with every cut counter that is its own. It also carries the scene it draws (the cars' poses, the particles, the sparks, the scenery, the props, the clock): those are equal in every view of a frame
// (`sameScene`), so that the renderer draws a view from this one record. `index` is its place in the frame: the key of its trails bank, its TAA history and its HUD target.
struct ViewFacts {
  CameraFacts camera;
  std::uint8_t carCount = 0;                   // the first `carCount` of `cars` count (and are hashed)
  std::array<CarFacts, kMaxCars> cars;
  CourseFacts course;
  LightFacts light;
  FogFacts fog;
  BillboardFacts billboard;
  PropFacts props;
  HudFacts hud;
  ParticleFacts particles;                     // the live particles (not interpolated: the newer tick's)
  SparkFacts sparks;                           // the bursts of sparks alive (not interpolated: the newer tick's)
  SceneryFacts scenery;                        // the scenery objects alive (their poses are blended, an object that is new or started over is not)
  std::uint32_t raceTicks = 0;                 // the ticks the race has run (`sim::Race::raceClock` after the tick; the newer tick's): the clock of the course's blinking lights, a pure function of the tick (docs/behaviour/course-lamps.md 5)
  DepthOfFieldFacts depthOfField;              // the flyover's depth of field, none in a race (the newer tick's)
  ScreenFadeFacts screenFade;                  // the flyover's fades over the picture, none in a race (the newer tick's)
  ColourGradeFacts grade;                      // the opening cinematic's colour grade (the newer tick's); off in every race and demo
  CutGeneration sceneCut = 0;                  // the whole picture jumped (a new race, a restart): the renderer drops its history
  std::uint8_t index = 0;                      // K6 M2: this view's place in the frame (0 first): the key of its trails bank, its TAA history and its HUD target
  ViewportFacts viewport;                      // where it is on the picture
  ListenerFacts listener;                      // whether the sound's listener follows it
  bool mirrored = false;                       // the rear mirror's view (ours to switch on; the game's layout 1): shown left to right reversed, as the game's mirror matrix and flipped winding draw it
};

static_assert(std::is_trivially_copyable_v<ViewFacts>, "ViewFacts is plain data, copied with =");

// The counts of the parts are within the room of their arrays. A fact that fails this is a bug of whoever filled it (the adapter refuses to build
// one); `interpolate` and `hashViewFacts` assert it.
constexpr bool sceneryWithinCapacity(const SceneryFacts& scenery) {
  if (scenery.count > kMaxSceneryObjects) return false;
  for (std::size_t i = 0; i < scenery.count; ++i) {
    if (scenery.objects[i].partCount > kMaxSceneryParts || scenery.objects[i].lampCount > kMaxSceneryLamps) return false;
  }
  return true;
}

constexpr bool withinCapacity(const ViewFacts& facts) {
  return facts.carCount <= kMaxCars && facts.course.blockCount <= kMaxDrawnBlocks && facts.light.count <= kMaxLights && facts.particles.count <= kMaxParticles && facts.sparks.count <= kMaxSparkBursts && sceneryWithinCapacity(facts.scenery);
}

// The views of one tick (K6 M2, docs/behaviour/view.md 10): one for every race but the two-player race (mode 6: two), in the order the game drives them (view 0 first). A race's host draws `views[0]` until the split screen (H1).
// The count changes only at a cut (a race starts, or the two-player race's second view comes on: `interpolate` never blends across a change of count).
constexpr int kMaxViews = 2;

struct FrameFacts {
  std::uint8_t viewCount = 1;
  std::array<ViewFacts, kMaxViews> views;
};

static_assert(std::is_trivially_copyable_v<FrameFacts>, "FrameFacts is plain data, copied with =");

// The views are numbered by their place, each within the room of its arrays, and exactly one of them has the listener.
constexpr bool withinCapacity(const FrameFacts& frame) {
  if (frame.viewCount < 1 || frame.viewCount > kMaxViews) return false;
  int listening = 0;
  for (int i = 0; i < frame.viewCount; ++i) {
    const ViewFacts& view = frame.views[static_cast<std::size_t>(i)];
    if (view.index != i || !withinCapacity(view)) return false;
    if (view.listener.follows) ++listening;
  }
  return listening == 1;
}

}  // namespace kamata::view
