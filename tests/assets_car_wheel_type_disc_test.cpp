// The wheel type the factory's Design screen picks (issue #29): a car's part-set bundle is entry `+7` plus its part set, not its body variant (`0x22C598`; docs/formats/CAR_PAINT.md 5). The same car
// built with part sets 0 and 1 draws textures the first does not (the other hub faces), and a part set past the three bundles is refused. Skipped (77) without KAMATA_DISC_FOLDER or KAMATA_DISC_CHD.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "assets/executable_image.h"
#include "assets/file_system.h"
#include "assets/game_files.h"
#include "assets/render_assets.h"
#include "assets/render_assets_build.h"
#include "check.h"
#include "disc_env.h"

using namespace kamata;
using namespace kamata::assets;

int g_failures = 0;

namespace {

// The pictures a built car's level 0 samples, by the pictures' texels (a texture index is the pool's, which is per build).
std::set<std::vector<std::uint32_t>> picturesOf(const RenderAssets& assets) {
  std::set<std::vector<std::uint32_t>> pictures;
  for (const RenderCarState& state : assets.cars.at(0).levels[0])
    for (const auto& [key, index] : state.textures) pictures.insert(assets.carTextures.at(index).levels.at(0));
  return pictures;
}

}  // namespace

int main() {
  const char* disc = tests::discFromEnvironment();
  if (disc == nullptr) {
    std::printf("SKIP: set KAMATA_DISC_FOLDER or KAMATA_DISC_CHD\n");
    return 77;
  }
  auto game = GameFiles::open(std::filesystem::path(disc));
  CHECK(game.ok());
  if (!game.ok()) return 1;
  auto bytes = readWholeFile(game.value->files(), game.value->release().bootExecutable);
  CHECK(bytes.ok());
  if (!bytes.ok()) return 1;
  auto image = ExecutableImage::parse(std::move(bytes.value));
  CHECK(image.ok());
  if (!image.ok()) return 1;

  const auto build = [&](std::int32_t bodyVariant, std::int32_t partSet) {
    RaceCarRequest request;
    request.model = 3;
    request.bodyVariant = bodyVariant;
    request.partSet = partSet;
    request.colour = -1;   // the player's own colours: no course pack needed
    request.ownColours = {{{200, 30, 30}, {200, 30, 30}, {20, 20, 20}, {200, 200, 200}}};
    request.number = 7;
    RenderAssets assets;
    const core::Status made = addRenderCars(*game.value, image.value, nullptr, std::span<const RaceCarRequest>(&request, 1), 1, assets);
    CHECK(made.ok());
    if (!made.ok()) std::printf("%s\n", made.error.c_str());
    return assets;
  };
  const RenderAssets plain = build(0, 0), wheels = build(0, 1), emblem = build(1, 0);
  if (plain.cars.empty() || wheels.cars.empty() || emblem.cars.empty()) return 1;
  CHECK(plain.cars[0].partSet == 0 && wheels.cars[0].partSet == 1);
  const auto plainPictures = picturesOf(plain), wheelPictures = picturesOf(wheels), emblemPictures = picturesOf(emblem);
  std::size_t onlyWheels = 0, onlyEmblem = 0;
  for (const auto& picture : wheelPictures) onlyWheels += plainPictures.count(picture) == 0 ? 1 : 0;
  for (const auto& picture : emblemPictures) onlyEmblem += plainPictures.count(picture) == 0 ? 1 : 0;
  std::printf("model 3: %zu pictures; another wheel type changes %zu, another body variant %zu\n", plainPictures.size(), onlyWheels, onlyEmblem);
  CHECK(onlyWheels > 0);   // the wheel type draws other hub faces

  // A part set past the three bundles is refused, as a body variant is.
  RaceCarRequest bad;
  bad.model = 3;
  bad.partSet = 3;
  bad.colour = -1;
  bad.number = 7;
  RenderAssets none;
  const core::Status refused = addRenderCars(*game.value, image.value, nullptr, std::span<const RaceCarRequest>(&bad, 1), 1, none);
  CHECK(!refused.ok() && refused.error.find("the part set 3 is not 0 to 2") != std::string::npos);
  return g_failures == 0 ? 0 : 1;
}
