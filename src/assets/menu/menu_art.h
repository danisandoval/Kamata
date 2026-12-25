#pragma once
// The menus' pictures, made from the user's disc (docs/formats/MENU_ART.md 1 and 4; D55: once, at load): the executable's sprite table and fonts, and for each the pictures the game's uploads give
// it. A sprite's register names a place in the chip's memory; which file's upload puts a picture there depends on the screen (the sheet at block 0x1A80 is entry 525, 758 or 759 or one of
// the 24 backdrops, by the screen), so the art keeps every source that writes a sprite's cell, in the order of `MenuArt::sources`, and the screen's own list of loaded sources picks one. Plain CPU data
// with no disc in it (`RgbaSheet` is the pictures' type, shared with the HUD).
#include <cstdint>
#include <stop_token>
#include <vector>

#include "assets/game_files.h"
#include "assets/hud/hud_font.h"
#include "assets/sprite_sheet.h"
#include "assets/menu/menu_colours.h"
#include "assets/menu/menu_font.h"

namespace kamata::assets {

// One upload the menus' loader sends: the archive entry, and `section` of it when the entry is a pack (-1 when the entry is one chain). The sources are played one at a time, each into a memory of its own.
struct MenuSource {
  std::uint32_t entry = 0;
  std::int32_t section = -1;
};

// A picture a source gives: the source (an index of `MenuArt::sources`) and the picture (an index of `MenuArt::sheets`).
struct MenuPicture {
  std::int32_t source = 0;
  std::int32_t sheet = 0;
};

// An entry of the sprite table: its record (the register as the executable holds it, the offset, the cell) and the pictures of its cell, one per source that writes the cell and its palette (a
// sheet of the size of the cell). Empty for a sprite no source of the list writes.
struct MenuSprite {
  SpriteRecord record;
  std::vector<MenuPicture> pictures;
  // For the sprite the game shifts in place (`MenuRelease::shiftedSprite`): its pictures are the sources' strips of `MenuRelease::shiftedSpriteCells` cells from the sprite's cell (`stripWidth` texels wide, as
  // high as the cell), and `pictures` stays empty (one cell is not what the game shows). Empty for every other sprite.
  std::vector<MenuPicture> strips;
  std::int32_t stripWidth = 0;
  // For a sprite drawn a cell at a time down its sheet (`MenuRelease::cellColumns`, `0x24C208`): the sources' columns of the cells from the sprite's own, `columnRows` cells high (the run of written cells of
  // the first source that writes any). Empty for every other sprite; `pictures` is filled as for any sprite.
  std::vector<MenuPicture> columns;
  std::int32_t columnRows = 0;
};

// A font of the text routine with the pictures of its glyph grid: the whole grid (`cellsPerRow` cells wide, as many rows as the 0x60 characters need), one per source that writes at least one glyph cell
// and its palette, with how many of the 0x60 characters' cells the source writes.
struct MenuFontPicture {
  MenuPicture picture;
  std::int32_t writtenCharacters = 0;
};
struct MenuFont {
  HudFont font;                          // `sheet` is -1: the pictures are below
  std::vector<MenuFontPicture> pictures;
};

struct MenuArt {
  std::vector<MenuSource> sources;
  std::vector<RgbaSheet> sheets;
  std::vector<MenuSprite> sprites;       // by the original's sprite index
  std::vector<MenuFont> fonts;           // the descriptors with a texture, by descriptor
  MenuColours colours;
  // The race-side screens' sprites (K8 R6, MENU_ART.md 11): the rows of the table `HudRelease::signPanelRows` (`0x25B868`, `0x25B028`), resolved like `sprites` (every source that writes the cell and its
  // palette), and the sheet of the scrolling text and the digits (`MenuRaceRelease::sheetRegister`: the rectangle from its corner, as one more record).
  std::vector<MenuSprite> raceSprites;
  // The HUD rows of the results' boxes (`MenuRaceRelease::resultBoxRows`), in order: their records follow the table's rows in `raceSprites`, and the player's rows (`racePlayerRows`) follow them
  // (`raceSprites`: the table's rows, the results', the player's).
  std::vector<std::uint32_t> raceResultBoxRows;
  // K8 music player: the HUD rows of the player's boxes and tiles (`MenuRaceRelease::playerFiles`), in order: their records follow the results' rows in `raceSprites` (the last `racePlayerRows.size()` entries).
  std::vector<std::uint32_t> racePlayerRows;
  MenuSprite raceSheet;
  // The row of the HUD's sprite table the race-side pages' box `0x252CC0` draws (K8 R7, `MenuRaceRelease::boxRow`: the title over the class line; no record, width 0, when the release names none) and its picture in
  // each title plate the race's loader may load into it (`boxPlateFirst + k`: an index of `sheets`, -1 for a plate that does not write the row's cell). The menus' own sources are not searched: the race loads one plate.
  SpriteRecord raceBox;
  std::vector<std::int32_t> raceBoxPlates;
  // The course picture of the race-side pages (K8 R7, `MenuRaceRelease::courseFile*`): by course, the menus' sprite `courseSprite + course % 7` cut from the course file's section (an index of `sheets`, -1 for none).
  std::vector<std::int32_t> raceCourses;
  std::vector<std::int32_t> raceCourseNames;   // results headings by course, same sheet convention
  std::uint32_t raceCourseNameSprite = ~0u;
  std::uint32_t raceCourseSprite = ~0u;
  std::uint32_t raceInfoSheetEntry = 0;   // the entry of `sources` the race's information line sends (`MenuRaceRelease::infoSheetEntry`; 0: none)
};

// The sources the menus' loader (`0x24C838`, `0x25AA78`) sends, in the order of its lists: entries 515, 760, 761, 525, 757, 758 and 759 (each one chain), the 24 backdrops of entry 681 (a section each)
// and the sections of the common file `HudRelease::commonEntry` that are chains.
core::Outcome<std::vector<MenuSource>> menuSources(R5Archive& archive, const ReleaseInfo& release);

// Reads the tables and plays every source, on `threads` threads (the art is the same for every count: the sources are built in their order). Fails, saying which source or table and why, or `kMenuArtStopped`
// when `stop` was asked for (looked at between batches: a program that ends while the menus load in the background does not wait for the whole build).
core::Outcome<MenuArt> buildMenuArt(GameFiles& game, const ExecutableImage& image, unsigned threads = 1, std::stop_token stop = {});
inline constexpr const char* kMenuArtStopped = "the menus' pictures: stopped";

}  // namespace kamata::assets
