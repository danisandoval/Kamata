#pragma once
// What the menus' layer builder needs of the game's art, as plain data (docs/formats/MENU_ART.md): where each sprite and each glyph is on its picture. The pictures themselves are the renderer's
// (a `TextureId` names one); the host makes this from `assets::MenuArt` and hands the pictures over by the same ids. The builder includes no `assets` header.
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "render/frontend/texture_id.h"
#include "render/menu/course_card_view.h"
#include "render/menu/menu_ending_cards.h"
#include "render/menu/menu_ending_layer.h"
#include "render/menu/menu_intro_layer.h"
#include "render/menu/menu_lattice.h"

namespace kamata::render::menu {

// A sprite of the executable's table (`0x24C0D8`'s): the offset it is drawn at and its cell's size. Its picture is the cell alone, so the quad's texture range is the whole picture.
struct MenuSpriteArt {
  std::int16_t x = 0, y = 0;
  std::int16_t width = 0, height = 0;
  TextureId texture = kNoTexture;   // kNoTexture: no picture was found for it; the builder draws nothing and counts it
  // For the sprite whose frame the game shifts along its row (a call's `extra[0]` is the shift in pixels): the row of cells from the sprite's own, `stripWidth` texels wide. Without it a call with a shift draws
  // nothing (the sprite's own cell is not the picture the game shows) and is counted.
  TextureId strip = kNoTexture;
  std::int16_t stripWidth = 0;
  // For a sprite drawn a cell at a time down its sheet (`0x24C208`, view::sprite_cell_packet): the column of `columnRows` cells from the sprite's own. Without it such a call draws nothing and is counted.
  TextureId column = kNoTexture;
  std::int16_t columnRows = 0;
};

// A font of the text routine (`0x250458`): the glyph grid on its picture (the picture is the grid alone: `cellsPerRow` cells across, as many rows as the 0x60 characters need) and the advances.
struct MenuFontArt {
  std::int16_t cellWidth = 0, cellHeight = 0, cellsPerRow = 0;
  std::array<std::uint8_t, 0x60> advance{};   // by character - 0x20: how far the next glyph starts
  TextureId texture = kNoTexture;             // kNoTexture: the font has no picture
};

// The dot lattice's inputs that are the game's own data: the oval picture's size and the constants of the code; `texture` names the oval picture itself (the host uploads it: the lattice's texture cut to its cell, `assets::readLatticeArt`).
struct MenuLatticeArt {
  std::uint32_t ovalWidth = 0, ovalHeight = 0;   // the oval picture's size in texels (the vertices' texture coordinates are texels of it)
  LatticeConstants constants;
  TextureId texture = kNoTexture;   // kNoTexture: no lattice is drawn
};

// The 3D letters' (`0x259420`, docs/formats/MENU_LETTERS.md) glyphs as the pack holds them: triangles (the strips expanded) with their corners in sixteenths of the glyph's unit and a colour index per corner,
// by character - 0x21; the advance of each character (- 0x20) and the word the width routine reads for the terminator. A font with no glyphs draws nothing.
struct MenuLetterTriangleArt {
  std::array<std::int16_t, 3> x{}, y{};
  std::array<std::uint16_t, 3> colourIndex{};
};
struct MenuLetterGlyphArt {
  std::vector<MenuLetterTriangleArt> triangles;
};
struct MenuLetterFontArt {
  std::vector<MenuLetterGlyphArt> glyphs;
  std::array<float, 95> advance{};
  float terminatorAdvance = 0.0f;
};
struct MenuLettersArt {
  std::array<MenuLetterFontArt, 5> fonts{};
  float verticalSqueeze = 1.0f;          // a vertex's y is multiplied by it (0.92 on the disc)
  std::vector<std::uint32_t> colours;    // the colour table's words (R, G, B, A bytes, 0x80 opaque): a corner's colour is the word at its index plus the mode's bits 8 to 15
};

// The flat models `0x24C0D0(table, index, mode)` draws (docs/formats/MENU_MODELS.md): the round dots and rings of the class and round screen. Meshes in the letters' layout (corners in sixteenths of a unit, a colour
// index each), by the call's index. A request for a mesh the art does not have is counted and not drawn.
struct MenuModelsArt {
  float verticalSqueeze = 1.0f;   // the flat draw's y factor (0.92 on the disc), a word of the executable: the models' own copy, so they do not depend on the letters having loaded
  std::vector<MenuLetterGlyphArt> meshes;
};

// The mode pictures (`0x274428(item, frame)`, docs/formats/MENU_ART.md 10): the one sprite the screens draw them by (its picture is made at run time, so it has none in `sprites`) and the pictures the host made, by
// item and frame (`textures[item * frames + frame]`; `swapped` the same with the palette's red and green exchanged, the race mode list's exit row). A picture the host did not make is `kNoTexture`: the band is empty.
struct MenuModePicturesArt {
  std::uint32_t sprite = ~0u;      // the sprite's index; ~0: no mode pictures (the sprite, if the frame calls it, is left as a sprite without a picture)
  std::uint32_t items = 0, frames = 0;
  std::vector<TextureId> textures, swapped;

  TextureId find(std::uint32_t item, std::uint32_t frame, bool swappedPalette) const {
    const std::vector<TextureId>& table = swappedPalette ? swapped : textures;
    if (item >= items || frame >= frames) return kNoTexture;
    const std::size_t at = std::size_t{item} * frames + frame;
    return at < table.size() ? table[at] : kNoTexture;
  }
};

// The race-side screens' helpers (K8 R6, docs/status/k8/r6.md, docs/formats/MENU_ART.md 11): what the inline packets of the pause draw from. A cell's picture depends on which of the common file's packets is
// uploaded with the batch that draws it (`0x2583A0(n)`: packet n, section n + 2 of the common file), so each cell has a picture per packet (kNoTexture: that packet does not write it).
// Packet 8 is the common file's section 10 (`0x1E30674`, the information box's upload of the picture `0x24C5A8`, K8 R7).
inline constexpr std::size_t kRacePackets = 9;
inline constexpr std::uint32_t kRaceDefaultPacket = 4;   // the packet of a draw after the frame's last switch (D1702)
// What a batch's closing send uploads besides the common file's packets (K8 R7, `menu_race_helpers.h` `raceUploadOf`): the race's title plate n (`0x1E307A4`), the slot k of the table `0x1E30798` (`+ 4k`),
// or nothing the art knows (a batch after the frame's last send, in a frame that records its sends). The slots are filled by two loaders: the menus' (`0x24C838`) puts section k of the backdrops' entry in slot k
// (24 slots: 0 to 6 and 21 to 23 the course lists' pictures and washes, 7 + n the course n's picture, 14 + n the time of day n's), the race's (`0x25AA78`) puts the race's course file of course n in slot 7 + n.
inline constexpr std::uint32_t kRaceUploadPlate = 0x1000, kRaceUploadSlot = 0x2000, kRaceUploadKind = 0xF000, kRaceUploadNone = 0xFFFFFFFFu;
inline constexpr std::uint32_t kMenuSlots = 24, kCourseSlotFirst = 7, kCourseSlotCount = 7;
inline constexpr std::uint32_t kRaceUploadCourseName = 0x5000;
inline constexpr std::uint32_t kRaceUploadMenus = 0x3000;   // the information line's sheet (`MenuRaceArt::infoSheetSprites`)
// K8 music player: the file the packet writer `0x258350(n)` sends, slot n of `0x1E30670` (`kRaceUploadWriter | n`); read on a race-side page only (`writerUploadOf`).
inline constexpr std::uint32_t kRaceUploadWriter = 0x4000;
inline constexpr std::size_t kRaceWriterFiles = 3;   // the files the race's loader puts in the writer's table for the player's preview (`MenuRaceArt::writerFirstSlot` on)
struct MenuRaceCellArt {
  std::int16_t x = 0, y = 0, width = 0, height = 0;   // the record's offset and cell size
  std::array<TextureId, kRacePackets> byPacket{kNoTexture, kNoTexture, kNoTexture, kNoTexture, kNoTexture, kNoTexture, kNoTexture, kNoTexture, kNoTexture};
};
struct MenuRaceArt {
  bool enabled = false;                   // the layers are a race-side screen's (the host gave this art): only then are direct packets read as the race helpers
  std::vector<MenuRaceCellArt> sprites;   // the rows of the table at `0x309A18` (`0x25B868`, `0x25B028`)
  MenuRaceCellArt sheet;                  // the scrolling text's glyph grid and the digits (`0x25B2F8`, `0x25B588`): the rectangle from the register's corner
  // The text routine's glyph grids by the same packets, by descriptor: in a race the fonts at block 0x1A80 show what the batch's packet uploaded (the pause's texts are section 5's), so a text call takes the grid
  // of its batch's packet when there is one, else the font's own picture (`MenuLayerArt::fonts`).
  std::vector<std::array<TextureId, kRacePackets>> fonts;
  std::vector<std::int32_t> glyphAdvances;   // `0x25B2F8`'s, by glyph index
  std::vector<std::int16_t> ringCosines;     // `0x25FFF0`'s, one a degree, 4.12 (empty: no ring)
  std::vector<MenuLetterGlyphArt> letters;   // the race's 3D letter meshes (the common file's section 0, `0x1E30B08` in a race), by glyph index
  float letterSqueeze = 1.0f;
  std::vector<std::uint32_t> colours;        // the colour table, for the helpers that fetch their own colour (the ring's, the digits' and the text's: the table's word, not a screen's fade of it, D1705)
  // K8 R7: in a frame that records its sends (`0x21F980`), the menus' sprites take the picture of the uploads before them (their batch's, then the frame's others): each sprite's picture by common packet (empty: none).
  std::vector<std::array<TextureId, kRacePackets>> menuSprites;
  std::vector<TextureId> infoSheetSprites;   // each menus' sprite's picture in the information line's sheet upload (`kRaceUploadMenus`; kNoTexture: it does not write it)
  // The box `0x252CC0`: the HUD's row it draws (`MenuRaceRelease::boxRow`: offset and cell, `byPacket` unused) and its picture in each title plate (kNoTexture: the plate does not write it).
  MenuRaceCellArt box;
  std::vector<TextureId> boxPlates;
  // K8 results scenes: the box's other rows (`MenuRaceRelease::resultBoxRows`: HUD rows 0x10B and 0x10C), each with its picture by common packet, drawn when the call names no plate.
  std::vector<std::pair<std::uint32_t, MenuRaceCellArt>> resultBoxRows;
  // K8 music player: the box's rows of the player's overlay (its boxes and tiles, `MenuRaceRelease::playerFiles`), each with its picture in each file the packet writer sends from the slot `writerFirstSlot` on
  // (`byFile[slot - writerFirstSlot]`; kNoTexture: the file does not write it), drawn when the box's batch is closed by such a send.
  struct WriterCell {
    std::int16_t x = 0, y = 0, width = 0, height = 0;
    std::array<TextureId, kRaceWriterFiles> byFile{kNoTexture, kNoTexture, kNoTexture};
  };
  std::uint32_t writerFirstSlot = 0;
  std::vector<std::pair<std::uint32_t, WriterCell>> writerBoxRows;
  // The course picture of `0x277860` on a race-side page: the menus' sprite `courseSprite + course % 7` drawn from the race's course file's upload (slot 7 + course), by course (kNoTexture: none).
  std::uint32_t courseSprite = ~0u;
  std::vector<TextureId> courses;
  std::uint32_t courseNameSprite = ~0u;
  std::vector<TextureId> courseNames;   // race slot 2, indexed by course
};

struct MenuLayerArt {
  MenuRaceArt race;
  // The menus' own pages (K8 U6): each menus' sprite's picture in each slot of `0x1E30798` the menus' loader filled (section k of the backdrops' entry; kNoTexture: the section does not write it). A frame that
  // sends a slot (`0x21F980`) then draws its sprites from its batches' uploads, as a race-side frame does. Empty: the sends are not read.
  std::vector<std::array<TextureId, kMenuSlots>> backdropSlots;
  MenuModePicturesArt modePictures;
  MenuIntroArt intro;   // the opening's pictures (`MenuSceneKind::IntroLayers`): none made means the opening's layers are left out
  MenuEndingArt ending;   // K8: the ending's pictures (the staff roll's `0x238578` helper calls): none made means the pictures are left out (the bars are drawn all the same)
  MenuEndingCardsArt endingCards;   // K8: the title cards, the ticker and the lit grid of the staff roll (`0x247100`'s helpers): none made (`enabled` false) means they are left out and counted as not drawn
  std::map<std::uint32_t, MenuFontArt> rollFonts;   // K8: by descriptor, the fonts of the staff roll's names (`view::ending_roll`), cut from the ending's texture 0x39; used for the roll's calls in place of `fonts`
  MenuLatticeArt lattice;
  MenuLettersArt letters;
  MenuModelsArt models;
  std::vector<MenuSpriteArt> sprites;   // by the original's sprite index
  std::vector<MenuFontArt> fonts;       // by descriptor (the font number below 100, or the number less 100)
  // K8 U6: the course card's 3D scenes (`MenuSceneKind::CourseCamera`); null: the card's view is not drawn. Lent, not owned: the scenes are large and the art is copied.
  const MenuCourseCardArt* courseCard = nullptr;
};

}  // namespace kamata::render::menu
