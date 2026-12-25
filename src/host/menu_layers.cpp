#include "host/menu_layers.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <tuple>

#include "assets/menu/menu_mode_picture.h"

namespace kamata::host {
namespace {

render::menu::MenuLetterGlyphArt meshArt(const assets::MenuLetterGlyph& mesh) {
  render::menu::MenuLetterGlyphArt g;
  for (const assets::MenuLetterTriangle& t : mesh.triangles) {
    render::menu::MenuLetterTriangleArt triangle;
    for (std::size_t k = 0; k < 3; ++k) {
      triangle.x[k] = t.corners[k].x;
      triangle.y[k] = t.corners[k].y;
      triangle.colourIndex[k] = t.corners[k].colourIndex;
    }
    g.triangles.push_back(triangle);
  }
  return g;
}

// A picture sheet of the art as the render layer's texture (none for a missing sheet).
render::TextureId sheetId(std::int32_t sheet) {
  return sheet < 0 ? render::kNoTexture : render::TextureId{static_cast<std::uint32_t>(render::kFirstHudTexture) + static_cast<std::uint32_t>(sheet)};
}

}  // namespace

void MenuLayers::remake(const std::vector<std::uint32_t>& loaded) {
  render::menu::MenuLayerArt art;
  const auto id = [](std::int32_t sheet) { return render::TextureId{static_cast<std::uint32_t>(render::kFirstHudTexture) + static_cast<std::uint32_t>(sheet)}; };
  // Of several pictures of one sprite (or strips: one per source that writes it), the one of the most recently loaded source; none loaded: the first.
  const auto pickOf = [&](const std::vector<assets::MenuPicture>& pictures) -> const assets::MenuPicture* {
    const assets::MenuPicture* pick = pictures.empty() ? nullptr : &pictures.front();
    std::ptrdiff_t best = -1;
    for (const assets::MenuPicture& p : pictures) {
      if (p.source < 0 || static_cast<std::size_t>(p.source) >= art_.sources.size()) continue;   // data of the disc: a picture naming no source is not a candidate
      const std::uint32_t entry = art_.sources[static_cast<std::size_t>(p.source)].entry;
      const auto at = std::find(loaded.rbegin(), loaded.rend(), entry);
      const std::ptrdiff_t rank = at == loaded.rend() ? -1 : static_cast<std::ptrdiff_t>(loaded.rend() - at);
      if (rank > best) {
        best = rank;
        pick = &p;
      }
    }
    return pick;
  };
  for (const assets::MenuSprite& s : art_.sprites) {
    render::menu::MenuSpriteArt out{s.record.x, s.record.y, s.record.width, s.record.height, render::kNoTexture};
    if (const assets::MenuPicture* pick = pickOf(s.pictures); pick != nullptr) out.texture = id(pick->sheet);
    if (const assets::MenuPicture* strip = pickOf(s.strips); strip != nullptr) {   // the sprite the game shifts along its row (K8 R2): each call is drawn from its cell of the strip
      out.strip = id(strip->sheet);
      out.stripWidth = static_cast<std::int16_t>(s.stripWidth);
    }
    if (const assets::MenuPicture* column = pickOf(s.columns); column != nullptr) {   // a sprite drawn a cell at a time down its sheet (K8 U6, `0x24C208`)
      out.column = id(column->sheet);
      out.columnRows = static_cast<std::int16_t>(s.columnRows);
    }
    art.sprites.push_back(out);
  }
  art.fonts.resize(assets::kMenuFontDescriptors);
  for (const assets::MenuFont& f : art_.fonts) {
    render::menu::MenuFontArt out;
    out.cellWidth = static_cast<std::int16_t>(f.font.cellWidth);
    out.cellHeight = static_cast<std::int16_t>(f.font.cellHeight);
    out.cellsPerRow = static_cast<std::int16_t>(f.font.cellsPerRow);
    out.advance = f.font.advance;
    const assets::MenuFontPicture* best = nullptr;
    for (const assets::MenuFontPicture& p : f.pictures) {
      if (best == nullptr || p.writtenCharacters > best->writtenCharacters) best = &p;
    }
    if (best != nullptr) out.texture = id(best->picture.sheet);
    if (f.font.id >= 0 && static_cast<std::size_t>(f.font.id) < art.fonts.size()) art.fonts[static_cast<std::size_t>(f.font.id)] = out;
  }
  layerArt_.sprites = std::move(art.sprites);   // the pieces the loaded list does not change (lattice, letters, race, slots ...) live in `layerArt_` only and are left alone
  layerArt_.fonts = std::move(art.fonts);
  made_ = true;
}

void MenuLayers::useIntro(const assets::IntroPictures& pictures, const assets::IntroTables* tables, std::int32_t firstSheet) {
  render::menu::MenuIntroArt art;
  for (std::size_t i = 0; i < art.pictures.size(); ++i) {
    const assets::RgbaSheet& sheet = pictures.pictures[i].sheet;
    art.pictures[i] = {render::TextureId{static_cast<std::uint32_t>(render::kFirstHudTexture) + static_cast<std::uint32_t>(firstSheet) + static_cast<std::uint32_t>(i)}, static_cast<std::uint16_t>(sheet.width), static_cast<std::uint16_t>(sheet.height)};
  }
  // The two sets of sizes are declared apart (the assets' and the builder's); the loops below index one by the other's.
  static_assert(render::menu::kIntroPictures == assets::kIntroPictureCount);
  if (tables != nullptr) {
    static_assert(std::tuple_size_v<decltype(render::menu::IntroBodiesArt::grow)> == std::tuple_size_v<decltype(assets::IntroTables::grow)>);
    static_assert(std::tuple_size_v<decltype(render::menu::IntroBodiesArt::pairs)> == std::tuple_size_v<decltype(assets::IntroTables::pairs)>);
    static_assert(std::tuple_size_v<decltype(render::menu::IntroBodiesArt::labels)> == std::tuple_size_v<decltype(assets::IntroTables::labels)>);
    static_assert(std::tuple_size_v<decltype(render::menu::IntroBodiesArt::panels)> == std::tuple_size_v<decltype(assets::IntroTables::panels)>);
    const auto sprite = [](const assets::IntroSprite& s) { return render::menu::IntroSpriteArt{s.picture == assets::kNoIntroPicture ? render::menu::kNoPicture : s.picture, s.u0, s.v0, s.u1, s.v1}; };
    const auto placed = [&](const assets::IntroPlacedRecord& r) { return render::menu::IntroPlacedArt{sprite(r.sprite), r.width, r.height, r.x, r.y}; };
    render::menu::IntroBodiesArt& out = art.bodies;
    for (std::size_t i = 0; i < out.grow.size(); ++i) {
      const assets::IntroGrowRecord& r = tables->grow[i];
      out.grow[i] = {sprite(r.grow), sprite(r.settled), r.centreX, r.centreY, r.halfWidth, r.halfHeight, r.settledStart, r.settledEnd};
    }
    for (std::size_t i = 0; i < out.pairs.size(); ++i) out.pairs[i] = {sprite(tables->pairs[i].sprite), tables->pairs[i].start, tables->pairs[i].end};
    for (std::size_t i = 0; i < out.labels.size(); ++i) out.labels[i] = placed(tables->labels[i]);
    for (std::size_t i = 0; i < out.panels.size(); ++i) out.panels[i] = placed(tables->panels[i]);
    out.corner = placed(tables->corner);
    out.travelFrom = tables->travelFrom, out.travelTo = tables->travelTo;
    out.growStep = tables->growStep, out.smoothStep = tables->smoothStep, out.smoothBase = tables->smoothBase, out.colourStep = tables->colourStep, out.fadeStep = tables->fadeStep;
    out.plate = sprite(tables->plate);
    out.closing = sprite(tables->closing);
    art.hasBodies = true;
  }
  layerArt_.intro = art;
}

void MenuLayers::useEnding(std::int32_t firstSheet, std::uint32_t width, std::uint32_t height) {
  render::menu::MenuEndingArt art;
  for (std::size_t slot = 0; slot < art.slots.size(); ++slot)
    art.slots[slot] = {sheetId(firstSheet + static_cast<std::int32_t>(slot)), static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height)};
  layerArt_.ending = std::move(art);
}

void MenuLayers::useEndingCards(const assets::EndingCardTables& tables, std::uint32_t recordBase, const std::vector<assets::PackedCellSheet>& cells, std::int32_t firstSheet) {
  render::menu::MenuEndingCardsArt art;
  std::int32_t sheet = firstSheet;
  for (const assets::PackedCellSheet& c : cells)
    art.textures.push_back({c.cell.block, c.cell.paletteBlock, c.cell.x, c.cell.y, c.sheet.width, c.sheet.height, sheetId(sheet++)});
  art.glow = sheetId(sheet);
  art.recordBase = recordBase;
  static_assert(std::tuple_size_v<decltype(art.records)> == assets::kEndingCardRecords && std::tuple_size_v<decltype(art.strips)> == assets::kEndingStrips);
  for (std::size_t i = 0; i < tables.records.size(); ++i) {
    const assets::EndingCardRecord& r = tables.records[i];
    art.records[i] = {r.texture, r.uvFirst, r.uvSecond, {r.x, r.y, r.width, r.height}, {r.dx, r.dy, r.dwidth, r.dheight}};
  }
  for (std::size_t i = 0; i < tables.strips.size(); ++i) {
    const assets::EndingStrip& s = tables.strips[i];
    art.strips[i] = {s.texture, s.uvFirst, s.uvSecond, s.width, s.height, s.pivotX, s.pivotY};
  }
  static_assert(std::tuple_size_v<decltype(art.crew)> == assets::kEndingCrewPieces);
  for (std::size_t i = 0; i < tables.crew.size(); ++i) {
    const assets::EndingCrewPiece& c = tables.crew[i];
    art.crew[i] = {c.uvFirst, c.uvSecond, c.x, c.y, c.dx, c.dy, c.width, c.height};
  }
  art.crewTexture = tables.crewTexture;
  art.tickerTexture = tables.tickerTexture;
  art.enabled = true;
  layerArt_.endingCards = std::move(art);
}

void MenuLayers::useRollFonts(const std::vector<std::pair<std::int32_t, std::int32_t>>& descriptorSheets) {
  for (const auto& [descriptor, sheet] : descriptorSheets) {
    const auto found = std::find_if(art_.fonts.begin(), art_.fonts.end(), [&](const assets::MenuFont& f) { return f.font.id == descriptor; });
    if (found == art_.fonts.end()) {
      std::fprintf(stderr, "menus: the staff roll's font %d is not a descriptor of the art\n", descriptor);
      continue;
    }
    render::menu::MenuFontArt out;
    out.cellWidth = static_cast<std::int16_t>(found->font.cellWidth);
    out.cellHeight = static_cast<std::int16_t>(found->font.cellHeight);
    out.cellsPerRow = static_cast<std::int16_t>(found->font.cellsPerRow);
    out.advance = found->font.advance;
    out.texture = sheetId(sheet);
    layerArt_.rollFonts[static_cast<std::uint32_t>(descriptor)] = out;
  }
}

void MenuLayers::useModePictures(std::uint32_t sprite, std::int32_t sheet) {
  const render::TextureId band{static_cast<std::uint32_t>(render::kFirstHudTexture) + static_cast<std::uint32_t>(sheet)};
  render::menu::MenuModePicturesArt art;
  art.sprite = sprite;
  art.items = assets::kModePictureItems;
  art.frames = assets::kModePictureFrames;
  art.textures.assign(std::size_t{art.items} * art.frames, band);   // every picture is the one sheet: the host writes the one the frame asks for over it before the draw
  art.swapped = art.textures;
  layerArt_.modePictures = std::move(art);
}

void MenuLayers::useLattice(std::uint32_t ovalWidth, std::uint32_t ovalHeight, std::int32_t sheet, float textureStep, const render::menu::LatticeWords& words) {
  layerArt_.lattice.ovalWidth = ovalWidth;
  layerArt_.lattice.ovalHeight = ovalHeight;
  layerArt_.lattice.constants.textureStep = textureStep;
  layerArt_.lattice.texture = render::TextureId{static_cast<std::uint32_t>(render::kFirstHudTexture) + static_cast<std::uint32_t>(sheet)};
  latticeWords_ = words;
  lattice_ = true;
}

void MenuLayers::useLetters(const assets::MenuLetters& letters) {
  render::menu::MenuLettersArt out;
  out.verticalSqueeze = letters.verticalSqueeze;
  out.colours = art_.colours.words;
  for (std::size_t f = 0; f < letters.fonts.size() && f < out.fonts.size(); ++f) {
    const assets::MenuLetterFont& in = letters.fonts[f];
    render::menu::MenuLetterFontArt& font = out.fonts[f];
    font.advance = in.advance;
    font.terminatorAdvance = in.terminatorAdvance;
    for (const assets::MenuLetterGlyph& glyph : in.glyphs) font.glyphs.push_back(meshArt(glyph));
  }
  layerArt_.letters = std::move(out);
}

void MenuLayers::useModels(const assets::MenuModels& models) {
  render::menu::MenuModelsArt out;
  out.verticalSqueeze = models.verticalSqueeze;
  for (const assets::MenuLetterGlyph& mesh : models.meshes) out.meshes.push_back(meshArt(mesh));
  layerArt_.models = std::move(out);
}

void MenuLayers::useRace(const assets::MenuRaceTables& tables, std::uint32_t commonEntry, const assets::MenuRaceRelease::PlayerFiles& playerFiles, const assets::HudMeshFont* letters) {
  constexpr std::int32_t kFirstPacketSection = 2;   // the common file's packet n is its section n + 2 (`0x1E30AE8[n]`, HUD.md 4)
  const auto cellOf = [&](const assets::MenuSprite& s) {
    render::menu::MenuRaceCellArt cell{s.record.x, s.record.y, s.record.width, s.record.height};
    for (const assets::MenuPicture& p : s.pictures) {
      if (p.source < 0 || static_cast<std::size_t>(p.source) >= art_.sources.size()) continue;
      const assets::MenuSource& source = art_.sources[static_cast<std::size_t>(p.source)];
      const std::int32_t packet = source.section - kFirstPacketSection;
      if (source.entry != commonEntry || packet < 0 || static_cast<std::size_t>(packet) >= render::menu::kRacePackets) continue;
      cell.byPacket[static_cast<std::size_t>(packet)] = render::TextureId{static_cast<std::uint32_t>(render::kFirstHudTexture) + static_cast<std::uint32_t>(p.sheet)};
    }
    return cell;
  };
  render::menu::MenuRaceArt out;
  out.enabled = true;
  // The results' box rows follow the table's (`MenuArt::raceResultBoxRows`), the music player's follow them (`MenuArt::racePlayerRows`).
  const std::size_t tableRows = art_.raceSprites.size() - art_.raceResultBoxRows.size() - art_.racePlayerRows.size();
  for (std::size_t i = 0; i < tableRows; ++i) out.sprites.push_back(cellOf(art_.raceSprites[i]));
  for (std::size_t k = 0; k < art_.raceResultBoxRows.size(); ++k) out.resultBoxRows.push_back({art_.raceResultBoxRows[k], cellOf(art_.raceSprites[tableRows + k])});
  const std::size_t playerFirst = tableRows + art_.raceResultBoxRows.size();
  out.writerFirstSlot = playerFiles.firstSlot;
  if (playerFiles.count > render::menu::kRaceWriterFiles)   // the builder holds a row's picture in kRaceWriterFiles files: a release with more draws the rest as not drawn, which the log says
    std::fprintf(stderr, "menus: the music player's writer sends %u files; the race's pause draws the first %zu\n", playerFiles.count, render::menu::kRaceWriterFiles);
  for (std::size_t k = 0; k < art_.racePlayerRows.size(); ++k) {   // each row's picture in each file the player's writer sends (the slot's file: `firstFile + slot - firstSlot`)
    const assets::MenuSprite& s = art_.raceSprites[playerFirst + k];
    render::menu::MenuRaceArt::WriterCell cell{s.record.x, s.record.y, s.record.width, s.record.height};
    for (const assets::MenuPicture& p : s.pictures) {
      if (p.source < 0 || static_cast<std::size_t>(p.source) >= art_.sources.size()) continue;
      const std::uint32_t entry = art_.sources[static_cast<std::size_t>(p.source)].entry;
      if (entry < playerFiles.firstFile || entry - playerFiles.firstFile >= std::min<std::size_t>(playerFiles.count, render::menu::kRaceWriterFiles)) continue;
      cell.byFile[entry - playerFiles.firstFile] = sheetId(p.sheet);
    }
    out.writerBoxRows.push_back({art_.racePlayerRows[k], cell});
  }
  out.sheet = cellOf(art_.raceSheet);
  out.fonts.assign(assets::kMenuFontDescriptors, render::menu::MenuRaceCellArt{}.byPacket);
  for (const assets::MenuFont& f : art_.fonts) {
    if (f.font.id < 0 || static_cast<std::size_t>(f.font.id) >= out.fonts.size()) continue;
    assets::MenuSprite grid;   // the font's pictures as a cell's, so that one rule sorts them by packet
    for (const assets::MenuFontPicture& p : f.pictures) grid.pictures.push_back(p.picture);
    out.fonts[static_cast<std::size_t>(f.font.id)] = cellOf(grid).byPacket;
  }
  // K8 R7: the menus' sprites by common packet (an exact race frame's uploads), the box's row and title plates, the course pictures.
  for (const assets::MenuSprite& s : art_.sprites) {
    out.menuSprites.push_back(cellOf(s).byPacket);
    render::TextureId info = render::kNoTexture;   // the information line's sheet: the picture its entry gives the sprite
    for (const assets::MenuPicture& p : s.pictures) {
      if (p.source >= 0 && static_cast<std::size_t>(p.source) < art_.sources.size() && art_.sources[static_cast<std::size_t>(p.source)].entry == art_.raceInfoSheetEntry && art_.raceInfoSheetEntry != 0)
        info = render::TextureId{static_cast<std::uint32_t>(render::kFirstHudTexture) + static_cast<std::uint32_t>(p.sheet)};
    }
    out.infoSheetSprites.push_back(info);
  }
  plateArt(out);
  out.courseNameSprite = art_.raceCourseNameSprite;
  for (const std::int32_t sheet : art_.raceCourseNames) out.courseNames.push_back(sheetId(sheet));
  out.courseSprite = art_.raceCourseSprite;
  for (const std::int32_t sheet : art_.raceCourses) out.courses.push_back(sheetId(sheet));
  out.glyphAdvances = tables.glyphAdvances;
  out.ringCosines = tables.ringCosines;
  out.colours = art_.colours.words;
  out.letterSqueeze = tables.letterSqueeze;
  if (letters != nullptr) {
    for (const assets::HudMesh& mesh : letters->glyphs) {   // the strips expanded into triangles (i, i + 1, i + 2), as the chip draws them
      render::menu::MenuLetterGlyphArt glyph;
      for (const assets::HudMeshStrip& strip : mesh) {
        for (std::size_t i = 0; i + 2 < strip.vertices.size(); ++i) {
          render::menu::MenuLetterTriangleArt t;
          for (std::size_t k = 0; k < 3; ++k) {
            t.x[k] = strip.vertices[i + k].x;
            t.y[k] = strip.vertices[i + k].y;
            t.colourIndex[k] = strip.vertices[i + k].colourIndex;
          }
          glyph.triangles.push_back(t);
        }
      }
      out.letters.push_back(std::move(glyph));
    }
  }
  layerArt_.race = std::move(out);
}

void MenuLayers::plateArt(render::menu::MenuRaceArt& out) const {
  out.box = render::menu::MenuRaceCellArt{art_.raceBox.x, art_.raceBox.y, art_.raceBox.width, art_.raceBox.height};
  out.boxPlates.clear();
  for (const std::int32_t sheet : art_.raceBoxPlates) out.boxPlates.push_back(sheetId(sheet));
}

void MenuLayers::usePlates() {
  plateArt(layerArt_.race);
}

void MenuLayers::useMenuSlots(std::uint32_t backdropEntry) {
  layerArt_.backdropSlots.clear();
  for (const assets::MenuSprite& s : art_.sprites) {
    std::array<render::TextureId, render::menu::kMenuSlots> slots;
    slots.fill(render::kNoTexture);
    for (const assets::MenuPicture& p : s.pictures) {
      if (p.source < 0 || static_cast<std::size_t>(p.source) >= art_.sources.size()) continue;
      const assets::MenuSource& source = art_.sources[static_cast<std::size_t>(p.source)];
      if (source.entry != backdropEntry || source.section < 0 || static_cast<std::uint32_t>(source.section) >= render::menu::kMenuSlots) continue;
      slots[static_cast<std::size_t>(source.section)] = sheetId(p.sheet);
    }
    layerArt_.backdropSlots.push_back(slots);
  }
}

// Const to its callers, yet it fills the figure's memo (`figure_->shape`) and the course card's (`courseCardMemo_`) through pointers: safe only because the layers are built on one thread (the `threads`
// setting reaches the car set's painters, not this). A build on another thread would need its own memos.
render::menu::MenuLayerResult MenuLayers::build(const view::MenuCallFrame& frame, float width) const {
  struct Building {   // (for the debug checks of the entry points that must not run beside a build)
    std::atomic<bool>& flag;
    explicit Building(std::atomic<bool>& f) : flag(f) { flag.store(true, std::memory_order_release); }
    ~Building() { flag.store(false, std::memory_order_release); }
  } building(building_);
  const view::MenuCallFrame plain = tables_.resolved(frame);
  const render::menu::MenuFigureShape* figure = figure_ != nullptr ? figure_->shape(plain) : nullptr;
  return render::menu::buildMenuLayer(plain, layerArt_, tables_.lookup(), width, lattice_ ? &latticeWords_ : nullptr, &previous_, &courseCardMemo_, figure);
}

void MenuLayers::setLoaded(const std::vector<std::uint32_t>& entries, std::uint64_t version) {
  assert(!building());   // (the picture's worker builds the layer between the ticks, never beside one)
  if (version == version_ && made_) return;
  version_ = version;
  loaded_ = entries;
  sent_.clear();   // a new load puts its own pictures in the chip
  applyResidency();
}

void MenuLayers::useMenuRelease(const assets::MenuRelease& menu) {
  useMenuSlots(menu.backdropEntry);
  hasResidency_ = true;
  deferred_ = menu.deferredSend;
  sendScreens_ = menu.deferredSendScreens;
  sendTable_ = menu.sendTable;
  sendLoads_ = menu.sendLoads;
  applyResidency();
}

assets::MenuRelease::SendTable sendTableOf(const std::vector<std::uint32_t>& loaded, assets::MenuRelease::SendTable table, const std::array<std::uint32_t, 2>& sendLoads) {
  for (auto at = loaded.rbegin(); at != loaded.rend(); ++at) {
    if (*at != 0 && std::find(sendLoads.begin(), sendLoads.end(), *at) != sendLoads.end()) {
      table.firstFile = *at;
      break;
    }
  }
  return table;
}

std::vector<std::uint32_t> residentFiles(const std::vector<std::uint32_t>& loaded, const std::array<std::uint32_t, 2>& deferred, bool sent) {
  std::vector<std::uint32_t> files;
  for (const std::uint32_t e : loaded) {
    const bool waits = e >= deferred[0] && e < deferred[0] + deferred[1];
    if (!waits || sent) files.push_back(e);
  }
  return files;
}

bool sendsDeferred(const std::array<std::uint32_t, 4>& screens, std::uint32_t screen) {
  return std::find(screens.begin(), screens.end(), screen) != screens.end();
}

std::vector<std::uint32_t> filesSentBy(const view::MenuCallFrame& frame, const assets::MenuRelease::SendTable& table) {
  std::vector<std::uint32_t> sent;
  if (table.firstFile == 0) return sent;
  for (const view::MenuCall& c : frame.calls) {
    const auto n = view::packet_writer::slotOf(c);
    if (!n) continue;
    const std::uint32_t slot = *n;
    if (slot >= table.firstSlot && slot - table.firstSlot < table.count) sent.push_back(table.firstFile + (slot - table.firstSlot));
  }
  return sent;
}

std::vector<std::uint32_t> sentLast(std::vector<std::uint32_t> files, const std::vector<std::uint32_t>& sent) {
  for (const std::uint32_t file : sent) {
    const auto at = std::find(files.begin(), files.end(), file);
    if (at != files.end()) std::rotate(at, at + 1, files.end());
  }
  return files;
}

// The files the sprites' pictures are picked from: what was loaded in its order, leaving out the deferred files unless a sending page runs, and the files the pages sent again last, in the order sent.
void MenuLayers::applyResidency() {
  const std::vector<std::uint32_t> files = hasResidency_ ? sentLast(residentFiles(loaded_, deferred_, deferredSent_), sent_) : loaded_;
  if (made_ && files == shown_) return;
  shown_ = files;
  remake(files);
}

void MenuLayers::observe(const view::MenuCallFrame& frame, std::uint32_t screen) {
  assert(!building());   // (as `setLoaded`)
  const bool sent = hasResidency_ && sendsDeferred(sendScreens_, screen);   // page-scoped: the deferred files are shown only while a sending page runs
  std::vector<std::uint32_t> sentFiles = hasResidency_ ? filesSentBy(frame, sendTableOf(loaded_, sendTable_, sendLoads_)) : std::vector<std::uint32_t>{};
  if (sentFiles.empty()) sentFiles = sent_;   // a tick that sends nothing leaves the chip as it was
  if (sent != deferredSent_ || sentFiles != sent_) {
    deferredSent_ = sent;
    sent_ = std::move(sentFiles);
    applyResidency();
  }
  previous_ = std::move(current_);
  if (previous_.screen != screen) previous_.pieces.clear();   // another screen's pieces are not these
  current_ = render::menu::rememberMenuAnchors(build(frame, render::menu::kScreenWidth).pieces, screen);
}

}  // namespace kamata::host
