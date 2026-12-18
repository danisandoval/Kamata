#pragma once
// Everything the race HUD draws with, as the renderer holds it for the race (D55, docs/formats/HUD.md): the sprites in the program's own terms (a place on a picture, no graphics
// chip register), the pictures as RGBA8, and the pointer (rule, mesh and hub). Plain CPU data with no disc in it; `hud_art_build.h` makes it from the user's disc at load.
#include <cstdint>
#include <string>
#include <vector>

#include "assets/hud/hud_files.h"
#include "assets/sprite_sheet.h"
#include "assets/hud/hud_font.h"
#include "assets/hud/hud_fade_table.h"
#include "assets/hud/hud_message.h"
#include "assets/hud/hud_sign_panel.h"
#include "assets/hud/map_marker_row.h"
#include "assets/hud/needle_file.h"

namespace kamata::assets {

// One picture of the HUD: `width` x `height` texels of RGBA8, bytes red, green, blue, alpha, the game's alpha (0x80 opaque) scaled to 0 to 255 by `expandGameColour`.
using HudSheet = RgbaSheet;

// A sprite of the executable's table: the cell grid it is cut from (the corner and the size of one cell, in texels of its picture), the offset it is drawn at on the 640 x 448
// screen, and the picture, -1 when the kind has no picture for it (a sprite of another kind).
struct HudArtSprite {
  std::int16_t x = 0, y = 0;
  std::int16_t u = 0, v = 0;
  std::int16_t width = 0, height = 0;
  std::int32_t sheet = -1;
  std::int32_t litSheet = -1;   // the picture when the car is in the dark: the panel files' other palette order (equal to `sheet` for a sprite that does not differ); -1 with `sheet`
};

// The strings of the signs, from the executable (NUL-terminated ASCII, drawn by the text routine).
struct HudSignTexts {
  std::string firstLap;   // "QUALIFYING RANK"
  std::string section;    // the section sign's caption
  std::string warning, countdown;   // the time sign's two lines
  std::string raceInfo, raceInfoOther;   // the pre-banner line: the first-lap sign's ("RACE INFORMATION") and the other signs'
  std::string rival;                // the lap and gain signs' name: the executable's default team name ("R.T.SOLVALOU"); the host puts the career's in its place (`host::hudTeamName`, issue #29)
};

// The panel behind a sign: the row of the executable and its picture (a sheet of `HudArt::sheets`, -1 when not built).
struct HudSignPanel {
  HudSignPanelRow row;
  std::int32_t sheet = -1;
};

struct HudArt {
  std::int32_t kind = 0;   // the art belongs to this kind and to the one map it holds (the race's group's: the picture and the markers' row)
  std::vector<HudArtSprite> sprites;   // by the original's sprite index
  std::vector<HudSheet> sheets;        // the distinct pictures the kind's sprites are cut from
  HudNeedleFile needle;
  HudNeedleHub hub;
  std::vector<HudFont> fonts;   // the text routine's fonts the HUD uses (`kSignFont`), each with its picture in `sheets`
  HudSignTexts signTexts;
  std::int32_t rankLimit = 0;   // the number the first-lap sign shows (the first entry of the rank table: the menu words that choose the entry are zero in the recorded races, D66)
  HudMeshFont meshFont;         // the mesh text's glyphs and advances
  HudMessage message;           // the message line's string and scales
  HudCountdown countdown;       // the start countdown's floats and GO string
  HudFadeTable fade{};          // the fade of the signs and the message line
  std::array<std::int32_t, kRevBandWords> revBands{};   // the two-player tachometer's red zones (read for every kind; only the kind 0x1B uses them)
  HudSignPanel signPanel;       // the panel behind a sign
  HudMapMarkerRow mapMarkers;   // where the map's car markers go (the map of the course this art was built for)
  std::vector<std::uint32_t> colours;   // the colour table's words by the id the HUD's calls name (`0x258048`: byte 0 red, then green, blue, alpha with 0x80 opaque); `kHudColourWords` of them
};

// The colour table's size: every id the game's code passes is one byte (archive entry 510 holds 256 words).
constexpr std::size_t kHudColourWords = 0x100;

}  // namespace kamata::assets
