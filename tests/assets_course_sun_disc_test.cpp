// The two sky points and their tints, and the selections that skip both tables (COURSE_MODEL.md 12).
#include <filesystem>
#include <utility>

#include "assets/file_system.h"
#include "assets/render_assets_build.h"
#include "check.h"
#include "disc_env.h"

using namespace kamata;
using namespace kamata::assets;

int g_failures = 0;

int main() {
  const char* disc = tests::discFromEnvironment();
  if (disc == nullptr) return 77;
  auto game = GameFiles::open(std::filesystem::path(disc));
  if (!game.ok()) return 1;
  const auto& release = game.value->release();
  auto bytes = readWholeFile(game.value->files(), release.bootExecutable);
  if (!bytes.ok()) return 1;
  const auto image = ExecutableImage::parse(std::move(bytes.value));
  if (!image.ok()) return 1;

  const auto day = readCourseSun(image.value, release.light, 0, 0);
  const auto evening = readCourseSun(image.value, release.light, 6, 1);
  CHECK(day.ok() && day.value.enabled);
  CHECK(evening.ok() && evening.value.enabled);
  CHECK(day.value.position[2] < 0 && evening.value.position[2] > 0);
  CHECK(day.value.colour[0] == 255 && day.value.colour[1] == 255 && day.value.colour[2] == 255);
  CHECK(evening.value.colour[0] == 255 && evening.value.colour[1] == 180 && evening.value.colour[2] == 80);

  const auto night = readCourseSun(image.value, {}, 0, 2);
  const auto other = readCourseSun(image.value, {}, 7, 0);
  CHECK(night.ok() && !night.value.enabled);
  CHECK(other.ok() && !other.value.enabled);
  CHECK(!readCourseSun(image.value, {}, 0, 0).ok());
  return g_failures == 0 ? 0 : 1;
}
