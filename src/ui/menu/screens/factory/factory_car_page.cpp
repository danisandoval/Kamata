// The factory's car page proper, `0x28E148` (docs/behaviour/menus/factory.md section 4): the colour preview `0x28D288` first, then one of seven sub-pages over the pool's page word `0x3342DC`: the list of
// nine items (style, colours, colour set, preset, car, variant, UNDO, the cancel, the leave), the style, the colours (RGB edit or palette, per swatch), the colour set, the preset, the car (the nine paints of
// another car loaded) and the variant. Every sub-page keeps the value it changes and puts it back on its cancel. Sites are the return addresses of the original's calls (jal address plus 8; walk W5e).
#include "career/codec.h"
#include "ui/menu/kit/ext/car_table.h"
#include "ui/menu/kit/ext/draw_primitives.h"
#include "ui/menu/kit/ext/loading_line.h"
#include "ui/menu/kit/ext/race_helpers.h"
#include "ui/menu/kit/ext/runner_support.h"
#include "ui/menu/screens/factory/factory_car_parts.h"
#include "view/menu_scene_kinds.h"

namespace kamata::ui::menu::factory::car {

namespace {

// ---- Sites ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
constexpr Site kListHint = 0x28E1A8, kListCancel = 0x28E1C8, kListNav = 0x28E204, kListConfirm = 0x28E220;
constexpr Site kStyleHint = 0x28E5EC, kStyleNav = 0x28E620, kStyleConfirm = 0x28E63C, kStyleCancel = 0x28E658;
constexpr Site kChooseHint = 0x28E6B4, kChooseNav = 0x28E6DC, kChooseConfirm = 0x28E6EC, kChooseCancel = 0x28E710;
constexpr Site kSwatchHint = 0x28E72C, kSwatchConfirm = 0x28E750, kSwatchCancel = 0x28E7F4, kSwatchDownCue = 0x28E834, kSwatchUpCue = 0x28E864, kSwatchList = 0x28E888, kSwatchPaint = 0x28EA18;
constexpr Site kRgbHint = 0x28EA2C, kRgbConfirm = 0x28EA54, kRgbCancel = 0x28EA64, kRgbList = 0x28EA90, kRgbUpCue = 0x28ED0C;
constexpr Site kPaletteHint = 0x28ED34, kPaletteConfirm = 0x28EE38, kPaletteCancel = 0x28EE5C, kPalettePaint = 0x28EEF4, kPaletteList = 0x28EF04, kPaletteGrid = 0x28EF10;
constexpr Site kPaletteLeftCue = 0x28EF2C, kPaletteRightCue = 0x28EF5C, kPaletteUpCue = 0x28EF8C, kDownCue = 0x28EFBC;
constexpr Site kSetHint = 0x28EFDC, kSetNav = 0x28F01C, kSetPaint = 0x28F0C4, kSetConfirm = 0x28F0D4, kSetCancel = 0x28F0F4;
constexpr Site kPresetHint = 0x28F134, kPresetNav = 0x28F154, kPresetConfirm = 0x28F1F8, kPresetCancel = 0x28F208;
constexpr Site kCarHint = 0x28F2A0, kCarNav = 0x28F34C, kCarConfirm = 0x28F374, kCarCancel = 0x28F3D0, kCarLoadColour = 0x28F458, kCarLoadText = 0x28F470, kCarPaints = factory::kCarPaintReloadSite;
constexpr Site kVariantHint = 0x28F4D8, kVariantNav = 0x28F4EC, kVariantConfirm = 0x28F51C, kVariantCancel = 0x28F538;

// ---- The game's numbers --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
constexpr int kItems = 9, kHintPage = 2, kHintEdit = 10, kCue = 10, kVariants = 3, kPresets = 4, kSets = 3;
constexpr std::uint32_t kItemUndo = 6, kItemCancel = 7, kItemLeave = 8;
constexpr std::uint32_t kSubLeaving = 3, kSubChoosing = 1;
constexpr std::uint32_t kPresetTable = 0x3055F8;                // the presets: twelve bytes a preset, four presets a style
constexpr std::uint32_t kPaletteTable = 0x30C0E0;               // the palette: 4 by 4 entries of three words (red, green, blue)
constexpr int kPaints = 9, kChannelLow = 0x14, kChannelHigh = 0xC8, kWideTimer = 0x12;
// The text ids of the information line by sub-page (the block's word `0x1E3083C`).
constexpr std::uint32_t kTextList = 0x1E, kTextStyle = 0x28, kTextChoose = 0x2D, kTextSwatch = 0x31, kTextRgb = 0x39, kTextPalette = 0x40, kTextSet = 0x43, kTextPreset = 0x49, kTextVariant = 0x16;

int asInt(std::uint32_t v) { return static_cast<std::int32_t>(v); }
std::uint32_t asWord(int v) { return static_cast<std::uint32_t>(v); }

// The sub-pages' common end: back to the list with the cursor and the counter at 0.
void backToList(MenuKit& kit, FactoryPool& pool) {
  kit.word(word::kSelV) = 0;
  pool.car.page = kList;
  kit.word(word::kCounter) = 0;
}

// The current set's twelve bytes into the colour sets' backup, and back.
void keepSet(MenuKit& kit, FactoryPool& pool) {
  career::Record& r = kit.record();
  const int set = currentSet(r);
  for (int sw = 0; sw < 4; ++sw)
    for (int c = 0; c < 3; ++c) pool.carBackup[kColourSetsBackup + static_cast<std::size_t>(set * 12 + sw * 3 + c)] = channel(r, set, sw, c);
}
void restoreSet(MenuKit& kit, FactoryPool& pool) {
  career::Record& r = kit.record();
  const int set = currentSet(r);
  for (int sw = 0; sw < 4; ++sw)
    for (int c = 0; c < 3; ++c) channel(r, set, sw, c) = pool.carBackup[kColourSetsBackup + static_cast<std::size_t>(set * 12 + sw * 3 + c)];
}
void keepSwatch(MenuKit& kit, FactoryPool& pool, int swatch) {
  career::Record& r = kit.record();
  const int set = currentSet(r);
  for (int c = 0; c < 3; ++c) pool.carBackup[kColourSetsBackup + static_cast<std::size_t>(set * 12 + swatch * 3 + c)] = channel(r, set, swatch, c);
}
void restoreSwatch(MenuKit& kit, FactoryPool& pool, int swatch) {
  career::Record& r = kit.record();
  const int set = currentSet(r);
  for (int c = 0; c < 3; ++c) channel(r, set, swatch, c) = pool.carBackup[kColourSetsBackup + static_cast<std::size_t>(set * 12 + swatch * 3 + c)];
}

// A wrap of one of four.
std::uint32_t nextOfFour(std::uint32_t v) { return v == 3 ? 0 : v + 1; }
std::uint32_t previousOfFour(std::uint32_t v) { return v == 0 ? 3 : v - 1; }

// Page 0: the list. A decision opens the item's sub-page (UNDO restores the record, the last two items leave by the sub-mode 3).
void pageList(MenuKit& kit, FactoryPool& pool) {
  std::uint32_t& sub = kit.word(word::kSubMode);
  std::uint32_t& sel = kit.word(word::kSelV);
  career::Record& r = kit.record();
  hintSet(kit, kListHint, kHintPage);
  if (sub == kSubChoosing && kit.listCancel(kListCancel, 0) != 0) sub = kSubLeaving;
  kit.word(word::kTextId) = sel + kTextList;
  if (sub != kSubChoosing) return;
  if (kit.listNav(kListNav, kItems, 0, 0, 0)) kit.word(word::kCounter) = 0;
  if (sub != kSubChoosing || kit.listConfirm(kListConfirm, 0) == 0) return;
  kit.word(word::kCounter) = 0;
  const std::uint32_t item = sel;
  pool.car.page = item + 1;
  switch (item) {
    case 0:
      sel = asWord(r.emblem_index);
      pool.carBackup[kStyleBackup] = static_cast<std::uint8_t>(r.emblem_index);
      break;
    case 1:
      sel = 0;
      keepSet(kit, pool);
      break;
    case 2:
      sel = asWord(r.colour_slot);
      pool.carBackup[kSetBackup] = static_cast<std::uint8_t>(r.colour_slot);
      break;
    case 3:
      sel = asWord(r.colour_preset);
      pool.carBackup[kPresetBackup] = static_cast<std::uint8_t>(r.colour_preset);
      keepSet(kit, pool);
      break;
    case 4:   // the cursor on the car the page shows (none found: the first)
      sel = cursorRow(kit, asInt(kit.word(kCarCursor))) ? kit.word(kCarCursor) : 0;
      break;
    case 5:
      sel = asWord(r.emblem_variant);
      pool.carBackup[kVariantBackup] = static_cast<std::uint8_t>(r.emblem_variant);
      break;
    case kItemUndo:   // the record's bytes as the page found them
      restoreRecord(kit, pool);
      sel = 0;
      pool.car.page = kList;
      break;
    case kItemCancel:
    case kItemLeave:
      sub = kSubLeaving;
      pool.car.page = kList;
      break;
    default: break;
  }
}

// Page 1: the style (one of the unlocked ones).
void pageStyle(MenuKit& kit, FactoryPool& pool) {
  career::Record& r = kit.record();
  hintSet(kit, kStyleHint, kHintPage);
  kit.word(word::kTextId) = asWord(r.emblem_index) + kTextStyle;
  if (kit.listNav(kStyleNav, r.emblem_unlock_level + 1, 0, 0, 0)) {
    kit.word(word::kCounter) = 0;
    r.emblem_index = static_cast<std::int8_t>(kit.word(word::kSelV));
  }
  if (kit.listConfirm(kStyleConfirm, 0) == 0) {
    if (kit.listCancel(kStyleCancel, 0) == 0) return;
    r.emblem_index = static_cast<std::int8_t>(pool.carBackup[kStyleBackup]);
  }
  backToList(kit, pool);
}

// Page 2: the colours. Its own state is the block's flag word (`kColoursChoose` to `kColoursPalette`); each of the four parts below runs on the flag the tick found, and may move it on for the next tick.

// The choice between the RGB edit and the palette (flag 0).
void pageColoursChoose(MenuKit& kit, FactoryPool& pool) {
  std::uint32_t& flag = kit.word(word::kFlag);
  const std::uint32_t sel = kit.word(word::kSelV);
  CarPageWords& w = pool.car;
  hintSet(kit, kChooseHint, kHintPage);
  w.swatch = 100;
  kit.word(word::kTextId) = sel + kTextChoose;
  if (kit.listNav(kChooseNav, 2, 0, 0, 0)) kit.word(word::kCounter) = 0;
  if (kit.listConfirm(kChooseConfirm, 0) == 0) {
    if (kit.listCancel(kChooseCancel, 0) != 0) pool.car.page = kList;
  } else {
    flag = kit.word(word::kSelV) + 1;
    w.swatch = w.savedSwatch;
  }
}

// The swatch to edit (flags 1 and 2: the choice's item plus one).
void pageColoursSwatch(MenuKit& kit, FactoryPool& pool) {
  std::uint32_t& flag = kit.word(word::kFlag);
  std::uint32_t& wide = kit.word(word::kTimer24);
  CarPageWords& w = pool.car;
  const MenuPad& pad = kit.pads().pad[0];
  hintSet(kit, kSwatchHint, kHintPage);
  if (wide != 0) --wide;
  kit.word(word::kTextId) = w.swatch + kTextSwatch;
  if (kit.listConfirm(kSwatchConfirm, 0) == 0) {
    if (kit.listCancel(kSwatchCancel, 0) != 0) {
      flag = kColoursChoose;
      w.savedSwatch = w.swatch;
    }
  } else {
    flag = kit.word(word::kSelV) + 3;
    w.savedSwatch = w.swatch;
    w.part = 0;
    w.paletteColumn = 0;
    keepSwatch(kit, pool, asInt(w.swatch));
  }
  if ((pad.repeat & kPadDown) != 0) {
    kit.sound(kSwatchDownCue, SoundFn::Cue, {kCue, 0xFFFF, 3});
    w.swatch = nextOfFour(w.swatch);
  }
  if ((pad.repeat & kPadUp) != 0) {
    kit.sound(kSwatchUpCue, SoundFn::Cue, {kCue, 0xFFFF, 3});
    w.swatch = previousOfFour(w.swatch);
  }
  drawSwatchList(kit, kSwatchList, asInt(w.swatch), asInt(wide));
  paintCar(kit, kSwatchPaint);   // (the game passes the four swatches, the selected one blinking every 20 frames: the paint's arguments, not compared)
}

// The RGB edit of the swatch (flag 3): one channel, or all three (part 3), between the bounds 0x14 and 0xC8.
void pageColoursRgb(MenuKit& kit, FactoryPool& pool) {
  std::uint32_t& flag = kit.word(word::kFlag);
  std::uint32_t& wide = kit.word(word::kTimer24);
  CarPageWords& w = pool.car;
  const MenuPad& pad = kit.pads().pad[0];
  career::Record& r = kit.record();
  const int set = currentSet(r);
  hintSet(kit, kRgbHint, kHintEdit);
  kit.word(word::kTextId) = w.part + kTextRgb;
  if (wide != kWideTimer) ++wide;
  if (kit.listConfirm(kRgbConfirm, 0) != 0 || kit.listCancel(kRgbCancel, 0) != 0) {
    flag = kit.word(word::kSelV) + 1;
    w.swatch = w.savedSwatch;
  }
  drawSwatchList(kit, kRgbList, asInt(w.swatch), asInt(wide));
  drawRgbEditor(kit, asInt(w.swatch), asInt(w.part));
  const bool evenFrame = (kit.word(word::kFrame) & 1) == 0;
  const bool lower = (pad.pressed & kPadLeft) != 0 || (evenFrame && (pad.held & kPadLeft) != 0);
  const bool raise = (pad.pressed & kPadRight) != 0 || (evenFrame && (pad.held & kPadRight) != 0);
  // (the swatch's channels are read at the page's swatch: the decision above may have moved it back)
  const int at = asInt(w.swatch);
  if (lower) {
    if (w.part == 3) {
      bool all = true;
      for (int c = 0; c < 3; ++c) all = all && channel(r, set, at, c) >= 0x15;
      if (all)
        for (int c = 0; c < 3; ++c) --channel(r, set, at, c);
    } else {
      std::uint8_t& c = channel(r, set, at, asInt(w.part));
      c = static_cast<std::uint8_t>(c - (c != kChannelLow ? 1 : 0));
    }
  }
  if (raise) {
    if (w.part == 3) {
      bool all = true;
      for (int c = 0; c < 3; ++c) all = all && channel(r, set, at, c) <= 199;
      if (all)
        for (int c = 0; c < 3; ++c) ++channel(r, set, at, c);
    } else {
      std::uint8_t& c = channel(r, set, at, asInt(w.part));
      c = static_cast<std::uint8_t>(c + (c != kChannelHigh ? 1 : 0));
    }
  }
  if ((pad.repeat & kPadUp) != 0) {
    kit.sound(kRgbUpCue, SoundFn::Cue, {kCue, 0xFFFF, 3});
    w.part = previousOfFour(w.part);
  }
  if ((pad.repeat & kPadDown) != 0) {
    kit.sound(kDownCue, SoundFn::Cue, {kCue, 0xFFFF, 3});
    w.part = nextOfFour(w.part);
  }
}

// The palette (flag 4): the 4 by 4 grid's entry copied into the swatch at once; the cancel puts the swatch back.
void pageColoursPalette(MenuKit& kit, FactoryPool& pool) {
  std::uint32_t& flag = kit.word(word::kFlag);
  std::uint32_t& wide = kit.word(word::kTimer24);
  CarPageWords& w = pool.car;
  const MenuPad& pad = kit.pads().pad[0];
  const std::uint32_t& sel = kit.word(word::kSelV);
  career::Record& r = kit.record();
  const int set = currentSet(r);
  hintSet(kit, kPaletteHint, kHintEdit);
  const std::uint32_t entry = kPaletteTable + (w.paletteColumn * 4 + w.part) * 0xC;
  for (int c = 0; c < 3; ++c) channel(r, set, asInt(w.swatch), c) = static_cast<std::uint8_t>(kit.exeByte(entry + static_cast<std::uint32_t>(c) * 4));
  kit.word(word::kTextId) = kTextPalette;
  if (wide != kWideTimer) ++wide;
  if (kit.listConfirm(kPaletteConfirm, 0) == 0) {
    if (kit.listCancel(kPaletteCancel, 0) != 0) {
      flag = sel + 1;
      w.swatch = w.savedSwatch;
      restoreSwatch(kit, pool, asInt(w.savedSwatch));
    }
  } else {
    flag = sel + 1;
    w.swatch = w.savedSwatch;
  }
  paintCar(kit, kPalettePaint);
  drawSwatchList(kit, kPaletteList, asInt(w.swatch), asInt(wide));
  drawPalette(kit, kPaletteGrid, asInt(w.paletteColumn), asInt(w.part));
  if ((pad.repeat & kPadLeft) != 0) {
    kit.sound(kPaletteLeftCue, SoundFn::Cue, {kCue, 0xFFFF, 3});
    w.paletteColumn = previousOfFour(w.paletteColumn);
  }
  if ((pad.repeat & kPadRight) != 0) {
    kit.sound(kPaletteRightCue, SoundFn::Cue, {kCue, 0xFFFF, 3});
    w.paletteColumn = nextOfFour(w.paletteColumn);
  }
  if ((pad.repeat & kPadUp) != 0) {
    kit.sound(kPaletteUpCue, SoundFn::Cue, {kCue, 0xFFFF, 3});
    w.part = previousOfFour(w.part);
  }
  if ((pad.repeat & kPadDown) != 0) {
    kit.sound(kDownCue, SoundFn::Cue, {kCue, 0xFFFF, 3});
    w.part = nextOfFour(w.part);
  }
}

// One tick of the colours page: the part the flag names when the tick starts.
void pageColours(MenuKit& kit, FactoryPool& pool) {
  switch (kit.word(word::kFlag)) {
    case kColoursChoose: pageColoursChoose(kit, pool); break;
    case kColoursSwatchFirst:
    case kColoursSwatchLast: pageColoursSwatch(kit, pool); break;
    case kColoursRgbEdit: pageColoursRgb(kit, pool); break;
    case kColoursPalette: pageColoursPalette(kit, pool); break;
    default: break;
  }
}

// Page 3: the colour set (moves only when two sets are unlocked, level 2).
void pageSet(MenuKit& kit, FactoryPool& pool) {
  career::Record& r = kit.record();
  hintSet(kit, kSetHint, kHintPage);
  kit.word(word::kTextId) = asWord(r.emblem_unlock_level) + kTextSet;
  if (r.emblem_unlock_level == 2 && kit.listNav(kSetNav, kSets, 0, 0, 0)) {
    r.colour_slot = static_cast<std::int8_t>(kit.word(word::kSelV));
    paintCar(kit, kSetPaint);
    kit.word(word::kCounter) = 0;
  }
  if (kit.listConfirm(kSetConfirm, 0) == 0) {
    if (kit.listCancel(kSetCancel, 0) != 0) {
      kit.word(word::kSelV) = 0;
      r.colour_slot = static_cast<std::int8_t>(pool.carBackup[kSetBackup]);
      pool.car.page = kList;
      kit.word(word::kCounter) = 0;
    }
  } else {
    pool.car.page = kList;
    kit.word(word::kSelV) = 0;
    kit.word(word::kCounter) = 0;
  }
  drawSetsPreview(kit);
}

// Page 4: the preset (its colours copied into the current set at once).
void pagePreset(MenuKit& kit, FactoryPool& pool) {
  career::Record& r = kit.record();
  hintSet(kit, kPresetHint, kHintPage);
  kit.word(word::kTextId) = kTextPreset;
  if (kit.listNav(kPresetNav, kPresets, 0, 0, 0)) {
    kit.word(word::kCounter) = 0;
    r.colour_preset = static_cast<std::int8_t>(kit.word(word::kSelV));
  }
  const int set = currentSet(r);
  const std::uint32_t preset = kPresetTable + static_cast<std::uint32_t>((r.colour_preset + r.emblem_index * 4) * 0xC);
  for (int sw = 0; sw < 4; ++sw)
    for (int c = 0; c < 3; ++c) channel(r, set, sw, c) = static_cast<std::uint8_t>(kit.exeByte(preset + static_cast<std::uint32_t>(sw * 3 + c)));
  if (kit.listConfirm(kPresetConfirm, 0) == 0) {
    if (kit.listCancel(kPresetCancel, 0) == 0) return;
    r.colour_preset = static_cast<std::int8_t>(pool.carBackup[kPresetBackup]);
    restoreSet(kit, pool);
  }
  backToList(kit, pool);
}

// Page 5: the car. A decision on another car loads its nine paints (one `0x274240` poll a tick, the NOW LOADING line meanwhile).
void pageCar(MenuKit& kit, FactoryPool& pool) {
  hintSet(kit, kCarHint, kHintPage);
  const OwnedCars cars = ownedCars(kit);
  std::uint32_t& stage = kit.word(kCarStage);
  std::uint32_t& sel = kit.word(word::kSelV);
  if (stage == 0 && kit.listNav(kCarNav, cars.count, 0, 0, 0)) kit.word(word::kCounter) = 0;
  ++kit.word(kCarTicks);
  if (stage == 0) {
    if (kit.listConfirm(kCarConfirm, 0) != 0 && kit.word(kCarCursor) != sel) {
      kit.word(kCarCursor) = sel;
      stage = 1;
      kit.word(kCarTicks) = 0;
      kit.word(kCarLoadIndex) = 0;   // then the library's car tables reset (0x22CB28, 0x22A640, 0x22C298) and the heap's mark: not logged
    }
    if (stage == 0 && kit.listCancel(kCarCancel, 0) != 0) {
      sel = 0;
      pool.car.page = kList;
      kit.word(word::kCounter) = 0;
    }
  }
  if (stage != 1) return;
  kit::ext::loadingLine(kit, factory::kLoadingLine, kCarLoadColour, kCarLoadText);
  const int index = asInt(kit.word(kCarLoadIndex));
  const int made = kit.loader(kCarPaints, LoaderFn::ModelLoad, {asInt(cars.models[sel % cars.models.size()]), index % 3, index / 3, index});
  if (made == index + 1) {
    kit.word(kCarLoadIndex) = asWord(made);
    if (made == kPaints) stage = 0;
  }
}

// Page 6: the variant.
void pageVariant(MenuKit& kit, FactoryPool& pool) {
  career::Record& r = kit.record();
  hintSet(kit, kVariantHint, kHintPage);
  if (kit.listNav(kVariantNav, kVariants, 0, 0, 0)) kit.word(word::kCounter) = 0;
  r.emblem_variant = static_cast<std::int8_t>(kit.word(word::kSelV));
  kit.word(word::kTextId) = kTextVariant;
  if (kit.listConfirm(kVariantConfirm, 0) != 0) {
    pool.car.page = kList;
    kit.word(word::kCounter) = 0;
    kit.word(word::kSelV) = 0;
  }
  if (kit.listCancel(kVariantCancel, 0) == 0) return;
  r.emblem_variant = static_cast<std::int8_t>(pool.carBackup[kVariantBackup]);
  backToList(kit, pool);
}

}  // namespace

std::uint8_t& channel(career::Record& record, int set, int swatch, int which) {
  career::Rgb& rgb = record.team_colours[static_cast<std::size_t>(set) % record.team_colours.size()][static_cast<std::size_t>(swatch) & 3];
  return which == 0 ? rgb.r : which == 1 ? rgb.g : rgb.b;
}

int currentSet(const career::Record& record) { return record.colour_slot; }

void backupRecord(MenuKit& kit, FactoryPool& pool) {
  const auto bytes = career::encode_record(kit.record());
  for (std::size_t i = 0; i < kRecordBackupBytes; ++i) pool.carBackup[kRecordBackup + i] = bytes[kRecordBackupOffset + i];
}

void restoreRecord(MenuKit& kit, const FactoryPool& pool) {
  auto bytes = career::encode_record(kit.record());
  for (std::size_t i = 0; i < kRecordBackupBytes; ++i) bytes[kRecordBackupOffset + i] = pool.carBackup[kRecordBackup + i];
  kit.record() = career::decode_record(bytes);
}

bool listedCar(const career::Record& record, int row) { return static_cast<std::int8_t>(record.car_state[static_cast<std::size_t>(row)]) > 1 && row % 3 != 2; }

OwnedCars ownedCars(MenuKit& kit) {
  namespace table = kit::ext::car_table;
  const career::Record& r = kit.record();
  OwnedCars out;
  for (int row = 0; row < table::kListedRows; ++row) {
    if (!listedCar(r, row)) continue;
    out.rows[static_cast<std::size_t>(out.count)] = asWord(row);
    out.models[static_cast<std::size_t>(out.count++)] = table::modelOf(kit, asWord(row));
  }
  return out;
}

std::optional<std::uint32_t> cursorRow(MenuKit& kit, int cursor) {
  // The machine's loop (`0x28F580` state 6; the list's decision of item 4 runs the same count): the listed rows counted from 0 (the original tests row 0 on its own, its `row % 3` being 0).
  const career::Record& r = kit.record();
  int counted = 0;
  for (int row = 0; row < kit::ext::car_table::kListedRows; ++row) {
    if (!listedCar(r, row)) continue;
    if (cursor == counted) return asWord(row);
    ++counted;
  }
  return std::nullopt;
}

void nameCarSet(MenuKit& kit) {
  const std::optional<std::uint32_t> row = cursorRow(kit, asInt(kit.word(kCarCursor)));
  if (!row) return;
  kit::ext::runner::sceneWords(kit, view::kindOf(view::MenuSceneKind::FactoryCarSet), kit::ext::runner::kSiteAddition, {*row});   // its style and wheel type are the record's, in the team's paint (the game's `0x274240(model, slot % 3, slot / 3)`)
  kit::ext::runner::teamPaint(kit, kit::ext::runner::kSiteAddition);
}

int carSlot(const career::Record& record) { return record.emblem_index + record.emblem_variant * 3; }

void paintCar(MenuKit& kit, Site site) { kit::ext::race::helper(kit, site, 0x22BE78, {asWord(carSlot(kit.record()))}); }

void runPage(MenuKit& kit, FactoryPool& pool) {
  drawPreview(kit, pool.car.page);
  switch (pool.car.page) {
    case kList: pageList(kit, pool); break;
    case kStyle: pageStyle(kit, pool); break;
    case kColours: pageColours(kit, pool); break;
    case kSet: pageSet(kit, pool); break;
    case kPreset: pagePreset(kit, pool); break;
    case kCar: pageCar(kit, pool); break;
    case kVariant: pageVariant(kit, pool); break;
    default: break;
  }
}

}  // namespace kamata::ui::menu::factory::car
