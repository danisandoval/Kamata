#include "assets/menu/menu_art.h"

#include <algorithm>
#include <exception>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <vector>

#include "assets/hud/hud_font.h"
#include "assets/sprite_sheet.h"
#include "assets/r5_pack.h"
#include "assets/texture/chain_interpreter.h"
#include "assets/texture/course_chain.h"
#include "assets/texture/register_texture.h"
#include "core/fixed_split.h"

namespace kamata::assets {
namespace {

// The characters a font's glyph grid holds cells for (`kFontCharacters`, from the space).
constexpr std::int32_t kGlyphs = static_cast<std::int32_t>(kFontCharacters);

// The part of each register's texture the finders can look at (`RegisterRects`), read from both fills: what `texturesOf` keeps.
struct ReadTexture {
  bool readable = false;   // false: the register cannot be read from this source
  RegisterWindow zeros, ones;
};

// One source played into two whole memories (one filled with zeros, one with ones: a byte it wrote reads the same in both), with the blocks it wrote and the textures read from it so far. It lives on the
// thread that plays it, only while its pictures are found (`findPictures`).
struct PlayedSource {
  gs::ImageMemory zeros{0x00};
  gs::ImageMemory ones{0xFF};
  std::vector<bool> writtenBlock;   // by block of 256 bytes: the source wrote at least one byte in it
  std::map<std::uint64_t, ReadTexture> read;   // each register's part of the texture in each fill, read once
};

constexpr std::uint32_t kBlockBytes = 256;
constexpr std::size_t kNoShiftedSprite = ~std::size_t{0};
// The sources played at once: enough to keep every thread busy. What a played source keeps until the builder takes it is only its pictures' crops (`FoundPicture`); while it plays, a thread holds two 4 MB
// memories and the whole textures its pictures are found in (about 80 MB at most). Measured peaks of `kamatatool menu-art` (2026-11-20): 176 MB on 1 thread, 757 MB on 8, 1.96 GB on 32, for the time of
// the build only.
constexpr std::size_t kSourcesPerThreadAtOnce = 4;

// Whether the source wrote any byte of the memory a register's texture can lie in: from its base block, a row of the buffer's width (or the texture's, if wider) by the texture's height at the widest
// pixel (32 bits), wrapping at the memory's end as the chip's does. A texture none of whose blocks was written has no written cell, so the test is a safe way to skip reading it.
bool mayHaveWrittenCell(const PlayedSource& played, std::uint64_t texture) {
  const RegisterFields fields = parseTextureRegister(texture);
  const std::uint64_t width = std::max<std::uint64_t>(std::uint64_t{fields.widthIn64} * 64, std::uint64_t{1} << fields.widthLog2);
  const std::uint64_t blocks = std::min<std::uint64_t>(width * (std::uint64_t{1} << fields.heightLog2) * 4 / kBlockBytes + 1, played.writtenBlock.size());
  for (std::uint64_t b = 0; b < blocks; ++b) {
    if (played.writtenBlock[(fields.texelBlock + b) % played.writtenBlock.size()]) return true;
  }
  return false;
}

core::Outcome<std::vector<std::uint8_t>> chainOf(std::span<const std::uint8_t> bytes) { return extractChainGifStream(bytes, DirectCodes::Either); }

// Plays the chain `bytes` into both fills of `played` and notes which blocks it wrote.
core::Status playSource(std::span<const std::uint8_t> bytes, PlayedSource& played) {
  const auto stream = chainOf(bytes);
  if (!stream.ok()) return core::failed(stream.error);
  for (gs::ImageMemory* memory : {&played.zeros, &played.ones}) {
    gs::ChainInterpreter interpreter(*memory);
    if (const core::Status s = interpreter.play(stream.value); !s.ok()) return s;
  }
  const auto zeros = played.zeros.bytes(), ones = played.ones.bytes();
  played.writtenBlock.assign(zeros.size() / kBlockBytes, false);
  for (std::size_t i = 0; i < zeros.size(); ++i) {
    if (zeros[i] == ones[i]) played.writtenBlock[i / kBlockBytes] = true;
  }
  return core::done();
}

// The textures `texture` names in each fill of `played`, read once; null when the register cannot be read from it.
const ReadTexture* texturesOf(PlayedSource& played, const RegisterRects& rects, std::uint64_t texture) {
  const auto found = played.read.find(texture);
  if (found != played.read.end()) return found->second.readable ? &found->second : nullptr;
  const TextureRect wanted = rects.of(texture);
  auto zeros = readRegisterTextureRect(played.zeros, parseTextureRegister(texture), std::nullopt, wanted);
  auto ones = readRegisterTextureRect(played.ones, parseTextureRegister(texture), std::nullopt, wanted);
  ReadTexture& slot = played.read[texture];
  if (zeros.ok() && ones.ok()) {
    slot.readable = true;
    slot.zeros = std::move(zeros.value);
    slot.ones = std::move(ones.value);
  }
  return slot.readable ? &slot : nullptr;
}

using SheetKey = std::tuple<std::int32_t, std::uint64_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t>;   // source, register and the rectangle

// The tables a source's pictures are found for: the menus' sprites, the race side's, the race sheet, the one sprite of a race upload.
enum class SpriteTable : std::uint8_t { Menu, Race, RaceSheet, Upload };

// One picture a source gives, found on the thread that played it (`findPictures`): what it is the picture of, and the rectangle of the register's texture it is, cropped from the zero fill. The crops are all
// that is kept of a played source, so that many can wait for their turn in little memory.
struct FoundPicture {
  enum class Kind : std::uint8_t { Picture, Strip, Column, Font } kind;
  SpriteTable table = SpriteTable::Menu;   // a sprite's table (not a font's)
  std::size_t index = 0;                   // the sprite's place in its table, or the font's in the art's fonts
  std::int32_t extent = 0;                 // a strip's width, a column's rows, a font's written glyphs
  std::uint64_t texture = 0;
  std::int32_t u = 0, v = 0, width = 0, height = 0;
  CpuTexture picture;
};

// What the builder looks at, read-only while the sources are played: the tables' records and the fonts.
struct FinderTables {
  std::span<const MenuSprite> menu, race, raceSheet;
  std::span<const MenuFont> fonts;
  std::size_t shifted = kNoShiftedSprite;   // the menus' sprite whose picture is a strip
  std::uint32_t shiftedCells = 0;
  std::span<const MenuRelease::CellColumn> columns;
};

// The rectangles the finders below look at, by register: the sprites' cells (the shifted sprite's whole row of cells), the columns' runs down to `rows`, the fonts' glyph grids. The same rectangles the
// finders test and crop, so a finder never asks for a texel that was not read.
RegisterRects rectsOf(const FinderTables& tables) {
  RegisterRects rects;
  const auto sprites = [&](std::span<const MenuSprite> list, std::size_t shifted, std::uint32_t shiftedCells) {
    for (std::size_t i = 0; i < list.size(); ++i) {
      const SpriteRecord& r = list[i].record;
      if (r.width <= 0 || r.height <= 0) continue;
      const std::int32_t cells = (i == shifted && shiftedCells > 1) ? static_cast<std::int32_t>(shiftedCells) : 1;
      rects.include(r.texture, r.u, r.v, std::int64_t{r.width} * cells, r.height);
    }
  };
  sprites(tables.menu, tables.shifted, tables.shiftedCells);
  sprites(tables.race, kNoShiftedSprite, 0);
  sprites(tables.raceSheet, kNoShiftedSprite, 0);
  for (const MenuRelease::CellColumn& column : tables.columns) {
    if (column.rows == 0 || column.sprite >= tables.menu.size()) continue;
    const SpriteRecord& r = tables.menu[column.sprite].record;
    if (r.width <= 0 || r.height <= 0) continue;
    rects.include(r.texture, r.u, r.v, r.width, std::int64_t{r.height} * column.rows);
  }
  for (const MenuFont& font : tables.fonts) {
    const std::int32_t rows = (kGlyphs + font.font.cellsPerRow - 1) / font.font.cellsPerRow;
    rects.include(font.font.texture, font.font.u, font.font.v, font.font.cellsPerRow * font.font.cellWidth, rows * font.font.cellHeight);
  }
  return rects;
}

void found(std::vector<FoundPicture>& out, FoundPicture::Kind kind, SpriteTable table, std::size_t index, std::int32_t extent, std::uint64_t texture, const RegisterWindow& from, std::int32_t u, std::int32_t v,
           std::int32_t width, std::int32_t height) {
  out.push_back({kind, table, index, extent, texture, u, v, width, height, cropTexture(from, u, v, width, height)});
}

// One picture per source that writes a sprite's cell and its palette, for each sprite of `sprites`; `shifted` names the one sprite whose picture is a strip (none: ~0).
void findSprites(PlayedSource& played, const RegisterRects& rects, SpriteTable table, std::span<const MenuSprite> sprites, std::size_t shifted, std::uint32_t shiftedCells, std::vector<FoundPicture>& out) {
  for (std::size_t i = 0; i < sprites.size(); ++i) {
    const SpriteRecord& r = sprites[i].record;
    if (r.width <= 0 || r.height <= 0) continue;
    if (!mayHaveWrittenCell(played, r.texture)) continue;
    const auto* textures = texturesOf(played, rects, r.texture);
    if (textures == nullptr || !cellWritten(textures->zeros, textures->ones, r)) continue;
    if (i == shifted && shiftedCells > 1) {   // the game moves this sprite's frame along its row: its picture is the row, never the one cell; every cell of the row must be written by the source
      bool whole = true, ended = false;   // the written cells must run on from the first without a hole; the cells after them are blank (index 0)
      for (std::uint32_t k = 1; k < shiftedCells && whole; ++k) {
        SpriteRecord cell = r;
        cell.u = static_cast<std::int16_t>(r.u + static_cast<std::int32_t>(k) * r.width);
        const bool written = cellWritten(textures->zeros, textures->ones, cell);
        whole = !(written && ended);
        ended = ended || !written;
      }
      if (!whole) continue;
      const std::int32_t stripWidth = r.width * static_cast<std::int32_t>(shiftedCells);
      found(out, FoundPicture::Kind::Strip, table, i, stripWidth, r.texture, textures->zeros, r.u, r.v, stripWidth, r.height);
      continue;
    }
    found(out, FoundPicture::Kind::Picture, table, i, 0, r.texture, textures->zeros, r.u, r.v, r.width, r.height);
  }
}

// The column pictures of the sprites drawn a cell at a time down their sheet (`MenuRelease::cellColumns`): from each source that writes the sprite's own cell, the run of written cells down from it (at most
// `rows`). Whether the run is the column's height is the builder's to say (`commit`: the first source's run).
void findColumns(PlayedSource& played, const RegisterRects& rects, std::span<const MenuSprite> sprites, std::span<const MenuRelease::CellColumn> columns, std::vector<FoundPicture>& out) {
  for (const MenuRelease::CellColumn& column : columns) {
    if (column.rows == 0 || column.sprite >= sprites.size()) continue;
    const SpriteRecord& r = sprites[column.sprite].record;
    if (r.width <= 0 || r.height <= 0 || !mayHaveWrittenCell(played, r.texture)) continue;
    const auto* textures = texturesOf(played, rects, r.texture);
    if (textures == nullptr) continue;
    std::int32_t rows = 0;
    for (std::uint32_t k = 0; k < column.rows; ++k) {
      SpriteRecord cell = r;
      cell.v = static_cast<std::int16_t>(r.v + static_cast<std::int32_t>(k) * r.height);
      if (static_cast<std::uint32_t>(cell.v + cell.height) > textures->zeros.fullHeight || !cellWritten(textures->zeros, textures->ones, cell)) break;
      ++rows;
    }
    if (rows == 0) continue;
    found(out, FoundPicture::Kind::Column, SpriteTable::Menu, column.sprite, rows, r.texture, textures->zeros, r.u, r.v, r.width, r.height * rows);
  }
}

void findFonts(PlayedSource& played, const RegisterRects& rects, std::span<const MenuFont> fonts, std::vector<FoundPicture>& out) {
  for (std::size_t f = 0; f < fonts.size(); ++f) {
    const HudFont& font = fonts[f].font;
    const std::int32_t rows = (kGlyphs + font.cellsPerRow - 1) / font.cellsPerRow;
    const std::int32_t gridWidth = font.cellsPerRow * font.cellWidth, gridHeight = rows * font.cellHeight;
    if (!mayHaveWrittenCell(played, font.texture)) continue;
    const auto* textures = texturesOf(played, rects, font.texture);
    if (textures == nullptr) continue;
    std::int32_t written = 0;
    for (std::int32_t c = 0; c < kGlyphs; ++c) {
      SpriteRecord cell;
      cell.texture = font.texture;
      cell.u = static_cast<std::int16_t>(font.u + (c % font.cellsPerRow) * font.cellWidth);
      cell.v = static_cast<std::int16_t>(font.v + (c / font.cellsPerRow) * font.cellHeight);
      cell.width = static_cast<std::int16_t>(font.cellWidth);
      cell.height = static_cast<std::int16_t>(font.cellHeight);
      written += cellWritten(textures->zeros, textures->ones, cell) ? 1 : 0;
    }
    if (written == 0) continue;
    found(out, FoundPicture::Kind::Font, SpriteTable::Menu, f, written, font.texture, textures->zeros, font.u, font.v, gridWidth, gridHeight);
  }
}

// Every picture one source gives, in the order the builder takes them (the menus' sprites, their columns, the race side's sprites, the race sheet, the fonts).
std::vector<FoundPicture> findPictures(PlayedSource& played, const RegisterRects& rects, const FinderTables& tables) {
  std::vector<FoundPicture> out;
  findSprites(played, rects, SpriteTable::Menu, tables.menu, tables.shifted, tables.shiftedCells, out);
  findColumns(played, rects, tables.menu, tables.columns, out);
  findSprites(played, rects, SpriteTable::Race, tables.race, kNoShiftedSprite, 0, out);
  findSprites(played, rects, SpriteTable::RaceSheet, tables.raceSheet, kNoShiftedSprite, 0, out);
  findFonts(played, rects, tables.fonts, out);
  return out;
}

// The pictures found, made the art's, one source after another in the sources' order: each rectangle of a source becomes a sheet once.
struct Builder {
  MenuArt& art;
  std::map<SheetKey, std::int32_t> known;

  std::int32_t intern(std::int32_t source, FoundPicture& f) {
    const SheetKey key{source, f.texture, f.u, f.v, f.width, f.height};
    const auto existing = known.find(key);
    if (existing != known.end()) return existing->second;
    art.sheets.push_back(sheetOfTexture(f.picture));
    return known[key] = static_cast<std::int32_t>(art.sheets.size()) - 1;
  }

  MenuSprite& spriteOf(const FoundPicture& f) {
    switch (f.table) {
      case SpriteTable::Race: return art.raceSprites[f.index];
      case SpriteTable::RaceSheet: return art.raceSheet;
      default: return art.sprites[f.index];
    }
  }

  void commit(std::int32_t source, std::vector<FoundPicture>& pictures) {
    for (FoundPicture& f : pictures) {
      switch (f.kind) {
        case FoundPicture::Kind::Picture: spriteOf(f).pictures.push_back({source, intern(source, f)}); break;
        case FoundPicture::Kind::Strip: {
          MenuSprite& sprite = spriteOf(f);
          sprite.stripWidth = f.extent;
          sprite.strips.push_back({source, intern(source, f)});
          break;
        }
        case FoundPicture::Kind::Column: {   // a source whose run differs from the first one's is left out (one height for the sprite's column)
          MenuSprite& sprite = spriteOf(f);
          if (sprite.columnRows != 0 && f.extent != sprite.columnRows) break;
          sprite.columnRows = f.extent;
          sprite.columns.push_back({source, intern(source, f)});
          break;
        }
        case FoundPicture::Kind::Font: art.fonts[f.index].pictures.push_back({{source, intern(source, f)}, f.extent}); break;
      }
    }
  }
};

}  // namespace

core::Outcome<std::vector<MenuSource>> menuSources(R5Archive& archive, const ReleaseInfo& release) {
  using Result = core::Outcome<std::vector<MenuSource>>;
  std::vector<MenuSource> sources;
  for (const std::uint32_t entry : release.menu.pictureEntries) sources.push_back({entry, -1});
  // An entry that is one chain is a source; a pack gives a source for each section that is a chain .
  const auto addEntry = [&](std::uint32_t entry) -> core::Status {
    const auto bytes = archive.readUnpacked(entry);
    if (!bytes.ok()) return core::failed("entry " + std::to_string(entry) + ": " + bytes.error);
    if (chainOf(bytes.value).ok()) {
      sources.push_back({entry, -1});
      return core::done();
    }
    const auto count = r5PackSectionCount(bytes.value);
    if (!count.ok()) return core::done();   // neither a chain nor a pack: no picture in it
    for (std::uint32_t s = 0; s < count.value; ++s) {
      const auto section = r5PackSection(bytes.value, s);
      if (section.ok() && chainOf(section.value).ok()) sources.push_back({entry, static_cast<std::int32_t>(s)});
    }
    return core::done();
  };
  for (const std::uint32_t entry : {release.menu.backdropEntry, release.hud.commonEntry}) {
    if (const core::Status s = addEntry(entry); !s.ok()) return Result::failure(s.error);
  }
  for (const auto& [first, count] : release.menu.screenLoads) {
    for (std::uint32_t entry = first; entry < first + count; ++entry) {
      if (const core::Status s = addEntry(entry); !s.ok()) return Result::failure(s.error);
    }
  }
  return Result::success(std::move(sources));
}

namespace {

// The sprite tables, the fonts, the colours and the list of sources, read from the executable and the archive.
core::Status readArtTables(GameFiles& game, const ExecutableImage& image, const ReleaseInfo& release, MenuArt& art) {
  auto sprites = readSpriteRecords(image, release.menu.spriteTable, release.menu.spriteCount);
  if (!sprites.ok()) return core::failed(sprites.error);
  art.sprites.resize(sprites.value.size());
  for (std::size_t i = 0; i < sprites.value.size(); ++i) art.sprites[i].record = sprites.value[i];
  auto raceSprites = readSpriteRecords(image, release.hud.signPanelRows, release.menu.race.spriteCount);
  if (!raceSprites.ok()) return core::failed("the race-side sprite table: " + raceSprites.error);
  for (const SpriteRecord& r : raceSprites.value) {
    MenuSprite sprite;
    sprite.record = r;
    art.raceSprites.push_back(std::move(sprite));
  }
  art.raceSheet.record.texture = release.menu.race.sheetRegister;
  art.raceSheet.record.width = release.menu.race.sheetWidth;
  art.raceSheet.record.height = release.menu.race.sheetHeight;
  if (release.menu.race.boxRow != 0) {
    auto box = readSpriteRecords(image, release.hud.spriteTable, release.hud.spriteCount);
    if (!box.ok()) return core::failed("the HUD's sprite table: " + box.error);
    if (release.menu.race.boxRow >= box.value.size()) return core::failed("the race-side box row is past the HUD's sprite table");
    art.raceBox = box.value[release.menu.race.boxRow];
    for (const std::uint32_t row : release.menu.race.resultBoxRows) {   // the results' boxes: rows after the race-side table's, resolved like them (by the common file's packets)
      if (row == 0) continue;
      if (row >= box.value.size()) return core::failed("a results box row is past the HUD's sprite table");
      MenuSprite sprite;
      sprite.record = box.value[row];
      art.raceResultBoxRows.push_back(row);
      art.raceSprites.push_back(std::move(sprite));
    }
    const MenuRaceRelease::PlayerFiles& player = release.menu.race.playerFiles;
    for (std::uint32_t row = player.firstRow; row < player.firstRow + player.rowCount; ++row) {   // the music player's boxes and tiles: resolved like them (by the files its packet writer sends)
      if (row >= box.value.size()) return core::failed("a music player's box row is past the HUD's sprite table");
      MenuSprite sprite;
      sprite.record = box.value[row];
      art.racePlayerRows.push_back(row);
      art.raceSprites.push_back(std::move(sprite));
    }
  }
  for (std::int32_t id = 0; id < kMenuFontDescriptors; ++id) {
    auto font = readHudFont(image, release.hud, id);
    if (!font.ok()) return core::failed(font.error);
    if (font.value.texture != 0) art.fonts.push_back({font.value, {}});   // (descriptors 9 and 12 hold no register: the executable leaves them empty)
  }
  auto colours = readMenuColours(game.archive(), release.menu);
  if (!colours.ok()) return core::failed(colours.error);
  art.colours = std::move(colours.value);
  auto sources = menuSources(game.archive(), release);
  if (!sources.ok()) return core::failed(sources.error);
  art.sources = std::move(sources.value);
  return core::done();
}

// Each source's chain: its entry read once (a pack's sources are its sections, next to each other in the list). Every entry's unpacked bytes are kept for the whole build (some 20 MB, the backdrops' 2 MB and
// the screens' 4 MB packs the largest), beside, on each thread, the source it plays (two 4 MB memories and the textures its pictures are found in) and the batch's crops. `chains` has a slot for each source and
// looks into `entries`, which the caller keeps.
core::Status readSourceChains(GameFiles& game, const MenuArt& art, std::map<std::uint32_t, std::vector<std::uint8_t>>& entries, std::vector<std::span<const std::uint8_t>>& chains) {
  for (std::size_t i = 0; i < art.sources.size(); ++i) {
    const MenuSource source = art.sources[i];
    auto found = entries.find(source.entry);
    if (found == entries.end()) {
      auto bytes = game.archive().readUnpacked(source.entry);
      if (!bytes.ok()) return core::failed("entry " + std::to_string(source.entry) + ": " + bytes.error);
      found = entries.emplace(source.entry, std::move(bytes.value)).first;
    }
    chains[i] = found->second;
    if (source.section >= 0) {
      const auto section = r5PackSection(found->second, static_cast<std::uint32_t>(source.section));
      if (!section.ok()) return core::failed("entry " + std::to_string(source.entry) + ": " + section.error);
      chains[i] = section.value;
    }
  }
  return core::done();
}

// The sources are played a batch at a time on `threads` threads, each source into memories of its own (the playing of one never sees another's), and what each gives is found on the thread that played
// it, keeping only the crops (`findPictures`). The builder then takes the batch's pictures one source after another in their order, so the art is the same for every thread count (core/fixed_split.h).
core::Status playSources(const MenuArt& art, const std::vector<std::span<const std::uint8_t>>& chains, const RegisterRects& rects, const FinderTables& tables, Builder& builder, unsigned threads,
                         std::stop_token stop) {
  const std::size_t batch = std::max<std::size_t>(1, threads) * kSourcesPerThreadAtOnce;
  for (std::size_t first = 0; first < art.sources.size(); first += batch) {
    if (stop.stop_requested()) return core::failed(kMenuArtStopped);
    const std::size_t count = std::min(batch, art.sources.size() - first);
    std::vector<std::vector<FoundPicture>> pictures(count);
    std::vector<std::string> errors(count);
    // Each thread takes the next source not yet taken (`core::runPulled`): the sources differ in cost by far more than their sizes say (fixed blocks gave 6.0 s on 8 threads, this 3.3 s), and a source writes
    // only its own slot, so the order of taking changes nothing.
    core::runPulled(count, threads, [&](std::size_t k) {
      try {   // the work must not throw (core/fixed_split.h): two whole memories a source can fail to allocate
        auto played = std::make_unique<PlayedSource>();   // two 4 MB memories: on the heap, not the worker's stack
        if (const core::Status s = playSource(chains[first + k], *played); !s.ok()) {
          errors[k] = s.error;
          return;
        }
        pictures[k] = findPictures(*played, rects, tables);
      } catch (const std::exception& e) {
        errors[k] = e.what();
      }
    });
    for (std::size_t k = 0; k < count; ++k) {
      const MenuSource source = art.sources[first + k];
      if (!errors[k].empty()) return core::failed("source " + std::to_string(source.entry) + "/" + std::to_string(source.section) + ": " + errors[k]);
      builder.commit(static_cast<std::int32_t>(first + k), pictures[k]);
    }
  }
  return core::done();
}

// The race's own uploads the race-side pages show (K8 R7): one record's cell from one entry (a chain, or `section` of a pack); interned under a source number past the menus' own (the key only keeps the sheets apart).
// -1 when the upload does not write the cell (or is not a chain: that race's picture draws nothing). Played on the threads like the sources, and built in their order.
enum class RacePicture { Plate, Course, CourseName };
struct RaceUpload {
  std::uint32_t entry;
  std::int32_t section;
  SpriteRecord record;
  RacePicture kind;
  std::vector<std::uint8_t> bytes;
  std::vector<FoundPicture> pictures;   // the record's picture, when the entry (or its section) is a chain that writes its cell
  std::string error;    // an exception the play threw (memory): the build fails. A chain that does not play is not an error: `chain` stays false and the picture draws nothing
};

// The uploads the race release names: the title plates (when the box is known), then the course files; the race's course sprite and info sheet are noted in the art.
std::vector<RaceUpload> planRaceUploads(MenuArt& art, const MenuRaceRelease& race) {
  std::vector<RaceUpload> uploads;
  if (art.raceBox.width > 0) {
    for (std::uint32_t k = 0; k < race.boxPlateCount; ++k) uploads.push_back({race.boxPlateFirst + k, -1, art.raceBox, RacePicture::Plate, {}});
  }
  if (race.courseFileCount > 0) art.raceCourseSprite = race.courseSprite;
  if (race.courseFileCount > 0) art.raceCourseNameSprite = race.courseNameSprite;
  art.raceInfoSheetEntry = race.infoSheetEntry;
  for (std::uint32_t course = 0; course < race.courseFileCount; ++course) {
    const std::uint32_t sprite = race.courseSprite + course % 7;
    if (sprite >= art.sprites.size()) break;
    uploads.push_back({race.courseFileFirst + course, static_cast<std::int32_t>(race.courseFileSection), art.sprites[sprite].record, RacePicture::Course, {}});
    if (race.courseNameSprite < art.sprites.size())
      uploads.push_back({race.courseFileFirst + course, static_cast<std::int32_t>(race.courseNameSection), art.sprites[race.courseNameSprite].record, RacePicture::CourseName, {}});
  }
  return uploads;
}

core::Status readUploadBytes(GameFiles& game, std::vector<RaceUpload>& uploads) {
  std::uint32_t previous = ~0u;
  std::vector<std::uint8_t> file;
  for (RaceUpload& upload : uploads) {
    if (upload.entry != previous) {
      auto bytes = game.archive().readUnpacked(upload.entry);
      if (!bytes.ok()) return core::failed("race art entry " + std::to_string(upload.entry) + ": " + bytes.error);
      file = std::move(bytes.value);
      previous = upload.entry;
    }
    if (upload.section < 0) {
      upload.bytes = std::move(file);
    } else {
      const auto part = r5PackSection(file, static_cast<std::uint32_t>(upload.section));
      if (part.ok()) upload.bytes.assign(part.value.begin(), part.value.end());
    }
  }
  return core::done();
}

// Plays each upload on the threads and finds its picture; each writes only its own record.
void playUploads(std::vector<RaceUpload>& uploads, unsigned threads) {
  core::runPulled(uploads.size(), threads, [&](std::size_t k) {
    RaceUpload& upload = uploads[k];
    try {   // the work must not throw
      if (upload.bytes.empty()) return;
      auto played = std::make_unique<PlayedSource>();
      if (!playSource(upload.bytes, *played).ok()) return;   // not a chain: that race's picture draws nothing
      MenuSprite one;
      one.record = upload.record;
      const RegisterRects uploadRects = rectsOf(FinderTables{std::span<const MenuSprite>(&one, 1), {}, {}, {}, kNoShiftedSprite, 0, {}});
      findSprites(*played, uploadRects, SpriteTable::Upload, std::span<const MenuSprite>(&one, 1), kNoShiftedSprite, 0, upload.pictures);
    } catch (const std::exception& e) {
      upload.error = e.what();
    }
    upload.bytes = {};   // played: the entry's bytes are not needed again
  });
}

// The uploads' pictures made the art's, in the uploads' order: the plates' sheets, then the courses'.
core::Status internUploads(MenuArt& art, Builder& builder, std::vector<RaceUpload>& uploads) {
  std::int32_t key = static_cast<std::int32_t>(art.sources.size());
  for (RaceUpload& upload : uploads) {
    if (!upload.error.empty()) return core::failed(std::string(upload.kind == RacePicture::Plate ? "the title plate: " : "the course file: ") + upload.error);
    const std::int32_t sheet = upload.pictures.empty() ? -1 : builder.intern(key, upload.pictures.front());
    ++key;
    switch (upload.kind) {
      case RacePicture::Plate: art.raceBoxPlates.push_back(sheet); break;
      case RacePicture::Course: art.raceCourses.push_back(sheet); break;
      case RacePicture::CourseName: art.raceCourseNames.push_back(sheet); break;
    }
    upload.pictures = {};
  }
  return core::done();
}

}  // namespace

core::Outcome<MenuArt> buildMenuArt(GameFiles& game, const ExecutableImage& image, unsigned threads, std::stop_token stop) {
  using Result = core::Outcome<MenuArt>;
  const ReleaseInfo& release = game.release();
  MenuArt art;
  if (const core::Status s = readArtTables(game, image, release, art); !s.ok()) return Result::failure(s.error);

  std::map<std::uint32_t, std::vector<std::uint8_t>> entries;
  std::vector<std::span<const std::uint8_t>> chains(art.sources.size());
  if (const core::Status s = readSourceChains(game, art, entries, chains); !s.ok()) return Result::failure(s.error);

  const FinderTables tables{art.sprites, art.raceSprites, std::span<const MenuSprite>(&art.raceSheet, 1), art.fonts, release.menu.shiftedSprite, release.menu.shiftedSpriteCells, release.menu.cellColumns};
  const RegisterRects rects = rectsOf(tables);
  Builder builder{art, {}};
  if (const core::Status s = playSources(art, chains, rects, tables, builder, threads, stop); !s.ok()) return Result::failure(s.error);
  std::vector<RaceUpload> uploads = planRaceUploads(art, release.menu.race);
  if (const core::Status s = readUploadBytes(game, uploads); !s.ok()) return Result::failure(s.error);
  if (stop.stop_requested()) return Result::failure(kMenuArtStopped);
  // Keep the existing sheet indices stable while reading both sections of each course together.
  std::stable_partition(uploads.begin(), uploads.end(), [](const RaceUpload& u) { return u.kind != RacePicture::CourseName; });
  playUploads(uploads, threads);
  if (const core::Status s = internUploads(art, builder, uploads); !s.ok()) return Result::failure(s.error);
  const std::uint32_t modeSprite = release.menu.modePictureSprite;
  // The mode pictures' sprite takes its picture from the texture buffer that `0x274428` fills at run time (`decodeModePicture`); the cell it names is also written by other sources (a backdrop, a banner), whose
  // pictures are not its own: it has none here, and draws nothing until a picture is given for it (a missing picture is empty, never another one).
  if (modeSprite != 0 && modeSprite < art.sprites.size()) art.sprites[modeSprite].pictures.clear();   // 0 is "not set" (sprite 0 is the glyph sheet)
  return Result::success(std::move(art));
}

}  // namespace kamata::assets
