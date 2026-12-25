#pragma once
// Kit addition of piece U2a (K8, the pause menu): the race-side screens draw through small helpers of the game that write their GS packet inline (a sprite of the pause's own table, a line, a quad of 3D letters)
// and call no logged primitive, so a trace shows only the helper's arguments. The oracle logs such a helper as kind W or V (docs/formats/MENU_TRACE.md) and the port makes the same call here: a `DirectPacket`
// whose `ints[0]` is the helper's address in the game and whose other ints and floats are the helper's arguments in the original's order, at the site the original calls it from. The test module compares those
// calls with the trace's records of the addresses a row names (`helpers` in tests/menu/walk_table.h); the layer builder does not draw them yet (picture work: the helper's packet is where the drawing is).
// A free function over `MenuKit&`, to be folded into the kit with the other additions.
#include <cstdint>
#include <initializer_list>

#include "ui/menu/kit/menu_kit.h"

namespace kamata::ui::menu::kit::ext::race {

// At most seven integer arguments and four floats (the call's own capacity less the address). The call is returned so that a screen can add what the trace cannot hold for the builder in its `extra` (the string
// behind a text helper's pointer, K8 R6); the oracle comparison leaves `extra` out. The reference holds until the kit's next call.
view::MenuCall& helper(MenuKit& kit, Site site, std::uint32_t address, std::initializer_list<std::uint32_t> ints, std::initializer_list<float> floats = {});

// K8 R7 (docs/status/k8/r7.md 1): `0x21F980(chain, ..., word)`, the send of a prebuilt texture upload that closes the batch drawn since the last send. The game's word is the address of the table slot that holds the
// upload (`0x1E30AE8 + 4n`: the common file's packet n; `0x1E307A4`: the race's title plate; `0x1E30674`: the common file's section 10; `0x1E30798 + 4k`: slot k of the table two loaders fill, the menus' `0x24C838`
// with section k of the backdrops' entry and the race's `0x25AA78` with the race's course file of course n in slot 7 + n). Not logged by the oracle: the walks compare nothing of it; the layer builder reads it as
// the batch's upload. `extra[0]` carries what the plate slot holds that the word cannot say (the plate, plus one), or the course plus one for a results heading in slot 2.
inline constexpr std::uint32_t kSend = 0x21F980;
inline constexpr std::uint32_t kSendPacket0 = 0x1E30AE8, kSendPlate = 0x1E307A4, kSendSection10 = 0x1E30674, kSendCourse0 = 0x1E30798;
view::MenuCall& send(MenuKit& kit, Site site, std::uint32_t slot, std::uint32_t extra = 0);
void sendCourseName(MenuKit& kit, Site site);
// The title plate the race's loader `0x25AA78` (state 5) loaded into `0x1E307A4`: an index from `MenuRaceRelease::boxPlateFirst`. A Grand Prix: the record's difficulty * 5 + the class (`0x1E2D14A`); the other
// modes their fixed plates (two players: 0x16, or 0x17 with a class).
std::uint32_t titlePlate(MenuKit& kit);
// The same rule for a mode, difficulty and class given (the course card, before the race's loader runs: the plate its runner loaded).
std::uint32_t titlePlateOf(std::uint32_t mode, std::int32_t difficulty, std::int32_t classId);

// K8 U2b: one entry of the game's animation table (`0x1DABEC0`, entries of six words). The pause keeps entry 5 (the lap list's) as six words in its pool; each function below makes the helper call the oracle logs
// (kind V, compared by its arguments) and does what the game's function does to the entry. The other entries are not modelled (the strip's entry 0 is idle in a race: the harness compares it).
struct Animation {
  std::uint32_t flags = 0;     // +0x00: bit 0 set up, bit 1 running, bit 2 finished, bit 3 reverses at the end
  std::int32_t position = 0;   // +0x04
  std::int32_t start = 0;      // +0x08: where the next run begins
  std::int32_t step = 0;       // +0x0C
  std::int32_t low = 0;        // +0x10
  std::int32_t high = 0;       // +0x14
};
inline constexpr std::size_t kAnimationWords = 6;
Animation animationOf(const std::uint32_t* words);
void storeAnimation(const Animation& animation, std::uint32_t* words);
std::int32_t animationStart(MenuKit& kit, Site site, int index, Animation& animation, std::int32_t start, std::int32_t low, std::int32_t high, std::int32_t step);   // 0x2B6678
std::int32_t animationRestart(MenuKit& kit, Site site, int index, Animation& animation);                                                                          // 0x2B6720
std::int32_t animationStatus(MenuKit& kit, Site site, int index, const Animation& animation);   // 0x2B69E8: 2 finished, 1 running, 0 set up, -1 free
std::int32_t animationPosition(MenuKit& kit, Site site, int index, const Animation& animation);   // 0x2B6AA0
void animationStep(MenuKit& kit, Site site, Animation& animation);                                // 0x2B6AC0 (the whole table: this entry, then the strip's entry 0)
std::int32_t animationRelease(MenuKit& kit, Site site, Animation& animation);                    // 0x2C2FF8: frees entry 5
// K8 U4b (additive): `0x2B66E8(index)`, which frees any entry (-1 when it was not set up), and the step `0x2B6AC0` makes on one entry, without a call: in the menus the hint strip (`0x2C09B8`) steps the whole table
// in the prelude every tick, a call the trace does not log, so a screen that keeps entries of its own (the screen position page's 4 to 7) advances them itself before it reads them.
std::int32_t animationFree(MenuKit& kit, Site site, int index, Animation& animation);   // 0x2B66E8
void animationAdvance(Animation& animation);
// K8 U5 (additive, the factory's number editor): `0x2B68A0(index)` runs the entry backwards (it reverses the direction when it is not reversed yet), `0x2B67D8(index)` forwards (it undoes a reversal), each
// starting it from its start word when it is not running; `0x2B6960(index)` stops it (and, when it was reversed, undoes the reversal: the game then leaves only the reverse bit in the flags, kept as it does).
std::int32_t animationRunBackward(MenuKit& kit, Site site, int index, Animation& animation);   // 0x2B68A0
std::int32_t animationRunForward(MenuKit& kit, Site site, int index, Animation& animation);    // 0x2B67D8
void animationStop(MenuKit& kit, Site site, int index, Animation& animation);                 // 0x2B6960

// 0x2C2B88: the race's lap times list (the pause's retire page; modes other than 4), drawn row by row as the animation of entry 5 carries it in. Reads `MenuState::race`.
void lapList(MenuKit& kit, Animation& animation);

// 0x25C7E8(counter): the leave's page, shared by the pause (state 4) and the results (state 0xD): the "Retired from Grand Prix" line, a rule, two lines and a text typed in letter by letter in 3D. `callSite` is the
// caller's (the helper call is compared by its argument); `lettersModel` the loader's handle of the 3D letters' model (`0x1E30B08`, lent by the host).
// `rectAddress` is the rectangle of the function's own frame, a stack address of the reference machine that differs by caller (the pause's 0x1FFFB00, the results' 0x1FFFDD0).
void leaveText(MenuKit& kit, Site callSite, int counter, std::uint32_t lettersModel, std::uint32_t rectAddress);

}  // namespace kamata::ui::menu::kit::ext::race
