#include "ui/menu/screens/music_room/music_room.h"

#include "ui/menu/screens/music_room/music_room_draw.h"
#include "ui/menu/screens/music_room/music_room_kit_draw.h"
#include "ui/menu/screens/music_room/music_room_kit_sound.h"
#include "ui/menu/screens/music_room/music_room_tracks.h"

namespace kamata::ui::menu {

namespace {

using namespace music_room;

constexpr std::uint32_t kRaceSideGroup = 255, kRaceSideScreen = 255;   // the registry's row of a race-side screen (registry.cpp)

// The words of the screen's pool, made from the executable's data when no visit made them.
MusicRoomPool madePool(const MenuState& state, std::size_t row, const kit::ext::exe::ExeReader& image) {
  MusicRoomPool pool = readPool<MusicRoomPool>(state, row);
  if (pool.made == 0) {
    pool.made = 1;
    pool.room = initialRoom(image);
  }
  return pool;
}

// The executable's reader the kit lends, or null.
const kit::ext::exe::ExeReader* imageOf(const MenuKit& kit) {
  const KitTables& tables = kit.context().tables;
  return tables.exe != nullptr ? tables.exe->image : nullptr;
}

}  // namespace

void music_room::prepareVisit(MenuState& state, std::size_t row, const kit::ext::exe::ExeReader& image) {
  MusicRoomPool pool = madePool(state, row, image);
  prepareRoom(pool.room);
  writePool(state, row, pool);
}

// 0x2A5C70
MenuResult stepMusicRoomScreen(MenuKit& kit, std::size_t row) {
  const kit::ext::exe::ExeReader* image = imageOf(kit);
  if (image == nullptr) return unportedScreen(kRaceSideGroup, kRaceSideScreen, 0);   // the player's words and its track table are the executable's data
  MusicRoomPool pool = madePool(kit.state(), row, *image);
  MusicRoom& room = pool.room;
  const MusicRoomTracks tracks = readTracks(*image, static_cast<std::int32_t>(kit.context().record.list_unlock_level));   // the record's count word (`0x1E2F47C`)
  stepPanelFade(room);      // 0x2A59E8's first call, drawn or not
  // Ours (music_player_room.md 4): after the fade, hiding the panel leaves only the 4:3 noise tiles. Keep the animation clock running without drawing them.
  if (room.panel != 0 || room.panelFade != 0) {
    KitRoomPainter painter(kit);
    drawMusicRoom(room, painter);
  }
  stepAfterDrawing(room);   // the drawing's own steps (only while the overlay is shown)
  KitRoomSound sound(kit);
  const std::int32_t answer = stepMusicRoom(room, kit.pads().pad[0].pressed, tracks, sound);
  writePool(kit.state(), row, pool);
  MenuResult result;
  result.code = static_cast<std::uint32_t>(answer);
  return result;
}

}  // namespace kamata::ui::menu
