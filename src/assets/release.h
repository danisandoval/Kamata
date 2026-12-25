#pragma once
// The releases of the game this program knows, and where each keeps what the assets and load layers need (docs/formats/R5_ALL.md, 2):
// the archive and its table, the geometry's entries and tables, the loader's executable words, the entry numbers of the course pack and
// the race tables. One row per release: another region is one more row and no other change (D60). Every number is [observed] for the
// US release.
#include <array>
#include <cstdint>
#include <span>
#include <string_view>

#include "assets/code_constant.h"
#include "assets/file_system.h"
#include "core/outcome.h"

namespace kamata::assets {

// The rank table at `HudRelease::rankLimitTable` (the first-lap sign's rank and the finish's voice limit): six classes of four rounds, in words, entry `class * 4 + round`.
inline constexpr std::int32_t kRankTableClasses = 6, kRankTableRounds = 4, kRankTableEntries = kRankTableClasses * kRankTableRounds;

// Where the geometry lifters read: which archive entries are courses and car bodies, and where the executable holds the tables of the
// cars' levels of detail (docs/formats/COURSE_MODEL.md, CAR_MODEL.md).
struct GeometryRelease {
  std::span<const std::uint16_t> courseEntries;     // the archive entries that are course files, in key order
  std::uint16_t firstCarEntry = 0;                  // the body file of car model 0
  std::uint16_t entriesPerCar = 0;                  // the entries of one model: body, variants, textures, part sets
  std::uint16_t carModels = 0;
  std::uint16_t firstPropsEntry = 0;                // the props file of the first course in `courseEntries`; the others follow in the same order
  std::uint32_t carLodTableOffset = 0;              // in the executable file
  std::uint32_t redrawTextureCodeOffset = 0;        // in the executable file: the six instructions that build the redraw batches' texture register (course_redraw_texture.h)
  std::uint32_t cinematicRedrawTextureCodeOffset = 0;   // the same six in the opening cinematic's course draw (0x23EE88)
};

// What the loader needs that the executable's bytes do not say by themselves: the global pointer the game's code addresses its data
// section by, and the words the game's boot code makes at start (they are not in the file: the boot code stores them past the end of
// the file's bytes) (docs/formats/EXECUTABLE.md).
struct LoaderRelease {
  std::uint32_t globalPointer = 0;  // a word of the data section is at `globalPointer - n`
  // The length of a tick: boot (0x2194B8) copies the float at `globalPointer - timeStepSourceBelowGlobalPointer` (1/60) to the word the stages read.
  std::uint32_t timeStepSourceBelowGlobalPointer = 0;
  // The scale the position gets into the car's first vector: a literal of the boot code, which stores it where the stage reads it.
  float positionScale = 0;
};

// The archive entries the loaders name by number: the course packs and the two files that copy sections of them (docs/formats/COURSE.md 1),
// and the race tables of the mode (SPECIFICATIONS.md).
struct EntryNumbers {
  std::uint32_t courseFileFirst = 0;    // the file of course key k (`group * coursesPerGroup + sub`) is `courseFileFirst + k` (only the keys of `GeometryRelease::courseEntries` are ever read)
  std::uint32_t coursesPerGroup = 0;
  std::uint32_t coursePackFirst = 0;    // the pack of course group g is `coursePackFirst + g`
  std::uint32_t courseTablesFirst = 0;  // copies the first bytes of section 0 of pack g
  std::uint32_t courseFlagsFirst = 0;   // copies the first bytes of section 7 of pack g
  std::uint32_t lineUpFirst = 0;        // the line-up limits of a championship or a duel
  std::uint32_t raceTimeLimit = 0;      // the time-limit tables of a race and of a trial
  std::uint32_t trialTimeLimit = 0;
  std::uint32_t menuEngineFirst = 0;    // the car select's engine viewer: the file of engine n is `menuEngineFirst + n` (`0x2694D0` case 4 adds 0x21E to the car table row's second halfword; docs/formats/MENU_ENGINE.md)
  // Playtest 4 (docs/formats/MENU_ENGINE.md 4, TURNTABLE_PATH.md): the two-entry models (award n at `menuAwardFirst + 2 n`, the status report's engine n at `turntableEngineFirst + 2 n`, each with its texture chain
  // next) and the turntable's paths (car model m at `turntableCarPathFirst + m`, engine n at `turntableEnginePathFirst + n`): immediates of `0x274120`'s callers (`0x26C030`, `0x27E980`, `0x27E7F8`).
  std::uint32_t menuAwardFirst = 0;
  std::uint32_t turntableEngineFirst = 0;
  std::uint32_t turntableCarPathFirst = 0;
  std::uint32_t turntableEnginePathFirst = 0;
  std::uint32_t turntableCarPaths = 0;      // how many car paths there are (models 0 to 20)
  std::uint32_t turntableEnginePaths = 0;   // how many engine paths there are (engines 0 to 21)
};

// Where the executable keeps what the cars' paint reads (docs/formats/CAR_PAINT.md): the three pointers to the glyphs of the race
// number's digits, the three glyph sizes in quadwords, and the order in which the paint's palette ramps are written. Read at load from
// the user's executable, never stored in the program.
struct CarPaintRelease {
  std::uint32_t glyphSourceTable = 0;    // three words, one per number section: the address of the glyph of the digit 0
  std::uint32_t glyphQuadwordTable = 0;  // three bytes: the quadwords of one glyph of each section
  std::uint32_t rampOrderTable = 0;      // 30 bytes: the palette offset (in words) of each ramp
};

// Where the executable keeps the points the car draw projects to tell which side of a wheel faces the camera (docs/formats/CAR_PAINT.md 6): two tables of three points
// (four floats each, 0x30 bytes a table: the wheels 0 and 2, then 1 and 3). Read at load from the user's executable.
struct WheelFacingRelease {
  std::uint32_t pointTable = 0;
};

// Where the executable keeps the hinges of the cars' extra pieces (docs/behaviour/car-draw-passes.md 10): seven points of four floats, in the car's frame (two for model 4, two for model 5, one each for the
// models 8, 16 and 17), and four angles (the two lamps' turns about y of the models 4 and 5, then the tilt of model 16's piece and of model 17's). Read at load from the user's executable.
struct CarExtraRelease {
  std::uint32_t hingeTable = 0;
  std::uint32_t angleTable = 0;
};

// Where the executable keeps what the HUD's art is made of (docs/formats/HUD.md): the table of sprites, the four tables that say which archive
// entries a HUD kind loads, and the first entry of each of the three families of HUD files. Read at load from the user's executable.
struct HudRelease {
  std::uint32_t spriteTable = 0;                  // the address of the sprite table: `spriteCount` records of 24 bytes
  std::uint32_t spriteCount = 0;
  std::array<std::uint32_t, 4> kindTables{};      // the address of each of the four tables of 28 words, indexed by HUD kind: needle file, tachometer file, first and second panel file
  std::array<std::array<std::int32_t, 2>, 4> kindTail{};  // words 24 and 25 of each table, which the game's code makes from immediates
  std::uint32_t firstNeedleEntry = 0;             // the entry of a needle file is this plus the first table's word of the kind
  std::uint32_t firstTachometerEntry = 0;         // the entry of a tachometer file, plus the second table's
  std::uint32_t firstPanelEntry = 0;              // the entries of the two panel files, plus the third and the fourth table's
  std::uint32_t needleHubTable = 0;               // the address of the table of pointer hubs: one row of four floats per kind (docs/formats/HUD.md 5)
  std::uint32_t commonEntry = 0;                  // the file every kind shares: a pack of font tables and picture sheets (HUD.md 4)
  // The two blocks are graphics-chip memory placements kept in the release row (D55, the open register-state debt).
  std::uint32_t panelBaseBlock = 0;               // the image-memory block the kind's panel files upload into (a sprite on it is cut from them)
  std::uint32_t commonBaseBlock = 0;              // the block the common file's race sheet uploads into
  std::uint32_t commonTextSection = 0;     // the section of the same file that uploads the text's glyphs and palette
  std::uint32_t commonRaceSheetSection = 0;       // its section of the sheet the race HUD's panels and digits are cut from
  std::uint32_t courseMapFirstEntry = 0;          // the course map's picture file of course c is this plus c (HUD.md 4)
  std::uint32_t courseMapCount = 0;               // how many courses have a map file (the entries after them are other files)
  std::uint32_t courseMapSection = 0;             // the section of that file that is the map (HUD.md 4)
  std::uint32_t mapMarkerRows = 0;                // the address of the table of the maps' marker rows (12 bytes each: two integers and a float, `map_marker_row.h`)
  std::uint32_t mapMarkerRowCount = 0;            // its rows (the maps the marker routine has a row for)
  std::uint32_t fontTextures = 0;                 // the text routine's tables (HUD.md): a row of 16 bytes per font (register, grid corner), ...
  std::uint32_t fontCellWidths = 0, fontCellHeights = 0, fontCellsPerRow = 0;   // ... a halfword per font slot each, ...
  std::uint32_t fontAdvances = 0;                 // ... and 0x60 bytes per slot
  std::uint32_t firstLapText = 0;                 // the first-lap sign's string (NUL-terminated ASCII, drawn by the text routine)
  std::uint32_t sectionText = 0, warningText = 0, countdownText = 0;   // the section sign's caption, the time sign's two lines (NUL-terminated ASCII)
  std::uint32_t raceInfoText = 0, raceInfoOtherText = 0;   // the strings of the line a sign shows before its timer reaches 0x78 ("RACE INFORMATION" for the first-lap sign, another for the others)
  std::uint32_t rivalNameText = 0;                // the rival's team name the lap and gain signs show (NUL-terminated ASCII; the game copies it to a buffer at boot)
  std::uint32_t rankLimitTable = 0;               // the table of the first-lap sign's rank (and the finish's voice limit, D66): words, `kRankTableEntries` of them
  std::uint32_t mapBaseBlock = 0;                 // the block that section uploads into (a sprite on it is cut from it)
  std::uint32_t commonGlyphSection = 0;           // the common file's section of the mesh text's glyph meshes (font 0; a pack of `kMeshGlyphs` meshes, HUD.md 6)
  std::uint32_t messageText = 0;                  // the message line's string (NUL-terminated ASCII, drawn by the mesh text routine)
  std::uint32_t commonAlphabetSection = 0;       // the common file's section that holds the alphabet font 0x12 (the two-player race's lap "/"): section 5
  std::uint32_t revBandTable = 0;                 // the two-player tachometer's red zones: 24 words by the car's class and variant (`0x2524E0`'s first table; its words 24 and 25 are immediates of the code)
  std::uint32_t fadeRamp = 0;                     // the fade's table: 20 words, the shape of every fade-in and fade-out of the signs and the message (`0x2583F0`)
  std::uint32_t signPanelRows = 0;                // the table of the panel behind a sign: 24 bytes a row (texture register, offset, cell corner and size: `hud_sign_panel.h`)
  std::uint32_t signPanelRow = 0;                 // the row `0x25B1B0` draws (it passes row 1)
  std::uint32_t commonSignPanelSection = 0;       // the section of the common file that is its picture (the packet `0x25B1B0` sends: the sixth after the race sheet, section 7)
  std::uint32_t timeUpText = 0;                   // the TIME UP banner's string (NUL-terminated ASCII, drawn by the mesh text routine; its scales are the three floats after the message line's)
  std::uint32_t messageScales = 0;                // three floats: the message's scale while it fades in, while it fades out and in between (the executable's order)
  std::uint32_t meshAdvances = 0;                 // the mesh text's advance, a float per character from the space, 0x5F a font
  std::uint32_t countdownConstants = 0;           // the start countdown's floats, `kCountdownConstants` of them in a row (`HudCountdown`: the ring's, the numeral's and the GO's)
  std::uint32_t goText = 0;                       // the string the countdown shows after its 1 (NUL-terminated ASCII, three spaces before the GO)
};

// Where a release keeps what lights a car (docs/behaviour/draw-select.md 4): the light file of course key k is the archive entry `courseFirstEntry + b`, b the byte at the executable
// address `courseTable` plus k, and the four floats that scale the tint are at `tintScale` (an address of the boot executable). Read at load, never stored in the program.
struct LightRelease {
  std::uint32_t courseFirstEntry = 0;
  std::uint32_t courseTable = 0;
  std::uint32_t courseKeys = 0;   // how many keys the table holds
  std::uint32_t tintScale = 0;
  std::uint32_t sunPoints = 0;
  std::uint32_t sunColours = 0;
};

// Where a release keeps the fog (docs/behaviour/draw-select.md 5). `courseMap` is the jump table of 0x21EA38 (one code address for each course key, each a stub that returns the
// number of the course's row); `rows` are the rows of the fog distances (`rowStride` bytes each) and `keyframeTable` the pointer of each row's keyframes (`keyframeStride` bytes each,
// the record before the first one is a sentinel). Read at load, never stored in the program.
struct FogRelease {
  std::uint32_t courseMap = 0;
  std::uint32_t courseKeys = 0;   // how many keys the jump table holds
  std::uint32_t rows = 0;
  std::uint32_t rowStride = 0;
  std::uint32_t rowCount = 0;
  std::uint32_t keyframeTable = 0;
  std::uint32_t keyframeStride = 0;
};

// Where a release keeps what the cars' reflections are made of (docs/formats/ENV_MAP.md 1): the archive file of a course key k is the entry `firstEntry` plus the signed byte at the
// executable address `entryTable` plus k (the loader's `0x22C358`), and the three pictures the file uploads are the ones the reflection routine's texture registers
// name (`skyTex0`, `stripTex0`: immediates of `0x226460` and `0x22C358`, and its word table). Read at load, never stored in the program.
inline constexpr std::size_t kReflectionStripEntries = 4;   // the entries of the word table at `0x2F5230`, indexed by the reflection mode (0 to `sim::kMaxReflectionMode`)
struct ReflectionRelease {
  std::uint32_t firstEntry = 0;
  std::uint32_t entryTable = 0;
  std::uint32_t courseKeys = 0;   // how many keys the table holds
  std::uint64_t skyTex0 = 0;      // the 8-bit sky picture (mode 2's base)
  // The word table at `0x2F5230` that `0x226460` indexes by the row's mode: entry 0 is zero (no strips), 1 the 4-bit strips of mode 1, 2 those of mode 2 (T4HH), 3 those of mode 3 (T4HL with the palette `0x2399`: the
  // low nibbles of the words mode 2 reads the high ones of).
  std::array<std::uint64_t, kReflectionStripEntries> stripTex0 = {};
  std::uint32_t modeTables = 0;   // the table of pointers (`0x2F5440`) to each surface word's rows of three words (start, end, mode: `0x226298`)
  std::uint32_t modeGroups = 0;   // how many pointers the table holds (the surface words 0 to 7)
  float modeTableEnd = 0;         // 4000.0: the end of the last row of every table
  // The menus' two maps (docs/formats/MENU_REFLECTION.md): the car select loads the files `menuCarEntry` and `menuEngineEntry` together (`0x274120(0x2E8, 2, ..)` in `0x2694D0`), registers the first for the cars (`0x22C430`) and
  // the second for the engines (`0x22C440`), and the environment pass reads either through the register `menuTex0` (block 0x1A80, 256 x 256, eight-bit, the palette at block 0x1E80): immediates of `0x2694D0`.
  // `menuAwardEntry` (playtest 4): the awards' map (trophies and medals), registered with `0x22C440` through the same register by the garage's award views and the results screens (`0x26C030` state 0xE).
  std::uint32_t menuCarEntry = 0;
  std::uint32_t menuEngineEntry = 0;
  std::uint32_t menuAwardEntry = 0;
  std::uint64_t menuTex0 = 0;
  // The status report's turntable sweep (docs/behaviour/menus/status_report.md, "The turntable sweep", docs/status/k8/playtest-4-menus3d.md 7): the alpha picture `turntableSweepEntry` (512 x 512, eight-bit, its palette black with alpha = index,
  // 0 to 97) the last 3D run of the turntable's car and engine samples through the register `turntableSweepTex0` (`0x222D08` writes the word `0x22C450` registers: block 0x1A80, TBW 8, the palette at block 0x1ED0).
  std::uint32_t turntableSweepEntry = 0;
  std::uint64_t turntableSweepTex0 = 0;
};

// Where a release keeps the smoke's pictures (docs/formats/SMOKE.md 1): one archive entry that is one chain, which the race sends to the chip's memory every frame before the
// particles are drawn, and the two texture registers the particle sprites name (`smokeMaskTex0`: the mask, `smokeLayerTex0`: the tint layers; immediates of `0x209978` and `0x2097C0`).
struct SmokeRelease {
  std::uint32_t entry = 0;
  std::uint64_t maskTex0 = 0;    // 4-bit, 32 wide and 64 high; the mask is its second half
  std::uint64_t layerTex0 = 0;   // 4-bit, 32 wide and 128 high; the layers are its second and third band of 32 rows
};

// Where the executable keeps where the course's props stand (docs/behaviour/course-draw-passes.md 9; the draw `0x221550` reads it): a table of one pointer for each course group (`groups`
// of them, the hub's word +0x18) at `listTable`, each to a list of record numbers (halfwords, ended by -1), and the records they number at `records`, `recordStride` bytes each: the
// kind (a word), the yaw (a float) and the place (three floats, the course's units). Read at load from the user's executable, never stored in the program.
struct PropsRelease {
  std::uint32_t listTable = 0;
  std::uint32_t groups = 0;
  std::uint32_t records = 0;
  std::uint32_t recordStride = 0;
};

// Where the executable keeps the floats the effects' picture reads (docs/behaviour/render-sparks.md 2): each is a word of the data section, `n` bytes below the global pointer (`loader.globalPointer - n`).
struct EffectsRelease {
  std::uint32_t sparkSidewaysDivisor = 0;   // the launch's divisor of the sideways and depth draws (65535)
  std::uint32_t sparkVerticalDivisor = 0;   // and of the vertical one (131070)
  std::uint32_t sparkVerticalOffset = 0;    // what the vertical draw is reduced by (0.3)
  std::uint32_t sparkGravity = 0;           // what a spark's velocity y grows by in a frame (0.09)
  std::uint32_t sparkVelocityFloor = 0;     // the lowest y velocity a secondary spark is launched with (-1.3)
  std::uint32_t referenceFocal = 0;         // the focal length the sparks' distance limits are given at (530)
};

// Where the executable keeps which camera-path file a race plays (docs/formats/CAMERA_PATH.md 1): a table of archive entry numbers, one word per (direction, course group, sub), read at load from
// the user's executable (`0x240FF0`). The entries it names are the `entryCount` files from `firstEntry` on; the table repeats some of them (a course without a file of its own plays another's).
struct CameraPathRelease {
  std::uint32_t selectorTable = 0;   // the address of the table: `2 * groups * subsPerGroup` words, the first direction's rows, then the other's
  std::uint32_t groups = 0;          // the course groups a row holds (a group past it is read as group 0)
  std::uint32_t subsPerGroup = 0;    // the subs a group holds (a sub past it is read as sub 0)
  std::uint32_t firstEntry = 0;      // the archive entries of the camera-path files: `entryCount` from here on
  std::uint32_t entryCount = 0;
};

// The archive entry of the Namco logo (docs/formats/LOGO.md): a literal of the logo's script step (`0x2B7810`), not a table. The words of the data section the logo screen reads (docs/behaviour/logo-screen.md 2):
// the four floats are `n` bytes below the global pointer, the letters' table is at an address (pairs of 16-bit x and y, one per letter).
struct LogoRelease {
  std::uint32_t entry = 0;
  std::uint32_t anchorY = 0;          // the scaling anchor's y (32736.0)
  std::uint32_t expansion = 0;        // the streaks' far end at the top of the swing (1.4)
  std::uint32_t partStartAngle = 0;   // a part's angle while it waits (-pi/4)
  std::uint32_t partSweepAngle = 0;   // the angle it turns through (-pi/2)
  std::uint32_t letterTable = 0;      // the address of the five letters' (x, y) pairs
  // The words of the model's scene (`0x220988` and `0x2B8820`; docs/behaviour/render-logo.md 4), `n` bytes below the global pointer like the four above.
  std::uint32_t cameraFocal = 0;      // the projection's focal length (554.256)
  std::uint32_t cameraYScale = 0;     // the projection's scale down the screen against across it (0.46)
};

struct TitleRelease {
  std::uint32_t spriteTable = 0;   // the address of the title's sprite table (0x2494C8's: four sprites of three 64-bit words)
  std::uint32_t spriteDelay = 0;   // the address of the four 16-bit counter values at which the sprites come in
  std::uint32_t artChain = 0;      // the address of the transfer tag that heads the run of packets holding the title's pictures (docs/behaviour/title-screen.md 3a)
};

// Where the executable keeps what the "Now Loading" screen reads (docs/behaviour/loading-screen.md 3): its picture as a run of packets like the title's, the table of the ten glyph pieces the picture is made of
// (`0x2443C0`'s: 32 bytes each), the curve a piece's size follows while it comes in (four rows of four floats, `0x244288`'s), and the three floats `0x245908` scales its layers by, `n` bytes below the global
// pointer. Read at load from the user's executable, never stored in the program.
struct LoadingRelease {
  std::uint32_t artChain = 0;     // the address of the transfer tag that heads the run holding the picture
  std::uint32_t pieceTable = 0;   // the address of the ten pieces
  std::uint32_t curve = 0;        // the address of the curve's 16 floats
  std::uint32_t scaleStep = 0;    // (gp-relative) the first layer's scale grows by this each step of its counter (1 / 300)
  std::uint32_t scaleBase = 0;    // (gp-relative) and starts at this (0.8)
  std::uint32_t growStep = 0;     // (gp-relative) the second layer's scale grows by this each step (1 / 300)
};

// Where the executable keeps what the demo selector reads (docs/behaviour/demo-selector.md 2): the table of sound ramp words, one word for each (course group, sub), 3 words (12 bytes) a group.
struct DemoRelease {
  std::uint32_t rampTable = 0;
  std::uint32_t rampGroups = 0;
};

// The archive entries of the sound banks (docs/formats/SOUND_BANK.md 1): `bankEntryCount` packs from `firstBankEntry` on.
struct SoundRelease {
  std::uint32_t firstBankEntry = 0;
  std::uint32_t bankEntryCount = 0;
  // The streams: `streamEntryCount` entries from `firstStreamEntry` on, of two channels but the two named (docs/formats/SOUND_STREAM.md 2). Observed on the disc; the game's own
  // rule for a stream's channels is K4's piece Q4.
  std::uint32_t firstStreamEntry = 0;
  std::uint32_t streamEntryCount = 0;
  std::array<std::uint32_t, 2> fourChannelStreams{};  // read through `streamChannels`

  // How many channels the stream in archive entry `entry` has: four for the two entries named, two for the rest. Not checked against `streamEntryCount`.
  std::uint32_t streamChannels(std::uint32_t entry) const;
  // The clips: single entries (`clipEntryCount` from `firstClipEntry` on) and two packs of clips (docs/formats/SOUND_STREAM.md 4).
  std::uint32_t firstClipEntry = 0;
  std::uint32_t clipEntryCount = 0;
  std::array<std::uint32_t, 2> clipPackEntries{};
  // The sound driver's reverb modes (docs/formats/SOUND_DRIVER.md): the driver's file in the disc root, its size, the file offsets of the table of work-area sizes (ten words) and of the ten
  // records, and the sizes the table holds (`readReverbModes` refuses a file whose table differs).
  std::string_view driverFile;
  std::uint32_t driverBytes = 0;
  std::uint32_t driverModeSizes = 0;
  std::uint32_t driverModeRecords = 0;
  std::array<std::uint32_t, 10> driverModeUnits{};
};

// Where a release keeps the scenery objects' data (docs/behaviour/scenery-objects.md 1, 3.4): the pack of course group g is the archive entry `firstPackEntry + g`; each group has four tables of
// events in the executable (`0x239300`'s choice: the hub's direction word zero or not, then the race's table or the replay's), and the words of the data section the objects' motion reads.
// Read at load from the user's executable, never stored in the program.
struct SceneryRelease {
  std::uint32_t firstPackEntry = 0;   // an archive entry number
  // For each course group (absolute addresses): the tables of events, in the order direction word zero (race, replay), direction word not zero (race, replay).
  std::array<std::array<std::uint32_t, 4>, 7> eventTables{};
  std::uint32_t sharedAngle = 0;   // (absolute) the address of the angle the rotating objects share (`0x333C1C`: its start value is the executable's)
  // (gp-relative) The floats of `0x23AFA8`, `n` bytes below the global pointer (`loader.globalPointer - n`): the motions' steps, and the copies of pi and 2 pi it keeps (the code reads a copy of its own at each use; the loader checks they are equal).
  std::uint32_t rotorStep = 0;     // 0.62831855
  std::uint32_t downStep = 0;      // 0.015707964: what the shared angle falls by for each object of the first rotating type
  std::uint32_t upStep = 0;        // 0.10471976: what it grows by for each object of the second
  std::uint32_t negativeHalfTurn = 0;   // -pi
  std::array<std::uint32_t, 5> halfTurn{};   // pi, the first is the one the keyframes' angles are scaled by
  std::array<std::uint32_t, 7> fullTurn{};   // 2 pi, the first is the one a keyframe angle above pi is lowered by
  // (absolute) The lamps and the beacon (spec 4): the first of the 22 consecutive floats `0x239B20` reads for the lamps' places and sizes (`sim::SceneryLampWord`), and the beacon's words of `0x23B7A0`
  // and `0x23BB80`.
  std::uint32_t lampWords = 0;
  std::uint32_t beaconStep = 0, beaconHalfTurn = 0, beaconX = 0, beaconZ = 0, beaconFullTurn = 0, beaconArm = 0, beaconFacing = 0;
  std::uint32_t beaconColour = 0;   // the beacon's colour record: four words (each below 256), red, green, blue and the disc's centre alpha (`0x302F30`: 255, 255, 255, 128)
  // (gp-relative) The first of the twelve consecutive floats the positional sound of the objects reads (`0x2A1CE0`, `0x2A1DA0`: `sim::ScenerySoundFactors`), `n` bytes below the global pointer (scenery-objects.md 7.2).
  std::uint32_t soundWords = 0;
};

// The executable's words that one 3D shot's character reads when the shot starts (`0x234300`, `0x235BA8`; docs/formats/CINEMATIC.md 5.3): the tables are release data (their addresses), which of them a shot takes is
// the code's (`assets::characterShotRule`). An address of 0 is "none".
struct CinematicCharacterShotWords {
  std::uint32_t hide = 0;        // 44 halfwords (`0x231E60` copies them to the parts' +0x82): 1 hides the part
  std::uint32_t hideLater = 0;   // the table `0x235BA8` copies once the shot's counter reaches the rule's tick
  std::uint32_t light = 0;       // 21 floats (`0x22D008`): three light directions, then four colour vectors
  std::uint32_t phases = 0;      // 16 words (`0x2321D8`): the morph phases' limits and sets
  std::array<std::uint32_t, 3> placement{};   // the three floats stored as the character's x, y and z (`0x1990`, `0x1994`, `0x1998`), 0 where the shot stores zero
};

// The words of the executable and the archive entries the opening cinematic reads (docs/formats/CINEMATIC.md 1 to 4): the two entries (literals of the loader `0x23DC98`, `0x380` and `0x381`), the script's
// stream of 16-bit words, and for each of the four views the pad word's bits 0x4 and 0x8 cycle through (the word `0x333BF0`, docs/formats/CINEMATIC.md 5.2) the two tables of 40 pointers, to the depth-of-field record and to the grade record of each shot.
struct CinematicRelease {
  std::uint32_t cityEntry = 0;       // the pack of the city: the node table, the ten scene models and their skies (CINEMATIC.md 3)
  std::uint32_t characterEntry = 0;  // the pack of the cameras, the character, the cards and the banner (CINEMATIC.md 4)
  std::uint32_t script = 0;          // the address of the script (CINEMATIC.md 2)
  std::array<std::uint32_t, 4> dofTables{};    // the address of the 40 pointers to a shot's depth-of-field record, one table for each view
  std::array<std::uint32_t, 4> gradeTables{};  // ... and to its grade record
  std::uint32_t fogColour = 0;          // the address of the three words (red, green, blue, each 0 to 255) the scene draw `0x23E668` copies into the fog colour (`0x1DE0880`); its distances are the literals 4000 and 50000
  std::uint32_t projectionXScale = 0;   // the address of the cinematic's projection x scale (0.8; `0x23E720` copies the word to the projection)
  std::uint32_t projectionYScale = 0;   // ... and its y scale (0.368)
  std::uint32_t ringAngleScale = 0;     // shot 37's rings (`0x245AF8`): the float an angle seed is scaled by (0.000374), the offset added to a random y (0.8 * 2^30) and the flash's angle step (pi / 60), three consecutive words
  std::uint32_t ringOffsetY = 0;
  std::uint32_t ringFlashStep = 0;
  std::uint32_t ringProjectionY = 0;    // the y scale (0.46) `0x245AF8` hands the projection builder `0x2CAA08`
  std::uint32_t flareLight = 0;         // shot 2's flare (`0x23C078`): the three floats of the light's direction (400.3, -800.3, -646.1)
  std::uint32_t flareColours = 0;       // the table of 16-bit colours its 13 pictures are drawn with (the code copies 64 bytes here, a literal of its own, then `flareColoursTail`)
  std::uint32_t flareColoursTail = 0;   // 18 more bytes
  std::uint32_t flareTextures = 0;      // 12 of its 13 texture registers (the thirteenth is a literal of the code)
  std::uint32_t particleWords = 0;      // the particle system's six consecutive floats (`0x2A2EF0`, `0x2A3920`: 530, -1.3, 0.09, 65,535, 131,070, 0.3)
  std::uint32_t cardWords = 0;          // the five cards' animations (`0x2456C8`, docs/behaviour/cinematic.md 4.6): the floats `0x333280` to `0x33332F` their code reads (1 / 700, the grid's steps, the scales of the pictures), 44 words
  std::uint32_t cardScaleTable = 0;     // `0x244288`'s four blocks of four floats (64 bytes)
  std::uint32_t cardTables = 0;         // the pictures' tables of the five cards (32 bytes a picture, the grids' constants between them): `cardTablesBytes` from here
  std::uint32_t cardTablesBytes = 0;
  std::uint32_t characterPartModes = 0;   // the table of 44 halfwords `0x233780` copies: each part's draw mode 0 to 4 (CINEMATIC.md 7.1.4)
  std::array<CinematicCharacterShotWords, 40> characterShots{};   // for each shot number, the words its character reads (CINEMATIC.md 5.3)
};

// The addresses of the small tables the menus' kit and screens read (`assets/menu/menu_tables.h`), in the executable's image.
struct MenuTableRelease {
  std::uint32_t gauge = 0;          // 20 words: the gauge's steps
  std::uint32_t gaugeDivider = 0;   // the float the eased gauge divides by
  std::uint32_t hintSprites = 0;    // two rows of nine words: the button-hint strip's sprite ids
  std::uint32_t glyphAdvance = 0;   // 95 floats a font: the 3D letters' advances (the profile strip uses font 0)
  std::uint32_t profileScale = 0;   // the 3D letters' scale float
  std::uint32_t textAdvance = 0;    // 0x60 bytes a font (font % 12), by character
  std::uint32_t textNarrow = 0;     // a halfword a font: a character's width in the narrow mode
  std::uint32_t keyboard = 0;       // the name entry's grid: 8 rows of 14 characters
  std::uint32_t defaultTeam = 0;    // the names a fresh entry shows
  std::uint32_t defaultDriver = 0;
  std::uint32_t presets = 0;        // the four team colour presets, 12 bytes each
  std::uint32_t carTable = 0;       // the status report's car rows (12 bytes: model, paint, voice entry as halfwords)
  std::uint32_t spinner = 0;        // the four characters of the report's waiting text
};

// What the opening of New Entry (screen 0x11, docs/formats/MENU_INTRO.md) reads: the archive entry of its picture pack (`0x23F090` state 1 polls `0x2937C0` for it).
struct IntroRelease {
  std::uint32_t pictureEntry = 0;
  // The layer writers' sprite tables (docs/formats/MENU_INTRO.md 3): `0x24AFB8`'s 18 records of 0x30 bytes, `0x24B5B0`'s 8 of 0x18 and its three of 0x20, `0x24BB88`'s five of 0x20 and the one `0x24B2E0` draws.
  std::uint32_t growTable = 0, pairTable = 0, labelTable = 0, panelTable = 0, cornerRecord = 0;
  std::uint32_t travelFrom = 0, travelTo = 0;   // two vectors of four words: where the four marks of `0x24B5B0` start and end
  std::uint32_t steps = 0;                      // five floats: 1/15, pi/100, -pi/2, 1/120, 1/80 (the layer writers' constants, gp-relative and absolute)
};

// What the ending (the attract list's handlers 0x60003 and 0x60004, docs/status/k8/ending.md) reads: the archive entry of its pack (`0x237D78` state 1 polls `0x2937C0` for it) and the table of its picture
// records (`0x237ED8`: pointers to records of eight longs, field 4 the pack's section, the last with a negative field 1).
struct EndingRelease {
  std::uint32_t packEntry = 0;
  std::uint32_t pictureTable = 0;
  // The title cards' data (`0x247100`, docs/status/k8/ending.md 5b): the table of 16 records of 0x28 bytes (15 cards and the second card's letters, `0x246A58`'s record) and the two sprite records of the first card
  // (`0x2460D0`: 0x20 bytes each, the strip the way `0x24B248` reads it).
  std::uint32_t cardTable = 0, cardStrips = 0;
  // The crew line's three pieces (`0x246660` copies 60 bytes from here: 20 bytes each, the texel corners then six halfwords).
  std::uint32_t crewPieces = 0;
  // The two texture words the code builds 16 bits at a time (`lui`, `ori`, `dsll`, `ori`, `dsll`, `ori`: the crew strip's in `0x246660`, the ticker's in `0x246C88`), read off those instructions
  // (`CodeConstants::readWide`), as the executable holds no table of them.
  CodeConstant crewTexture, tickerTexture;
};

// Where a release keeps what the new-record initialiser `0x27A3E8` reads (docs/status/k8/c3.md): the function's place, length and hash (an executable that is not this release's is refused before a value is read), the
// tables it copies from, and the code words of its value constants. `career::initialise_slot` is the function's logic; `assets::readRecordInitialiserSource` fills its data from here. Read at load, never stored.
struct RecordInitialiserRelease {
  std::uint32_t function = 0;
  std::uint32_t instructions = 0;   // up to and including the padding word after the return's delay slot
  std::uint64_t hash = 0;           // FNV-1a 64 of the function's bytes
  std::uint32_t names = 0;          // 0x51 bytes of the table of default names
  std::uint32_t emptyText = 0;      // the strings
  std::array<std::uint32_t, 3> classTags{};
  std::uint32_t colourPresets = 0;  // 36 bytes
  std::uint32_t gpRoundA = 0, gpRoundB = 0;     // 4 words each
  std::uint32_t gpCourseA = 0, gpCourseB = 0;   // 7 words each
  std::array<std::uint32_t, 3> taLap{}, taTotal{};   // [difficulty]: 42 words (3 classes of 14)
  std::array<std::uint32_t, 3> taSectors{};          // [difficulty]: 126 words
  std::uint32_t mode1A = 0, mode1B = 0;              // 15 words each (3 difficulties of 5)
  // The value constants, in the order of `core::RecordInitialiserValues`.
  CodeConstant listUnlockLevel, pointsToUnlock, newCarNotice;
  std::array<CodeConstant, 4> carState{};
  CodeConstant lapRankStep, totalRankStep, mode1Step, mode1LapStart, mode1TotalStart;
  std::array<CodeConstant, 3> auxSector{};
  CodeConstant trialStart, trialStep, trialExtStart, trialExtStep, trialExtMultiplier, mode5BestLap, mode5BestTotal;
};

// What the race-side screens (the pause `0x25CCC0` and its helpers, K8 R6; docs/formats/MENU_ART.md 11) read as data besides the table `HudRelease::signPanelRows` (`0x25B868` and `0x25B028` draw its rows).
struct MenuRaceRelease {
  std::uint32_t spriteCount = 0;          // the rows of `HudRelease::signPanelRows` (the next record is not one: its register word is a list's)
  std::uint64_t sheetRegister = 0;        // the texture register the scrolling text `0x25B2F8` and the digits `0x25B588` write as an immediate
  std::int16_t sheetWidth = 0, sheetHeight = 0;   // the rectangle from that register's corner that holds both routines' cells (the glyph grid and the digits)
  std::uint32_t glyphAdvances = 0;        // `0x25B2F8`'s advance of each glyph (s32)
  std::uint32_t glyphCount = 0;
  std::uint32_t ringCosines = 0;          // `0x25FFF0`'s table: one s16 cosine a degree, 4.12 fixed point
  std::uint32_t ringSteps = 0;
  std::uint32_t letterSqueeze = 0;        // the flat glyph draw's y factor (`0x2589B8`, gp - 0x725C), a float: the race's 3D letters' own copy of the word
  std::uint32_t boxRow = 0;               // K8 R7: the row of the HUD's sprite table (`HudRelease::spriteTable`) the box `0x252CC0` draws on the race-side pages (the immediate of its callers `0x26A990` and `0x25E5E0`: the title over the class line)
  // K8 results scenes: the other rows of that table the results pages' boxes draw (`0x252CC0(0x10B, ..)`: "SORRY, YOU LOSE" of a lost Duel, at `0x26D534`, `0x2728C0`; `0x252CC0(0x10C, ..)`: the award pages' box), whose
  // picture is in the common file's packet that closes their batch (`0x21F980` with `0x1E30AE8`). 0: none.
  std::array<std::uint32_t, 2> resultBoxRows{};
  // K8 R7: the race's course files (the loader's state 4, the table `0x309D48`: entry `first + course`), the section of each that `0x277860`'s send uploads (`0x1E30798[course + 7]`), and the menus' sprite it shows
  // (`sprite + course % 7`, the course picture of the results page).
  std::uint32_t courseFileFirst = 0, courseFileCount = 0, courseFileSection = 0, courseSprite = 0;
  std::uint32_t courseNameSection = 0, courseNameSprite = 0;   // results heading in the same file
  std::uint32_t boxPlateFirst = 0, boxPlateCount = 0;
  // K8 R7: the race's text file (the loader's state 7: entry `first + race mode`, installed as the layout block by `0x250848`): the information line's texts on the race-side pages.
  std::uint32_t textFileFirst = 0, textFileCount = 0;
  // K8 R7: the information line's glyph sheet the race's loader loads (state 6) and the line sends (`*(gp - 0x5668)`): one of the menus' own sources.
  std::uint32_t infoSheetEntry = 0;   // K8 R7: the title plates the race's loader `0x25AA78` (state 5) loads into that row, one entry a race: `first + difficulty * 5 + class` in a Grand Prix, `first + 0x10..0x17` in the other modes
  // K8 music player: the race's loader in its state 8, for the player's preview only (hub mode 8 with +0xC = 1), loads `count` entries from `firstFile` into the slots `firstSlot` on of the packet writer's table
  // `0x1E30670` (`0x1E30690`...); the player's overlay sends them with `0x258350(slot)`. The rows `firstRow` to `firstRow + rowCount - 1` of the HUD's sprite table are the overlay's boxes and tiles
  // (`0x252CC0`, `0x2A5B54` and `0x2A4C9C`), whose pictures are in those files. 0 counts: none.
  struct PlayerFiles {
    std::uint32_t firstFile = 0, firstSlot = 0, count = 0;
    std::uint32_t firstRow = 0, rowCount = 0;
  };
  PlayerFiles playerFiles{};
};

// Where a release keeps the constants of the menus' 3D scenes (K8 R1 to playtest 4; host `readMenuSceneLook`): the light sets' floats and the models' scales the scene functions load.
struct MenuSceneRelease {
  std::uint32_t carLight = 0;             // `0x266650`'s seven floats (the list car's set)
  std::uint32_t reflectionLight = 0;      // `0x266730`'s six floats (its reflection's set)
  std::uint32_t engineLight = 0;          // `0x266810`'s seven floats (the car select's engines' set)
  std::uint32_t engineScaleTwo = 0;       // `0x266F40`'s scale when two engines show and the class is above 11 (gp - 0x706C)
  std::uint32_t engineScaleOne = 0;       // its scale otherwise (gp - 0x7068)
  std::uint32_t garageEngineScale = 0;    // the garage's engine view's scale (`0x27C6F0` case 0x10)
  std::uint32_t garageTrophyScale = 0;    // its trophy view's (case 0x12)
  std::uint32_t garageMedalScale = 0;     // its medal view's (case 0x13)
  std::uint32_t awardLightGrey = 0;       // `0x2668F0`'s two loaded words (the awards' set): light 2's colour and the ambient ...
  std::uint32_t awardLightDim = 0;        // ... and light 1's colour
  std::uint32_t turntableLightWords = 0;  // `0x27E738`'s five loaded words (the turntable's set)
  std::uint32_t sceneLightWords = 0;      // K8 U5: `0x25A950`'s eight loaded words (gp - 0x7238 on: the menus' scene set-up's set, which lights the factory's car)
  // The main menu's figure (the viewer `0x2360A0` / `0x2364F0`, docs/formats/MENU_FIGURE_PACK.md): the pack the menus' loader keeps at gp - 0x5660 (`0x24C838` case 0x12), the four offset floats its
  // set-up cases load from `0x3330DC` on (the others are immediates of the code) and the two scales it multiplies the offset by (`0x3330EC` -1.6 for y and z, `0x3330F0` +1.6 for x).
  std::uint32_t figureEntry = 0;
  std::uint32_t figureOffsets = 0;
  std::uint32_t figureScales = 0;
  std::uint32_t figureProjection = 0;   // the projection's x and y scales `0x22CB88` passes (gp - 0x76F0, gp - 0x76EC: 0.8 and 0.368, the cinematic's)
  // D2009: the VS car page's camera rows (`0x314330`, 0x20 bytes a car for the rows below 0x17, and the shared row `0x314610` after them: `vsCameraRowCount` 24 in all; assets/vs_camera_rows.h).
  std::uint32_t vsCameraRows = 0, vsCameraRowCount = 0;
};

// Where a release keeps what the menus read as data (docs/formats/MENU_ART.md). The fonts are the HUD's tables (`HudRelease::font*`: one text routine, `0x250458`); the menus add the sprite table of their own,
// the entry of the colour table, the layout and the 3D letters' entries and the range their strings lie in. Read at load from the user's executable and disc, never stored in the program.
struct MenuRelease {
  std::uint32_t spriteTable = 0;     // the menus' sprite table (`0x24C0D8`'s): `spriteCount` records of 24 bytes, the HUD's record type
  std::uint32_t spriteCount = 0;     // the records before the loader's lists begin (the next word after the last record)
  std::uint32_t colourEntry = 0;     // the archive entry the colour fetch `0x258048` reads (loaded by `0x257E28`; its address plus `colourOffset` is the word `0x334BBC`)
  std::uint32_t colourOffset = 0;    // the table's place in that entry's bytes
  std::uint32_t layoutEntry = 0;     // the screens' layout and animation blocks (`0x24C838` state 0xE)
  std::array<std::uint32_t, 7> pictureEntries{};  // the loader's picture uploads, each one chain of packets (states 1 to 3, 7 to 9 of `0x24C838`, `0x25AA78`), in its order
  std::array<std::array<std::uint32_t, 2>, 9> screenLoads{};   // the picture files the screens ask `0x274120` for, as (first entry, how many): a source of each that is a chain or has chains in its sections
  // The picture files a load only reads: a screen that keeps their addresses for a later page sends them to the chip there (the options menu loads the nine controller-page files, entries 799 to 807, at its entry
  // and copies their addresses to `0x1E306C0`, D1673; `0x274120` only reads: decompile). (first entry, how many) and the screens (group << 16 | screen) whose pages send them; the files are counted
  // resident only while one of those pages runs (observed: W2-W4 stock frames show 800-807 at pages 6, 7, 9 and 0xA and not at 5 or 8; so at the sound page the channel icons are entry 799's ring, not entry 802's "B").
  std::array<std::uint32_t, 2> deferredSend{};
  std::array<std::uint32_t, 4> deferredSendScreens{};   // controller 1 and 2 setup (6, 7), the screen position page (9) and brightness (0xA) show pictures of those files; the options menu (5) and the sound page (8) show none (observed against the stock frames of W2 to W4)
  // The packet writer `0x258350(n)` sends one of those files again (`0x21F980` over the table `0x1E30670`: slot 0x14 is the first file's address, the options' copy at `0x1E306C0`): file `firstFile + n - firstSlot`
  // for the `count` slots from `firstSlot`.
  // A page that sends a file puts its pictures in the chip last, so of a cell that several files write the sent file's wins: brightness (0xA) sends slot 0x14 (entry 799) and shows 799's bars `0x32`, `0x33`, not
  // entry 800's (D1679, the oracle's frame t-1800 of W2); the controller pages send slot 0x17 for the pad's picture and then slot 0x14, in that order. What a page sent stays until the screen loads again (the chip keeps it).
  struct SendTable {
    std::uint32_t firstFile = 0, firstSlot = 0, count = 0;
  };
  SendTable sendTable{};
  // The loads whose files the slots then name (their first entries): two screens copy their load's nine addresses (`0x1E308C8`) over `0x1E306C0`, the options menu (799, D1673) and the VS menu's entry
  // (`0x24F334` state 1, `0x274120(0x377, 9, 2)`); the copy of the later load still in memory holds. `sendTable.firstFile` is the slots' file while neither is.
  std::array<std::uint32_t, 2> sendLoads{};
  // The VS menu's heap mark: the entry's load (`0x274120(0x377, 9, 2)`) lies under the mark the menu keeps (`0x335004`, copied to `0x1E49820` by the car page `0x2B4458`), and the car page's own load
  // (`0x274120(0x2E8, 1, 2)`) goes above it, the mark put back when the page leaves: that load leaves the entry's files in memory. Any other load into the heap replaces both (D2009).
  struct HeapMarkLoad {
    std::uint32_t heap = 0, first = 0, count = 0;   // the load kept under the mark
    std::uint32_t aboveFirst = 0, aboveCount = 0;   // the load that goes above it
  };
  HeapMarkLoad vsHeapMark{};
  std::uint32_t backdropEntry = 0;   // the 24 per-screen pictures, a chain in each section (`0x24C838` state 0xB)
  std::uint32_t fontMeshEntry = 0;   // the pack `0x24C838` state 0xC loads (three small tables and 13 relocated sections); not the 3D letters' meshes, which are `letterFirstEntry`'s (MENU_LETTERS.md 1)
  std::array<std::uint32_t, 2> blockEntries{};    // the two more relocated tables of the layout (`0x24C838` state 5: lists `0x306C00`)
  std::uint32_t latticeTextureCode = 0;   // the six instructions of `0x275AA8` that build the lattice's texture register (`lui`, `ori`, `dsll 16`, `ori`, `dsll 16`, `ori`)
  std::uint32_t latticeConstants = 0;     // the word of the lattice texture's second coordinate step (0.6)
  std::uint32_t stringsFirst = 0;    // the executable's text lies from here ...
  std::uint32_t stringsEnd = 0;      // ... to here (`.rodata`'s strings the menus draw)
  // The 3D letters' glyph meshes (docs/formats/MENU_LETTERS.md 1): `0x24C838` state 6 loads `letterEntryCount` entries from `letterFirstEntry` (`0x274120(0x1FF, 3, 1)`) and stores them as the mesh
  // packs of the fonts 0, 2 and 3 (`0x1E30B08`, `0x1E30B10`, `0x1E30B14`). Their advances are `HudRelease::meshAdvances` (one routine, `0x259420`, draws both).
  std::uint32_t letterFirstEntry = 0;
  std::uint32_t letterEntryCount = 0;
  // The sprite the mode pictures are drawn by (`0x24C0D8(0x2A, 0, 0x70, ...)` after `0x274428` has decoded the item's picture into the texture buffer, docs/formats/MENU_ART.md 10): its picture is made at run
  // time, so none of the loader's sources is its picture. The pictures are in the entry `fontMeshEntry` names.
  std::uint32_t modePictureSprite = 0;
  // The sprite the class and round screen draws its words with ("Round 1" and the like: `0x24C0D8(0x1E, ...)` after the game has shifted the sprite's frame by n cells in the record in memory): the call's
  // `extra[0]` is the shift in pixels, so the picture needed is a strip of `shiftedSpriteCells` cells from the sprite's own.
  std::uint32_t shiftedSprite = 0;
  std::uint32_t shiftedSpriteCells = 0;
  // The sprites the class and round screen draws a cell of with `0x24C208(sprite, x, y, column, row, ...)`: the class name plates (sprite 0x20, a row a class) and the course name plates (0x1F, a row a course).
  // Their picture is the column of cells from the sprite's own, at most `rows` cells down, as many as the source writes in a run (K8 U6).
  struct CellColumn {
    std::uint32_t sprite = 0;
    std::uint32_t rows = 0;
  };
  std::array<CellColumn, 2> cellColumns{};
  // The course card's 3D scenes (K8 U6, `0x27DA68` state 0): the table of 8-byte rows (entry, -1) indexed by course + 7 * reverse that names each scene's file.
  std::uint32_t courseCardTable = 0;
  std::uint32_t courseCardEyeDrop = 0;    // the float `0x27E0B8` lowers the camera by below its path point
  std::uint32_t courseCardFarLimit = 0;   // the float `0x259098` drops a strip beyond (the chip's z)
  std::uint32_t courseCardRouteFarLimit = 0;   // the float (gp - 0x7258) beyond which `0x258D08` sets ADC on a route corner
  std::uint32_t courseNameLayoutEntry = 0;     // the archive entry of the course card's name letters' places (`0x33506C`, read by `0x2B6088`: 0x100 bytes a name, 16 a letter)
  MenuTableRelease tables;
  IntroRelease intro;
  MenuRaceRelease race;
  MenuSceneRelease scene;
  EndingRelease ending;
};

struct ReleaseInfo {
  std::string_view name;
  std::string_view bootExecutable;       // as the BOOT2 line of SYSTEM.CNF names it
  std::string_view archive;              // the archive file of the disc root
  std::uint32_t archiveTableOffset = 0;  // file offset of the archive's table in the executable
  std::uint32_t archiveEntryCount = 0;   // entries before the end marker
  GeometryRelease geometry;
  LoaderRelease loader;
  EntryNumbers entries;
  CarPaintRelease paint;
  WheelFacingRelease wheelFacing;
  CarExtraRelease carExtra;
  HudRelease hud;
  LightRelease light;
  FogRelease fog;
  ReflectionRelease reflection;
  PropsRelease props;
  SmokeRelease smoke;
  EffectsRelease effects;
  CameraPathRelease cameraPath;
  LogoRelease logo;
  TitleRelease title;
  LoadingRelease loading;
  DemoRelease demo;
  SoundRelease sound;
  SceneryRelease scenery;
  CinematicRelease cinematic;
  MenuRelease menu;
  RecordInitialiserRelease recordInitialiser;
};

std::span<const ReleaseInfo> knownReleases();

// The key of a course, as the game's tables number them (the light's and the fog's): `group * coursesPerGroup + sub`. Not checked: `courseIndexOf` says whether a pair is a course.
std::uint32_t courseKeyOf(const ReleaseInfo& release, std::int32_t group, std::int32_t sub);

// The place in `release.geometry.courseEntries` of the course the hub's group and sub name (key `group * coursesPerGroup + sub`). Fails for a pair no course file the game reads.
core::Outcome<std::size_t> courseIndexOf(const ReleaseInfo& release, std::int32_t group, std::int32_t sub);

// The executable's name in the text of SYSTEM.CNF: "BOOT2 = cdrom0:\SLUS_200.02;1" gives "SLUS_200.02".
core::Outcome<std::string> parseBootExecutable(std::string_view systemConfig);

// The release whose boot executable `systemConfig` names. Fails by name for an executable no row knows.
core::Outcome<const ReleaseInfo*> identifyRelease(std::string_view systemConfig);

// Reads SYSTEM.CNF from the root of `files` and identifies the release.
core::Outcome<const ReleaseInfo*> identifyRelease(FileSystem& files);

}  // namespace kamata::assets
