#include "assets/render_assets.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>

#include "assets/course_pack.h"
#include "assets/geometry/car_draw_parts.h"
#include "assets/geometry/course_redraw_texture.h"
#include "assets/geometry/course_texture_requests.h"
#include "assets/render_assets_build.h"
#include "assets/texture/course_texture_variant_maker.h"
#include "assets/scenery_models.h"
#include "assets/scenery_pack.h"
#include "assets/texture/car_chain_bundle.h"
#include "assets/texture/car_lod_chains.h"
#include "assets/texture/chain_file_picture.h"
#include "assets/texture/car_section_stream.h"
#include "assets/texture/car_texture_readback.h"
#include "core/fixed_split.h"
#include "core/hash.h"
#include "assets/texture/cpu_texture.h"
#include "assets/texture/reflection_sources.h"
#include "assets/effect_words.h"
#include "assets/texture/smoke_pictures.h"
#include "assets/texture/course_textures.h"

namespace kamata::assets {
namespace {

core::Outcome<RenderAssets> failure(const std::string& part, const std::string& why) { return core::Outcome<RenderAssets>::failure(part + ": " + why); }

// The two tables of three points the car draw projects to choose a wheel's part (docs/formats/CAR_PAINT.md 6): a table is three vectors of four floats, the tables 0x30 apart. The
// tables are mirror images across x, which is checked, so a release row that names something else is refused.
core::Outcome<WheelFacingPoints> readWheelFacingPoints(const ExecutableImage& image, const ReleaseInfo& release) {
  constexpr std::uint32_t kTableBytes = 0x30, kPointBytes = 0x10;
  ImageReader reader(image);
  WheelFacingPoints out;
  for (std::uint32_t table = 0; table < 2; ++table) {
    for (std::uint32_t point = 0; point < 3; ++point) {
      for (std::uint32_t axis = 0; axis < 3; ++axis) out.points[table][point][axis] = reader.f32(release.wheelFacing.pointTable + kTableBytes * table + kPointBytes * point + 4 * axis);
    }
  }
  if (!reader.status().ok()) return core::Outcome<WheelFacingPoints>::failure(reader.status().error);
  for (std::size_t point = 0; point < 3; ++point) {
    const auto& a = out.points[0][point];
    const auto& b = out.points[1][point];
    const bool finite = std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]) && std::isfinite(b[0]);
    if (!finite || a[0] != -b[0] || a[1] != b[1] || a[2] != b[2]) return core::Outcome<WheelFacingPoints>::failure("point " + std::to_string(point) + " of the two tables is not a mirror image across x");
  }
  return core::Outcome<WheelFacingPoints>::success(out);
}


RenderTexture expandCarTexture(const CpuTexture& texture) {
  RenderTexture out;
  out.width = texture.width;
  out.height = texture.height;
  auto rgba = toColours(texture);
  for (auto& word : rgba) word = expandGameColour(word);
  out.levels.push_back(std::move(rgba));
  return out;
}

using TextureIndexByHash = std::map<std::uint64_t, std::vector<std::uint32_t>>;

// The index of `texture` in `pool`, a pool of distinct pictures, adding it when no equal picture is there.
std::uint32_t internCarTexture(std::vector<RenderTexture>& pool, TextureIndexByHash& byHash, RenderTexture texture) {
  const std::uint32_t size[2] = {texture.width, texture.height};
  // Only candidates are found by the hash (equality is checked in full below), so the fast in-process one will do.
  std::uint64_t hash = core::lookupHash64(size, sizeof size);
  hash = core::lookupHash64(texture.levels[0].data(), texture.levels[0].size() * sizeof(std::uint32_t), hash);
  for (const std::uint32_t at : byHash[hash]) {
    const RenderTexture& seen = pool[at];
    if (seen.width == texture.width && seen.height == texture.height && seen.levels == texture.levels) return at;
  }
  pool.push_back(std::move(texture));
  byHash[hash].push_back(static_cast<std::uint32_t>(pool.size() - 1));
  return static_cast<std::uint32_t>(pool.size() - 1);
}

// The pictures one car made, each once, by their own numbers, which the join into the race's pool renumbers (cars are made side by side and joined in the race's order,
// so the pool's order is the same for every number of threads).
struct CarPictures {
  std::vector<RenderTexture> textures;
  TextureIndexByHash byHash;
};

void addMaterials(MaterialTable& table, const geometry::PassGeometry& pass) {
  for (const geometry::DrawRange& range : pass.mesh.ranges) table.rowOf(range.material);
  for (const geometry::BillboardBatch& batch : pass.billboards) table.rowOf(batch.material);
  for (const geometry::SpriteInstance& sprite : pass.sprites) table.rowOf(sprite.material);
}

void addMaterials(MaterialTable& table, const std::vector<geometry::CarPart>& parts) {
  for (const geometry::CarPart& part : parts) {
    for (const geometry::CarRange& range : part.mesh.ranges) table.rowOf(range.draw.material);
  }
}

// The course's geometry and props, and the textures all of them draw with (the course's own chain plays them all).
core::Status liftRenderCourse(GameFiles& game, std::size_t courseEntryIndex, unsigned threads, RenderAssets& assets) {
  const ReleaseInfo& release = game.release();
  const GeometryRelease& geometry = release.geometry;
  const auto courseFile = game.archive().readUnpacked(geometry.courseEntries[courseEntryIndex]);
  if (!courseFile.ok()) return core::failed("the course file: " + courseFile.error);
  const geometry::FileView courseView = geometry::FileView::stored(courseFile.value);
  auto course = geometry::liftCourse(courseView, threads);
  if (!course.ok()) return core::failed("the course geometry: " + course.error);
  assets.course.geometry = std::move(course.value);
  const auto propsFile = game.archive().readUnpacked(geometry.firstPropsEntry + courseEntryIndex);
  if (!propsFile.ok()) return core::failed("the props file: " + propsFile.error);
  auto props = geometry::liftCourseProps(geometry::FileView::stored(propsFile.value));
  if (!props.ok()) return core::failed("the props: " + props.error);
  assets.course.props = std::move(props.value);

  const auto redraw = geometry::readRedrawTexture(game.files(), release, geometry::RedrawSite::Race);
  if (!redraw.ok()) return core::failed("the redraw texture: " + redraw.error);
  const auto requested = geometry::raceTextureRequests(assets.course.geometry, assets.course.props, redraw.value);
  if (!requested.ok()) return core::failed(requested.error);
  const std::vector<geometry::TextureRequest>& requests = requested.value;
  assets.course.redrawTexture = redraw.value;
  const std::span<const std::uint8_t> chain = courseView.bytes().subspan(assets.course.geometry.textureChainOffset, assets.course.geometry.textureChainBytes);
  const std::span<const std::uint8_t> chains[] = {chain};
  auto memory = composeCourseMemory(chains);
  if (!memory.ok()) return core::failed("the course's textures: " + memory.error);
  auto textures = readCourseTextures(memory.value, requests, threads);
  if (!textures.ok()) return core::failed("the course's textures: " + textures.error);
  // The props file's 24 chains: what each changes over the course's memory, kept sparse for the picture to choose among (the animated textures, docs/formats/COURSE_MODEL.md 9).
  const geometry::FileView propsView = geometry::FileView::stored(propsFile.value);
  const std::vector<std::span<const std::uint8_t>> propChains = geometry::frameChainBytes(propsView, assets.course.props);
  auto variants = makeCourseTextureVariants(memory.value, propChains, requests, threads);
  if (!variants.ok()) return core::failed("the animated textures: " + variants.error);
  assets.courseVariants = std::move(variants.value);
  assets.courseTextures = std::move(textures.value);   // indexed: the renderer expands each in the rectangle its draws sample (docs/status/k8/memory.md P1)
  return core::done();
}

void addCourseMaterials(RenderAssets& assets) {
  for (const geometry::CourseBlock& block : assets.course.geometry.blocks) {
    for (const geometry::PassGeometry& pass : block.passes) addMaterials(assets.materials, pass);
  }
  for (const geometry::PassGeometry& pass : assets.course.geometry.sky) addMaterials(assets.materials, pass);
  addMaterials(assets.materials, assets.course.props.parts);
}

// The scenery objects the race's events name: the pack of the course group, its part set and the types' pictures (nothing is read for a race with no events).
core::Status liftRenderScenery(GameFiles& game, std::uint32_t courseGroup, std::span<const SceneryTypeRequest> types, unsigned threads, RenderAssets& assets) {
  if (types.empty()) return core::done();
  const auto packFile = game.archive().readUnpacked(game.release().scenery.firstPackEntry + courseGroup);
  if (!packFile.ok()) return core::failed("the scenery pack: " + packFile.error);
  const auto pack = SceneryPack::parse(packFile.value);
  if (!pack.ok()) return core::failed("the scenery pack: " + pack.error);
  auto scenery = liftScenery(pack.value, types, threads);
  if (!scenery.ok()) return core::failed(scenery.error);
  addMaterials(assets.materials, scenery.value.parts);
  assets.scenery = std::move(scenery.value);
  return core::done();
}

// The chains of a model's variant bundle for a body variant and its part-set bundle for a part set (`0x22C598`: entries `+1` plus the body variant and `+7` plus the part set).
core::Status readBundles(GameFiles& game, std::size_t bodyEntry, std::int32_t variant, std::int32_t partSet, const std::string& car, CarChainSet& set) {
  const auto variants = game.archive().readUnpacked(bodyEntry + kCarVariantBundleEntry + static_cast<std::size_t>(variant));
  if (!variants.ok()) return core::failed(car + ": the texture bundle: " + variants.error);
  const auto parts = game.archive().readUnpacked(bodyEntry + kCarPartSetBundleEntry + static_cast<std::size_t>(partSet));
  if (!parts.ok()) return core::failed(car + ": the part-set bundle: " + parts.error);
  for (std::size_t i = 0; i < kCarVariantChains; ++i) {
    auto chain = carBundleChain(variants.value, kCarVariantChains, i);
    if (!chain.ok()) return core::failed(car + ": " + chain.error);
    set.variant.push_back(std::move(chain.value));
  }
  for (std::size_t i = 0; i < kCarPartSetChains; ++i) {
    auto chain = carBundleChain(parts.value, kCarPartSetChains, i);
    if (!chain.ok()) return core::failed(car + ": " + chain.error);
    set.partSet.push_back(std::move(chain.value));
  }
  return core::done();
}

// The textured keys the parts a level can draw name, by the state of the cache they draw with (`carDrawnParts`). Fails for a part the model's set lacks.
core::Outcome<std::map<unsigned, std::set<geometry::TextureKey>>> keysByState(const RenderAssets& assets, const geometry::CarModel& model, unsigned modelNumber, unsigned level) {
  using Result = core::Outcome<std::map<unsigned, std::set<geometry::TextureKey>>>;
  std::map<unsigned, std::set<geometry::TextureKey>> keysOfState;
  for (const CarDrawnPart& drawn : carDrawnParts(assets.carLod, modelNumber, level)) {
    const std::vector<geometry::CarPart>& parts = drawn.set == CarPartSet::Body ? model.body : model.wheels;
    if (drawn.part >= parts.size()) {
      return Result::failure("the levels of detail name part " + std::to_string(drawn.part) + " of the " + (drawn.set == CarPartSet::Body ? "body" : "wheel") + " set, which has " +
                             std::to_string(parts.size()));
    }
    for (const geometry::CarRange& range : parts[drawn.part].mesh.ranges) {
      if (range.draw.material.primitive.textured) keysOfState[drawn.chainsPlayed].insert(range.draw.material.texture);
    }
  }
  return Result::success(std::move(keysOfState));
}

// The textures a car's parts draw with at every level of detail: per level, the chains play once on one memory and each state its parts draw with is read where the
// list has got to (the states are in ascending order).
core::Status makeCarLevels(const CarChainSet& chains, const geometry::CarModel& model, std::int32_t modelNumber, const std::string& car, const RenderAssets& assets,
                           CarPictures& pictures, RenderCar& out) {
  const std::string where = car + ": level ";
  for (unsigned level = 0; level < geometry::kCarLodLevels; ++level) {
    const std::vector<CarChainRef> chainList = carLodChains(assets.carLod, level);
    gs::ImageMemory memory;
    unsigned played = 0;
    const auto keysOfState = keysByState(assets, model, static_cast<unsigned>(modelNumber), level);
    if (!keysOfState.ok()) return core::failed(where + std::to_string(level) + ": " + keysOfState.error);
    for (const auto& [state, keys] : keysOfState.value) {
      if (state > chainList.size()) return core::failed(where + std::to_string(level) + " draws after " + std::to_string(state) + " chains of " + std::to_string(chainList.size()));
      if (const core::Status step = composeCarLodChains(chains, std::span<const CarChainRef>(chainList).subspan(played, state - played), memory); !step.ok()) {
        return core::failed(where + std::to_string(level) + ": " + step.error);
      }
      played = state;
      RenderCarState made;
      made.chainsPlayed = state;
      for (const geometry::TextureKey& key : keys) {
        const auto texture = readCarTexture(memory, key);
        if (!texture.ok()) return core::failed(where + std::to_string(level) + ", the texture at block " + std::to_string(key.base) + ": " + texture.error);
        made.textures.emplace(key, internCarTexture(pictures.textures, pictures.byHash, expandCarTexture(texture.value)));
      }
      out.levels[level].push_back(std::move(made));
    }
  }
  return core::done();
}

// A car whose files are read and painted and whose textures are not made yet.
struct PreparedCar {
  std::string name;  // "car 3 (model 8)", for the messages
  CarChainSet chains;
  RenderCar car;
};

// One car of the grid, up to its chains: its model's geometry (once per model), its texture file painted and the chains of its bundles. Reads the disc, so one car after the other.
core::Status prepareRenderCar(GameFiles& game, const ExecutableImage& image, const CoursePack* pack, std::size_t index, const RaceCarRequest& request, RenderAssets& assets,
                              PreparedCar& out) {
  const ReleaseInfo& release = game.release();
  const GeometryRelease& geometry = release.geometry;
  const std::string car = "car " + std::to_string(index) + " (model " + std::to_string(request.model) + ")";
  if (request.model < 0 || request.model >= geometry.carModels) return core::failed(car + ": the disc has " + std::to_string(geometry.carModels) + " models");
  if (request.bodyVariant < 0 || request.bodyVariant >= kCarBodyVariants) {
    return core::failed(car + ": the body variant " + std::to_string(request.bodyVariant) + " is not 0 to " + std::to_string(kCarBodyVariants - 1));
  }
  if (request.partSet < 0 || request.partSet >= kCarPartSets) return core::failed(car + ": the part set " + std::to_string(request.partSet) + " is not 0 to " + std::to_string(kCarPartSets - 1));
  const std::size_t bodyEntry = geometry.firstCarEntry + std::size_t{geometry.entriesPerCar} * static_cast<std::size_t>(request.model);
  if (assets.carModels.count(request.model) == 0) {
    const auto body = game.archive().readUnpacked(bodyEntry);
    if (!body.ok()) return core::failed(car + ": the body file: " + body.error);
    auto model = geometry::liftCarModel(geometry::FileView::stored(body.value));
    if (!model.ok()) return core::failed(car + ": the geometry: " + model.error);
    addMaterials(assets.materials, model.value.body);
    addMaterials(assets.materials, model.value.wheels);
    assets.carModels.emplace(request.model, std::move(model.value));
  }
  auto file = game.archive().readUnpacked(bodyEntry + kCarTextureFileEntry + static_cast<std::size_t>(request.bodyVariant));
  if (!file.ok()) return core::failed(car + ": the texture file: " + file.error);
  CarPaint paint;
  paint.number = request.number;
  if (request.colour < 0) {
    paint.colours = request.ownColours;
  } else {
    if (pack == nullptr) return core::failed(car + ": the colours are the course pack's table and the caller gave no pack");
    const auto entry = carColourEntry(request.model, request.bodyVariant, request.colour);
    if (!entry.ok()) return core::failed(car + ": the colours: " + entry.error);
    paint.colours = pack->colours[entry.value];
  }
  if (const core::Status painted = paintCarTextureFile(file.value, paint, image, release.paint); !painted.ok()) return core::failed(car + ": the paint: " + painted.error);
  out.name = car;
  if (const core::Status bundles = readBundles(game, bodyEntry, request.bodyVariant, request.partSet, car, out.chains); !bundles.ok()) return bundles;
  for (std::size_t section = 0; section < out.chains.painted.size(); ++section) {
    auto stream = carSectionStream(file.value, section, image);
    if (!stream.ok()) return core::failed(car + ": the texture: " + stream.error);
    out.chains.painted[section] = std::move(stream.value);
  }
  out.car.model = request.model;
  out.car.bodyVariant = request.bodyVariant;
  out.car.partSet = request.partSet;
  return core::done();
}

// The cars' textures, the cars side by side `threads` at a time and joined into the race's pool in the race's order (a car's own pictures first-seen in its own order, so the
// pool and every index in it are the same for every number of threads). The cars of a group wait for each other, so the pictures held at once are those of `threads` cars.
core::Status makeRenderCars(std::vector<PreparedCar>& prepared, RenderAssets& assets, unsigned threads) {
  TextureIndexByHash pool;  // the cars' textures by hash, to keep each picture once
  const std::size_t group = std::max<std::size_t>(1, threads);
  for (std::size_t first = 0; first < prepared.size(); first += group) {
    const std::size_t count = std::min(group, prepared.size() - first);
    std::vector<CarPictures> pictures(count);
    std::vector<core::Status> made(count, core::done());
    std::vector<core::IndexRange> blocks;
    for (std::size_t k = 0; k < count; ++k) blocks.push_back({k, k + 1});
    core::runBlocks(blocks, [&](std::size_t, const core::IndexRange& block) {
      PreparedCar& car = prepared[first + block.begin];
      made[block.begin] = makeCarLevels(car.chains, assets.carModels.at(car.car.model), car.car.model, car.name, assets, pictures[block.begin], car.car);
    });
    for (std::size_t k = 0; k < count; ++k) {
      if (!made[k].ok()) return made[k];
      std::vector<std::uint32_t> pooled;  // this car's picture number -> the pool's
      for (RenderTexture& texture : pictures[k].textures) pooled.push_back(internCarTexture(assets.carTextures, pool, std::move(texture)));
      RenderCar& car = prepared[first + k].car;
      for (auto& level : car.levels) {
        for (RenderCarState& state : level) {
          for (auto& [key, index] : state.textures) index = pooled[index];
        }
      }
      assets.cars.push_back(std::move(car));
    }
  }
  return core::done();
}

// The pictures of the course's reflection file as the renderer holds them. `hasModeThree` says whether the file uploads mode 3's strip picture (the files of entries 261, 263, 265 and 267 do not): the game
// never draws mode 3 with such a file (a capture of the game's own draws, D2004: those files belong to the groups whose tables hold no mode 3 row), and `load::checkModeThreePicture` refuses a race that
// would, so `strips[3]` of a file without it is never read.
ReflectionPictures reflectionPicturesOf(const ReflectionSources& sources) {
  ReflectionPictures out;
  out.sky = expandCarTexture(sources.sky);
  for (std::size_t mode = 1; mode < kReflectionStripEntries; ++mode) out.strips[mode] = expandCarTexture(sources.strips[mode]);
  out.hasModeThree = sources.hasModeThree;
  return out;
}

}  // namespace

// 0x22BA20 selects both rows by time of day, independently of the direction of travel (COURSE_MODEL.md 12).
core::Outcome<RenderSun> readCourseSun(const ExecutableImage& image, const LightRelease& light, std::uint32_t group, std::uint32_t sub) {
  using Result = core::Outcome<RenderSun>;
  RenderSun sun;
  if (group >= 7 || sub >= 2) return Result::success(sun);
  ImageReader reader(image);
  for (std::uint32_t axis = 0; axis < 3; ++axis) {
    const std::uint32_t offset = sub * 16 + axis * 4;
    sun.position[axis] = reader.f32(light.sunPoints + offset);
    const auto channel = reader.u32(light.sunColours + offset);
    if (!reader.status().ok()) return Result::failure(reader.status().error);
    if (!std::isfinite(sun.position[axis]) || channel > 255) return Result::failure("invalid sun point or glare colour");
    sun.colour[axis] = static_cast<float>(channel);
  }
  sun.enabled = true;
  return Result::success(sun);
}

void RenderTextures::add(const geometry::TextureKey& key, RenderTexture texture) { textures_[key] = std::move(texture); }

const RenderTexture* RenderTextures::find(const geometry::TextureKey& key) const {
  const auto it = textures_.find(key);
  return it == textures_.end() ? nullptr : &it->second;
}

std::size_t MaterialTable::rowOf(const geometry::Material& material) {
  const auto it = index_.find(material);
  if (it != index_.end()) return it->second;
  rows_.push_back(material);
  index_.emplace(material, rows_.size() - 1);
  return rows_.size() - 1;
}

std::optional<std::size_t> MaterialTable::find(const geometry::Material& material) const {
  const auto it = index_.find(material);
  if (it == index_.end()) return std::nullopt;
  return it->second;
}

std::optional<std::uint32_t> carTextureIndex(const RenderCar& car, unsigned level, unsigned chainsPlayed, const geometry::TextureKey& key) {
  if (level >= car.levels.size()) return std::nullopt;
  for (const RenderCarState& at : car.levels[level]) {
    if (at.chainsPlayed != chainsPlayed) continue;
    const auto found = at.textures.find(key);
    if (found == at.textures.end()) return std::nullopt;
    return found->second;
  }
  return std::nullopt;
}

core::Outcome<RenderAssets> buildRenderAssets(GameFiles& game, const ExecutableImage& image, std::size_t courseEntryIndex, std::uint32_t courseGroup, std::span<const RaceCarRequest> cars,
                                              unsigned threads, std::span<const SceneryTypeRequest> scenery) {
  const ReleaseInfo& release = game.release();
  if (courseEntryIndex >= release.geometry.courseEntries.size()) {
    return failure("the course", "the release has " + std::to_string(release.geometry.courseEntries.size()) + " courses, not " + std::to_string(courseEntryIndex + 1));
  }
  RenderAssets assets;
  if (const core::Status course = liftRenderCourse(game, courseEntryIndex, threads, assets); !course.ok()) return core::Outcome<RenderAssets>::failure(course.error);
  addCourseMaterials(assets);
  const auto placements = readPropPlacements(image, release, courseGroup);
  if (!placements.ok()) return failure("the props' places", placements.error);
  assets.course.propPlacements = placements.value;
  const auto packFile = game.archive().readUnpacked(release.entries.coursePackFirst + courseGroup);
  if (!packFile.ok()) return failure("the course pack", packFile.error);
  const auto pack = parseCoursePack(packFile.value, courseGroup);
  if (!pack.ok()) return failure("the course pack", pack.error);
  const std::uint32_t courseKey = release.geometry.courseEntries[courseEntryIndex] - release.entries.courseFileFirst;
  const auto sun = readCourseSun(image, release.light, courseGroup, courseKey % release.entries.coursesPerGroup);
  if (!sun.ok()) return failure("the course sun", sun.error);
  assets.course.sun = sun.value;
  const auto reflection = loadReflectionSources(game, image, courseKey);
  if (!reflection.ok()) return failure("the reflection pictures", reflection.error);
  assets.reflection = reflectionPicturesOf(reflection.value);
  const auto smoke = loadSmokePictures(game);
  if (!smoke.ok()) return failure("the smoke pictures", smoke.error);
  assets.smoke = {expandCarTexture(smoke.value.mask), expandCarTexture(smoke.value.layerOne), expandCarTexture(smoke.value.layerTwo)};
  const auto effects = readEffectWords(image, release);
  if (!effects.ok()) return failure("the effects' constants", effects.error);
  assets.effects = effects.value;
  if (const core::Status made = liftRenderScenery(game, courseGroup, scenery, threads, assets); !made.ok()) return core::Outcome<RenderAssets>::failure(made.error);
  if (const core::Status made = addRenderCars(game, image, &pack.value, cars, threads, assets); !made.ok()) return core::Outcome<RenderAssets>::failure(made.error);
  return core::Outcome<RenderAssets>::success(std::move(assets));
}

core::Status addRenderReflectionSky(GameFiles& game, std::uint32_t entry, RenderAssets& assets) {
  const auto reflection = loadReflectionSourcesOfEntry(game, entry);
  if (!reflection.ok()) return core::failed(reflection.error);
  RenderTexture black;   // one transparent texel, as the strips are for a map with none
  black.width = black.height = 1;
  black.levels.push_back({0u});
  assets.reflection.sky = expandCarTexture(reflection.value.sky);
  assets.reflection.strips.fill(black);
  return core::done();
}

core::Status addRenderMenuReflection(GameFiles& game, RenderAssets& assets) {
  const ReflectionRelease& release = game.release().reflection;
  const auto car = loadChainFilePicture(game, release.menuCarEntry, release.menuTex0, "the menus' cars' reflection file");
  if (!car.ok()) return core::failed(car.error);
  const auto engine = loadChainFilePicture(game, release.menuEngineEntry, release.menuTex0, "the menus' engines' reflection file");
  if (!engine.ok()) return core::failed(engine.error);
  const auto award = loadChainFilePicture(game, release.menuAwardEntry, release.menuTex0, "the menus' awards' reflection file");
  if (!award.ok()) return core::failed(award.error);
  assets.menuReflection = {expandCarTexture(car.value), expandCarTexture(engine.value), expandCarTexture(award.value)};
  return core::done();
}

core::Status addRenderTurntableSweep(GameFiles& game, RenderAssets& assets) {
  const ReflectionRelease& release = game.release().reflection;
  const auto sweep = loadChainFilePicture(game, release.turntableSweepEntry, release.turntableSweepTex0, "the turntable's sweep picture");
  if (!sweep.ok()) return core::failed(sweep.error);
  assets.turntableSweep = expandCarTexture(sweep.value);
  return core::done();
}

core::Status addRenderCars(GameFiles& game, const ExecutableImage& image, const CoursePack* pack, std::span<const RaceCarRequest> cars, unsigned threads, RenderAssets& assets) {
  const ReleaseInfo& release = game.release();
  const auto lod = geometry::readCarLodTables(game.files(), release);
  if (!lod.ok()) return core::failed("the level-of-detail tables: " + lod.error);
  assets.carLod = lod.value;
  const auto facing = readWheelFacingPoints(image, release);
  if (!facing.ok()) return core::failed("the wheels' facing points: " + facing.error);
  assets.wheelFacing = facing.value;
  const auto hinges = readCarExtraHinges(image, release);
  if (!hinges.ok()) return core::failed("the extra pieces' hinges: " + hinges.error);
  assets.carExtraHinges = hinges.value;
  std::vector<PreparedCar> prepared(cars.size());
  for (std::size_t n = 0; n < cars.size(); ++n) {
    if (const core::Status car = prepareRenderCar(game, image, pack, n, cars[n], assets, prepared[n]); !car.ok()) return car;
  }
  return makeRenderCars(prepared, assets, threads);
}

}  // namespace kamata::assets
