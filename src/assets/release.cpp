#include "assets/release.h"

#include <algorithm>
#include <array>
#include <string>

#include "assets/path.h"

namespace kamata::assets {
namespace {

// The table's place in the executable is [verified] for the US release only (docs/formats/R5_ALL.md); the other regions' rows
// are added when their executables have been read.
constexpr std::uint64_t kLargestSystemConfig = 64 * 1024;

// The 15 courses the loader can load: entries 41 + key for the keys the executable's course table names (the entries 46, 52, 54,
// 56, 59 and 61 are never read; k2-oracle-dumps.md, 2).
constexpr std::array<std::uint16_t, 15> kUsCourseEntries = {41, 42, 43, 44, 45, 47, 48, 49, 50, 51, 53, 55, 57, 58, 60};

// The words the character's shots read (`0x234300`'s cases; CINEMATIC.md 5.3), by shot number. Shot 35 stores its y as zero.
constexpr std::array<CinematicCharacterShotWords, 40> kUsCharacterShots = {{
    {},  // 0
    {},  // 1
    {0x2F89C8, 0x2F8810, 0x2F8A20, 0, {0x333008, 0x33300C, 0x333010}},  // 2
    {0x2F87B8, 0, 0x2F8A78, 0x2F8560, {0x333014, 0x333018, 0x33301C}},  // 3
    {0x2F8918, 0x2F88C0, 0x2F8AD0, 0, {0x333020, 0x333024, 0x333028}},  // 4
    {0x2F87B8, 0, 0x2F8B28, 0x2F85A0, {0x33302C, 0x333030, 0x333034}},  // 5
    {},  // 6
    {},  // 7
    {0x2F87B8, 0, 0x2F8B80, 0x2F85E0, {0x333038, 0x33303C, 0x333040}},  // 8
    {},  // 9
    {},  // 10
    {},  // 11
    {0x2F87B8, 0, 0x2F8BD8, 0x2F8620, {0x333044, 0x333048, 0x33304C}},  // 12
    {},  // 13
    {0x2F8810, 0, 0x2F8C30, 0, {0x333050, 0x333054, 0x333058}},  // 14
    {},  // 15
    {},  // 16
    {0x2F8918, 0, 0x2F8C88, 0, {0x33305C, 0x333060, 0x333064}},  // 17
    {0x2F87B8, 0, 0x2F8CE0, 0x2F8660, {0x333068, 0x33306C, 0x333070}},  // 18
    {0x2F8810, 0, 0x2F8D38, 0, {0x333074, 0x333078, 0x33307C}},  // 19
    {},  // 20
    {},  // 21
    {},  // 22
    {0x2F87B8, 0, 0x2F8D90, 0, {0x333080, 0x333084, 0x333088}},  // 23
    {},  // 24
    {},  // 25
    {},  // 26
    {},  // 27
    {},  // 28
    {0x2F87B8, 0, 0x2F8DE8, 0, {0x33308C, 0x333090, 0x333094}},  // 29
    {0x2F8810, 0, 0x2F8E40, 0, {0x333098, 0x33309C, 0x3330A0}},  // 30
    {0x2F8868, 0, 0x2F8E98, 0x2F86A0, {0x3330A4, 0x3330A8, 0x3330AC}},  // 31
    {},  // 32
    {},  // 33
    {0x2F8918, 0, 0x2F8EF0, 0, {0x3330B0, 0x3330B4, 0x3330B8}},  // 34
    {0x2F8970, 0, 0x2F8F48, 0x2F86E0, {0x3330BC, 0, 0x3330C0}},  // 35
    {},  // 36
    {0x2F87B8, 0, 0x2F8FA0, 0x2F8720, {0x3330C4, 0x3330C8, 0x3330CC}},  // 37
    {0x2F8810, 0, 0x2F8FF8, 0, {0x3330D0, 0x3330D4, 0x3330D8}},  // 38
    {},  // 39
}};

constexpr std::array<ReleaseInfo, 1> kReleases = {{
    {.name = "Ridge Racer V (USA), SLUS-20002", .bootExecutable = "SLUS_200.02", .archive = "R5.ALL", .archiveTableOffset = 0x10D258, .archiveEntryCount = 1135,
     .geometry = {.courseEntries = kUsCourseEntries, .firstCarEntry = 269, .entriesPerCar = 10, .carModels = 18, .firstPropsEntry = 495,
                  .carLodTableOffset = 0x134B98, .redrawTextureCodeOffset = 0x1CD68, .cinematicRedrawTextureCodeOffset = 0x3FEA4},
     .loader = {.globalPointer = 0x33A670, .timeStepSourceBelowGlobalPointer = 0x79A0, .positionScale = 16.0f},
     .entries = {.courseFileFirst = 41, .coursesPerGroup = 3, .coursePackFirst = 253, .courseTablesFirst = 246, .courseFlagsFirst = 1089, .lineUpFirst = 0xD4, .raceTimeLimit = 0xF4, .trialTimeLimit = 0xF5, .menuEngineFirst = 0x21E, .menuAwardFirst = 0x280, .turntableEngineFirst = 0x24A, .turntableCarPathFirst = 0x346, .turntableEnginePathFirst = 0x35B, .turntableCarPaths = 21, .turntableEnginePaths = 22},
     .paint = {.glyphSourceTable = 0x2F8480, .glyphQuadwordTable = 0x2F84A0, .rampOrderTable = 0x31EA48},
     .wheelFacing = {.pointTable = 0x2F5570},
     .carExtra = {.hingeTable = 0x2F5500, .angleTable = 0x332F30},
     .hud = {.spriteTable = 0x307450, .spriteCount = 290, .kindTables = {0x32B410, 0x32B480, 0x32B4F0, 0x32B560}, .kindTail = {{{-1, -1}, {7, 8}, {0x1E, 0x20}, {0x1F, 0x21}}},
             .firstNeedleEntry = 683, .firstTachometerEntry = 694, .firstPanelEntry = 704, .needleHubTable = 0x308F80, .commonEntry = 524, .panelBaseBlock = 0x1AD0, .commonBaseBlock = 0x1A80, .commonTextSection = 3, .commonRaceSheetSection = 2, .courseMapFirstEntry = 674, .courseMapCount = 8, .courseMapSection = 0, .mapMarkerRows = 0x32B810, .mapMarkerRowCount = 7, .fontTextures = 0x306C20, .fontCellWidths = 0x3072D0, .fontCellHeights = 0x3072F0, .fontCellsPerRow = 0x307310, .fontAdvances = 0x306D90, .firstLapText = 0x32B970, .sectionText = 0x32B8E8, .warningText = 0x32B948, .countdownText = 0x32B958, .raceInfoText = 0x32B980, .raceInfoOtherText = 0x32B998, .rivalNameText = 0x32E6F8, .rankLimitTable = 0x3054B8, .mapBaseBlock = 0x1AA8, .commonGlyphSection = 0, .messageText = 0x32B9D8, .commonAlphabetSection = 5, .revBandTable = 0x32B6B8, .fadeRamp = 0x32B9F8, .signPanelRows = 0x309A18, .signPanelRow = 1, .commonSignPanelSection = 7, .timeUpText = 0x32B9E8, .messageScales = 0x3333CC, .meshAdvances = 0x309130, .countdownConstants = 0x3333E4, .goText = 0x333D70},
     .light = {.courseFirstEntry = 0x1C1, .courseTable = 0x2F57B0, .courseKeys = 21, .tintScale = 0x2F57D0, .sunPoints = 0x2F57E0, .sunColours = 0x2F5800},
     .fog = {.courseMap = 0x31E850, .courseKeys = 20, .rows = 0x2F4170, .rowStride = 0x24, .rowCount = 15, .keyframeTable = 0x2F4390, .keyframeStride = 0x40},
     .reflection = {.firstEntry = 261, .entryTable = 0x2F84A8, .courseKeys = 21, .skyTex0 = 0x20047385DDB09180, .stripTex0 = {0, 0x20047365DEC09380, 0x20047345E2C11080, 0x20047325E2411080}, .modeTables = 0x2F5440, .modeGroups = 8, .modeTableEnd = 4000.0f,
                    .menuCarEntry = 744, .menuEngineEntry = 745, .menuAwardEntry = 748, .menuTex0 = 0x2003D00621311A80,
                    .turntableSweepEntry = 747, .turntableSweepTex0 = 0x2003DA0E65321A80},
     .props = {.listTable = 0x2F51D0, .groups = 7, .records = 0x2F43E8, .recordStride = 0x14},
     .smoke = {.entry = 260, .maskTex0 = 0x3DC0595409A80, .layerTex0 = 0x103DC25D5409A80},
     .effects = {.sparkSidewaysDivisor = 0x6CA0, .sparkVerticalDivisor = 0x6C9C, .sparkVerticalOffset = 0x6C98, .sparkGravity = 0x6CA4, .sparkVelocityFloor = 0x6CA8, .referenceFocal = 0x6CAC},
     .cameraPath = {.selectorTable = 0x303410, .groups = 7, .subsPerGroup = 3, .firstEntry = 464, .entryCount = 30},
     .logo = {.entry = 1132, .anchorY = 0x6C1C, .expansion = 0x6C18, .partStartAngle = 0x6C0C, .partSweepAngle = 0x6BFC, .letterTable = 0x3147E0, .cameraFocal = 0x7798, .cameraYScale = 0x7794},
     .title = {.spriteTable = 0x32A700, .spriteDelay = 0x333C50, .artChain = 0x3230C0},
     .loading = {.artChain = 0x31F360, .pieceTable = 0x3040D8, .curve = 0x321460, .scaleStep = 0x734C, .scaleBase = 0x7348, .growStep = 0x7344},
     .demo = {.rampTable = 0x2F28D0, .rampGroups = 8},
     .sound = {.firstBankEntry = 909, .bankEntryCount = 180, .firstStreamEntry = 0, .streamEntryCount = 41, .fourChannelStreams = {2, 4}, .firstClipEntry = 1097, .clipEntryCount = 34,
              .clipPackEntries = {1096, 1131}, .driverFile = "RSPU2DRV.IRX", .driverBytes = 136157, .driverModeSizes = 0x16950, .driverModeRecords = 0x16980,
              .driverModeUnits = {0x2, 0x4D8, 0x3E8, 0x908, 0xDFC, 0x15BC, 0x1ED8, 0x3008, 0x3008, 0x780}},
     .scenery = {.firstPackEntry = 0x385,
                 .eventTables = {{{0x2FCA88, 0x2FFCD8, 0x2FCD98, 0x2FFFE8}, {0x2FD030, 0x300280, 0x2FD308, 0x300558}, {0x2FD5A0, 0x3007F0, 0x2FDC70, 0x300EA0}, {0x2FE140, 0x301370, 0x2FE418, 0x301648},
                                  {0x2FE6D0, 0x301900, 0x2FEC18, 0x301E48}, {0x2FEF48, 0x302178, 0x2FF4B0, 0x3026E0}, {0x2FF908, 0x302B38, 0x2FFAF0, 0x302D20}}},
                 .sharedAngle = 0x333C1C, .rotorStep = 0x74A4, .downStep = 0x7494, .upStep = 0x7488, .negativeHalfTurn = 0x7490,
                 .halfTurn = {0x74A8, 0x74A0, 0x7484, 0x747C, 0x7474}, .fullTurn = {0x74AC, 0x749C, 0x7498, 0x748C, 0x7480, 0x7478, 0x7470},
                 .lampWords = 0x33313C, .beaconStep = 0x333204, .beaconHalfTurn = 0x333208, .beaconX = 0x33320C, .beaconZ = 0x333210, .beaconFullTurn = 0x333214, .beaconArm = 0x333218, .beaconFacing = 0x333220, .beaconColour = 0x302F30,
                 .soundWords = 0x6CDC},
     .cinematic = {.cityEntry = 896, .characterEntry = 897, .script = 0x302F60, .dofTables = {0x2F9620, 0x2F9D30, 0x2FA440, 0x2FAB50}, .gradeTables = {0x2F96C0, 0x2F9DD0, 0x2FA4E0, 0x2FABF0}, .fogColour = 0x3030B0, .projectionXScale = 0x333240, .projectionYScale = 0x333244, .ringAngleScale = 0x33333C, .ringOffsetY = 0x333340, .ringFlashStep = 0x333344, .ringProjectionY = 0x333334, .flareLight = 0x333224, .flareColours = 0x31F150, .flareColoursTail = 0x31F198, .flareTextures = 0x31F1B0, .particleWords = 0x3339C4, .cardWords = 0x333280, .cardScaleTable = 0x321460, .cardTables = 0x3034B8, .cardTablesBytes = 0xC20, .characterPartModes = 0x31ED50, .characterShots = kUsCharacterShots},
     .menu = {.spriteTable = 0x3056F8, .spriteCount = 223, .colourEntry = 510, .colourOffset = 0x20, .layoutEntry = 526, .pictureEntries = {515, 760, 761, 525, 757, 758, 759}, .screenLoads = {{{749, 7}, {887, 9}, {521, 3}, {744, 5}, {756, 1}, {672, 2}, {656, 4}, {799, 9}, {792, 7}}}, .deferredSend = {800, 8}, .deferredSendScreens = {0x20006, 0x20007, 0x20009, 0x2000A}, .sendTable = {.firstFile = 799, .firstSlot = 0x14, .count = 9}, .sendLoads = {799, 887}, .vsHeapMark = {.heap = 2, .first = 887, .count = 9, .aboveFirst = 744, .aboveCount = 1}, .backdropEntry = 681, .fontMeshEntry = 682, .blockEntries = {763, 764}, .latticeTextureCode = 0x275BA8, .latticeConstants = 0x333710, .stringsFirst = 0x30A358, .stringsEnd = 0x32F300, .letterFirstEntry = 511, .letterEntryCount = 3, .modePictureSprite = 0x2A, .shiftedSprite = 0x1E, .shiftedSpriteCells = 12, .cellColumns = {{{.sprite = 0x20, .rows = 8}, {.sprite = 0x1F, .rows = 16}}}, .courseCardTable = 0x30C068, .courseCardEyeDrop = 0x3337CC, .courseCardFarLimit = 0x33341C, .courseCardRouteFarLimit = 0x333418, .courseNameLayoutEntry = 0x46E,
               .tables = {.gauge = 0x32B9F8, .gaugeDivider = 0x333410, .hintSprites = 0x316B00, .glyphAdvance = 0x309134, .profileScale = 0x33370C, .textAdvance = 0x306D70, .textNarrow = 0x3072D0, .keyboard = 0x32E680,
                          .defaultTeam = 0x32E6F8, .defaultDriver = 0x32E708, .presets = 0x3055F8, .carTable = 0x304A48, .spinner = 0x333D28}, .intro = {.pictureEntry = 0x38C, .growTable = 0x304508, .pairTable = 0x304868, .labelTable = 0x304928, .panelTable = 0x304988, .cornerRecord = 0x304A28, .travelFrom = 0x32ABD0, .travelTo = 0x32ABE0, .steps = 0x3333A0},
               .race = {.spriteCount = 34, .sheetRegister = 0x2003DC0665421A80ull, .sheetWidth = 240, .sheetHeight = 213, .glyphAdvances = 0x309D88, .glyphCount = 68, .ringCosines = 0x309E98, .ringSteps = 360, .letterSqueeze = 0x333414, .boxRow = 0x10F, .resultBoxRows = {0x10B, 0x10C}, .courseFileFirst = 0x2A2, .courseFileCount = 7, .courseFileSection = 1, .courseSprite = 0x22, .courseNameSection = 2, .courseNameSprite = 0x2F, .boxPlateFirst = 0x307, .boxPlateCount = 0x18, .textFileFirst = 0x210, .textFileCount = 8, .infoSheetEntry = 0x20D,
                        .playerFiles = {.firstFile = 0x209, .firstSlot = 8, .count = 3, .firstRow = 0x118, .rowCount = 10}},
               .scene = {.carLight = 0x3334F0, .reflectionLight = 0x33350C, .engineLight = 0x333524, .engineScaleTwo = 0x333604, .engineScaleOne = 0x333608, .garageEngineScale = 0x333744, .garageTrophyScale = 0x333748,
                         .garageMedalScale = 0x33374C, .awardLightGrey = 0x333540, .awardLightDim = 0x333544, .turntableLightWords = 0x3337D0, .sceneLightWords = 0x333438, .figureEntry = 0x328, .figureOffsets = 0x3330DC, .figureScales = 0x3330EC, .figureProjection = 0x332F80, .vsCameraRows = 0x314330, .vsCameraRowCount = 24},
               .ending = {.packEntry = 900, .pictureTable = 0x2FC8A8, .cardTable = 0x304218, .cardStrips = 0x3214B8, .crewPieces = 0x3214F8, .crewTexture = {0x246734, 0x246748}, .tickerTexture = {0x246DC4, 0x246DD8}}},
     .recordInitialiser = {.function = 0x27A3E8, .instructions = 852, .hash = 0x708F9AF5E8B111CFull, .names = 0x32DA60, .emptyText = 0x3340E0, .classTags = {0x3340E8, 0x3340F0, 0x3340F8},
                           .colourPresets = 0x3055F8, .gpRoundA = 0x32DAB8, .gpRoundB = 0x32DAC8, .gpCourseA = 0x32DAD8, .gpCourseB = 0x32DAF8,
                           .taLap = {0x30B658, 0x30B7A8, 0x30B8F8}, .taTotal = {0x30B700, 0x30B850, 0x30B9A0}, .taSectors = {0x30BA48, 0x30BC40, 0x30BE38}, .mode1A = 0x32DB18, .mode1B = 0x32DB58,
                           .listUnlockLevel = {0x27A548}, .pointsToUnlock = {0x27A7D0}, .newCarNotice = {0x27A7D8}, .carState = {{{0x27A70C}, {0x27A710}, {0x27A714}, {0x27A718}}},
                           .lapRankStep = {0x27AB44}, .totalRankStep = {0x27AB50}, .mode1Step = {0x27AFD0}, .mode1LapStart = {0x27AFA8}, .mode1TotalStart = {0x27AF94, 0x27AFA0},
                           .auxSector = {{{0x27B00C}, {0x27B014}, {0x27B01C}}}, .trialStart = {0x27B068}, .trialStep = {0x27B094}, .trialExtStart = {0x27B048, 0x27B05C},
                           .trialExtStep = {0x27B04C, 0x27B06C}, .trialExtMultiplier = {0x27B054}, .mode5BestLap = {0x27B0C8}, .mode5BestTotal = {0x27B0B8, 0x27B0C4}}},
}};

}  // namespace

std::span<const ReleaseInfo> knownReleases() { return kReleases; }

std::uint32_t SoundRelease::streamChannels(std::uint32_t entry) const {
  return std::ranges::find(fourChannelStreams, entry) != fourChannelStreams.end() ? 4 : 2;
}

std::uint32_t courseKeyOf(const ReleaseInfo& release, std::int32_t group, std::int32_t sub) {
  return static_cast<std::uint32_t>(group) * release.entries.coursesPerGroup + static_cast<std::uint32_t>(sub);
}

core::Outcome<std::size_t> courseIndexOf(const ReleaseInfo& release, std::int32_t group, std::int32_t sub) {
  using Result = core::Outcome<std::size_t>;
  const std::string what = "the course group " + std::to_string(group) + " and sub " + std::to_string(sub);
  if (group < 0 || sub < 0 || sub >= static_cast<std::int32_t>(release.entries.coursesPerGroup)) return Result::failure(what + " name no course");
  const std::uint32_t entry = release.entries.courseFileFirst + courseKeyOf(release, group, sub);
  const std::span<const std::uint16_t> courses = release.geometry.courseEntries;
  const auto place = std::find(courses.begin(), courses.end(), entry);
  if (place == courses.end()) return Result::failure(what + " name the file " + std::to_string(entry) + ", which the game never reads");
  return Result::success(static_cast<std::size_t>(place - courses.begin()));
}

core::Outcome<std::string> parseBootExecutable(std::string_view systemConfig) {
  using Result = core::Outcome<std::string>;
  std::size_t lineStart = 0;
  while (lineStart < systemConfig.size()) {
    std::size_t lineEnd = systemConfig.find_first_of("\r\n", lineStart);
    if (lineEnd == std::string_view::npos) lineEnd = systemConfig.size();
    const std::string_view line = systemConfig.substr(lineStart, lineEnd - lineStart);
    lineStart = lineEnd + 1;
    const std::size_t equals = line.find('=');
    if (equals == std::string_view::npos) continue;
    std::string key = foldCase(line.substr(0, equals));
    key.erase(std::remove(key.begin(), key.end(), ' '), key.end());
    if (key != "boot2") continue;
    std::string_view value = line.substr(equals + 1);
    const std::size_t device = value.find(':');
    if (device != std::string_view::npos) value.remove_prefix(device + 1);
    while (!value.empty() && (value.front() == ' ' || value.front() == '\\' || value.front() == '/')) value.remove_prefix(1);
    const std::size_t version = value.find(';');
    if (version != std::string_view::npos) value = value.substr(0, version);
    while (!value.empty() && value.back() == ' ') value.remove_suffix(1);
    if (value.empty()) return Result::failure("SYSTEM.CNF: the BOOT2 line names no executable");
    return Result::success(std::string(value));
  }
  return Result::failure("SYSTEM.CNF has no BOOT2 line");
}

core::Outcome<const ReleaseInfo*> identifyRelease(std::string_view systemConfig) {
  using Result = core::Outcome<const ReleaseInfo*>;
  const auto boot = parseBootExecutable(systemConfig);
  if (!boot.ok()) return Result::failure(boot.error);
  for (const ReleaseInfo& release : kReleases) {
    if (foldCase(release.bootExecutable) == foldCase(boot.value)) return Result::success(&release);
  }
  return Result::failure("the disc boots '" + boot.value + "', which is not a release this program knows");
}

core::Outcome<const ReleaseInfo*> identifyRelease(FileSystem& files) {
  using Result = core::Outcome<const ReleaseInfo*>;
  const auto size = fileSizeOf(files, "SYSTEM.CNF");
  if (!size.ok()) return Result::failure(size.error);
  if (size.value > kLargestSystemConfig) return Result::failure("SYSTEM.CNF is " + std::to_string(size.value) + " bytes, not a boot file");
  const auto text = readWholeFile(files, "SYSTEM.CNF");
  if (!text.ok()) return Result::failure(text.error);
  return identifyRelease(std::string_view(reinterpret_cast<const char*>(text.value.data()), text.value.size()));
}

}  // namespace kamata::assets
