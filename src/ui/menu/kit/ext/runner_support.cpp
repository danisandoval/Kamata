#include "ui/menu/kit/ext/runner_support.h"

#include "career/codec.h"
#include "view/menu_scene_kinds.h"

namespace kamata::ui::menu::kit::ext::runner {

namespace {

constexpr std::uint32_t kPrefixBase = 0x1E2D100;

std::size_t prefixIndex(std::uint32_t address) { return outside_word::kRecordPrefix + (address - kPrefixBase) / 4; }

}  // namespace

std::uint32_t gameRandom(MenuKit& kit, Site site) {
  (void)site;
  std::uint32_t& state = kit.state().outside[kGameRngWord];
  state = state * 0x41C64E6Du + 0x3039u;
  return state >> 16;
}

std::uint32_t prefixHalf(MenuKit& kit, std::uint32_t address) {
  const std::uint32_t shift = (address & 2u) * 8u;
  return (kit.state().outside[prefixIndex(address)] >> shift) & 0xFFFFu;
}

void setPrefixHalf(MenuKit& kit, std::uint32_t address, std::uint32_t value) {
  const std::uint32_t shift = (address & 2u) * 8u;
  std::uint32_t& word = kit.state().outside[prefixIndex(address)];
  word = (word & ~(0xFFFFu << shift)) | ((value & 0xFFFFu) << shift);
}

std::uint32_t prefixByte(MenuKit& kit, std::uint32_t address) {
  const std::uint32_t shift = (address & 3u) * 8u;
  return (kit.state().outside[prefixIndex(address)] >> shift) & 0xFFu;
}

std::uint32_t prefixWord(MenuKit& kit, std::uint32_t address) { return kit.state().outside[prefixIndex(address)]; }

namespace {
constexpr std::uint32_t kSlotBase = 0x1E2D160;
}

SlotBytes::SlotBytes(MenuKit& kit) : bytes_(career::encode_record(kit.record())) {}

std::uint32_t SlotBytes::at(std::uint32_t address) const {
  const std::uint32_t offset = address - kSlotBase;
  return offset >= career::kSlotSize ? 0 : bytes_[offset];
}

std::uint32_t slotByte(MenuKit& kit, std::uint32_t address) { return SlotBytes(kit).at(address); }

void sceneWords(MenuKit& kit, std::uint16_t kind, Site site, std::initializer_list<std::uint32_t> words) {
  kit.sceneRequest(kind, site);
  view::MenuSceneRequest& request = kit.context().frame.scenes.back();
  std::size_t i = 0;
  for (const std::uint32_t w : words)
    if (i < request.words.size()) request.words[i++] = w;
}

void teamPaint(MenuKit& kit, Site site) {
  const career::Record& record = kit.record();
  const std::size_t slot = static_cast<std::uint8_t>(record.colour_slot) % record.team_colours.size();
  std::uint32_t colours[4];
  for (std::size_t row = 0; row < 4; ++row) {
    const career::Rgb& rgb = record.team_colours[slot][row];
    colours[row] = rgb.r | (static_cast<std::uint32_t>(rgb.g) << 8) | (static_cast<std::uint32_t>(rgb.b) << 16);
  }
  sceneWords(kit, view::kindOf(view::MenuSceneKind::CarPaint), site, {colours[0], colours[1], colours[2], colours[3], static_cast<std::uint32_t>(static_cast<std::int32_t>(record.team_number)),
                                                                        static_cast<std::uint32_t>(static_cast<std::int32_t>(record.emblem_index)), static_cast<std::uint32_t>(static_cast<std::int32_t>(record.emblem_variant))});
}

}  // namespace kamata::ui::menu::kit::ext::runner
