// K8 R1: the menus' scene facts (host/menu_scene_facts.h) for a made-up frame of requests, no GPU and no disc: the car plan, the camera, the car posed in its slot, a request for a place the plan lacks, a frame with no
// camera, and the registry's kinds (view/menu_scene_kinds.h) being distinct.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
#include <vector>

#include "check.h"
#include "core/rotation.h"
#include "host/menu_floor.h"
#include "host/menu_scene_facts.h"
#include "render/frontend/scene_vertex.h"
#include "sim/body_matrix.h"
#include "view/menu_scene_kinds.h"

int g_failures = 0;

namespace {

using namespace kamata;

std::uint32_t bitsOf(float v) {
  std::uint32_t b;
  std::memcpy(&b, &v, sizeof b);
  return b;
}

view::MenuSceneRequest request(view::MenuSceneKind kind, std::initializer_list<std::uint32_t> words) {
  view::MenuSceneRequest r;
  r.kind = view::kindOf(kind);
  std::size_t i = 0;
  for (const std::uint32_t w : words) r.words[i++] = w;
  return r;
}

view::MenuCallFrame listFrame() {
  view::MenuCallFrame frame;
  frame.scenes.push_back(request(view::MenuSceneKind::CarListSet, {2, 5, 0, 3}));
  frame.scenes.push_back(request(view::MenuSceneKind::CarPaint, {0x030201, 0x060504, 0x090807, 0x0C0B0A}));
  frame.scenes.push_back(request(view::MenuSceneKind::CarCamera, {bitsOf(-1.5f), bitsOf(-0.03f), bitsOf(75.0f), bitsOf(-10.0f), bitsOf(-1800.0f), 120}));
  frame.scenes.push_back(request(view::MenuSceneKind::CarListCar, {1, bitsOf(-1600.0f), 0, 0, bitsOf(0.3f), bitsOf(-1.5f), 3}));
  frame.scenes.push_back(request(view::MenuSceneKind::CarListCar, {1, bitsOf(-1600.0f), 0, 1, bitsOf(0.3f), bitsOf(-1.5f), 3}));   // its reflection: not a second car
  frame.scenes.push_back(request(view::MenuSceneKind::CarListCar, {7, bitsOf(-400.0f), 0xFFFFFFFFu, 0, bitsOf(0.3f), bitsOf(-1.5f), 0}));   // a place the plan lacks
  return frame;
}

}  // namespace

int main() {
  // The registry: every kind distinct (the point of it: the screens' numbers collided).
  using K = view::MenuSceneKind;
  const K kinds[] = {K::IntroLayers, K::SilhouetteSetup, K::Silhouette, K::Picture, K::PictureSwizzle, K::Turntable, K::TurntableSet, K::CourseLetters, K::CourseCamera, K::CourseLights, K::ClassLetters, K::SaveSlots,
                     K::CarCamera, K::CarFloorTile, K::CarPlatform, K::CarListCar, K::CarListSet, K::CarChoiceCar, K::CarEngineCar, K::CarPaint, K::CarEngineSet, K::FactoryCar, K::FactoryCarSet, K::VsCar, K::VsCarSet, K::PosedGlyph, K::FlatQuad, K::FlatDisc};
  std::set<std::uint16_t> seen;
  for (const K kind : kinds) CHECK(seen.insert(view::kindOf(kind)).second);

  const view::MenuCallFrame frame = listFrame();
  const auto plan = host::menuCarPlan(frame);
  CHECK(plan.has_value());
  if (plan) {
    CHECK(plan->rows.size() == 2 && plan->rows[0] == 0 && plan->rows[1] == 3 && plan->courseGroup == 5);
    CHECK(plan->colours[0][0] == 1 && plan->colours[0][2] == 3 && plan->colours[3][1] == 0x0B);
    CHECK(plan->engines.empty());   // no `CarEngineSet`: the list names no engines
  }
  CHECK(!host::menuCarPlan(view::MenuCallFrame{}).has_value());
  {   // Playtest 2.4: the engines of the screen's loads join the list's plan, ascending and each once; a count past the request's words is cut to them.
    view::MenuCallFrame withEngines = listFrame();
    withEngines.scenes.push_back(request(K::CarEngineSet, {4, 9, 2, 9, 0, 77}));
    const auto engines = host::menuCarPlan(withEngines);
    CHECK(engines.has_value() && engines->engines == std::vector<std::uint32_t>({0, 2, 9}));
    view::MenuCallFrame tooMany = listFrame();
    tooMany.scenes.push_back(request(K::CarEngineSet, {40, 1, 2, 3, 4, 5, 6, 7}));
    const auto cut = host::menuCarPlan(tooMany);
    CHECK(cut.has_value() && cut->engines == std::vector<std::uint32_t>({1, 2, 3, 4, 5, 6}));
    // A picture's plan keeps the list's engines whatever the history's cap drops, as the sorted union, each once.
    const std::vector<std::uint32_t> list = {0, 2, 9};
    std::vector<std::uint32_t> history;
    for (std::uint32_t e : {11u, 12u, 13u, 14u, 15u}) history = host::menuModelHistory(std::move(history), std::vector<std::uint32_t>{e}, host::kMaxMenuModels);
    CHECK(host::menuPlanEngines(list, history) == std::vector<std::uint32_t>({0, 2, 9, 12, 13, 14, 15}));
    const std::vector<std::uint32_t> asked = {2};   // a page that shows one of the list's engines adds nothing new
    history = host::menuModelHistory(std::move(history), asked, host::kMaxMenuModels);
    CHECK(host::menuPlanEngines(list, history) == std::vector<std::uint32_t>({0, 2, 9, 13, 14, 15}));
  }

  host::MenuSceneLook look;
  look.verticalFieldOfView = 0.86f;
  look.horizontalFieldOfView = 1.0f;
  look.nearDistance = 4.0f;
  look.farDistance = 30000.0f;
  look.carLight.count = 3;
  host::MenuCarShape shapes[2];
  shapes[0].model = 0;
  shapes[1].model = 2;
  shapes[1].lift = 0.2f;
  shapes[1].centreOffset = {0.0f, -0.3f, 1.3f, 1.0f};

  auto facts = std::make_unique<view::ViewFacts>();
  CHECK(host::menuViewFacts(frame, look, shapes, 7, *facts));
  CHECK(facts->carCount == 2 && facts->camera.cut == 7 && facts->sceneCut == 7);
  CHECK(facts->camera.pose.row[3].x == 75.0f && facts->camera.pose.row[3].z == -1800.0f && view::isPosed(facts->camera));
  CHECK(!facts->cars[0].visible && facts->cars[0].model == 0);
  CHECK(facts->cars[1].visible && facts->cars[1].model == 2 && facts->cars[1].light.count == 3);
  {   // the pose is the simulation's body matrix for the list car's angle and position (the facts keep their own copy of the formula)
    const core::Vec4 position{0.0f, -(0.2f + 0.3f) * 16.0f, -1600.0f, 1.0f};
    const core::Mat4 expected = sim::bodyMatrix({0.0f, -1.5f, 0.0f, 0.0f}, position, shapes[1].centreOffset, 16.0f, 1.0f);
    CHECK(std::memcmp(&expected, &facts->cars[1].pose, sizeof expected) == 0);
  }

  {   // The floor: a made-up tile of one strip of three corners (colour entries 0xC, faded, and 0x1, not), a tile request with a step, and the reflection request of the list.
    host::MenuFloorArt art;
    art.colours.assign(0x30, 0x80402010u);   // red 0x10, green 0x20, blue 0x40, alpha 0x80
    assets::HudMeshStrip strip;
    strip.vertices = {{0, -16, 100, 0xC}, {0, 0, 100, 0x1}, {0, -16, -100, 0xC}};
    art.tile[0].push_back(strip);
    host::prepareMenuFloorMeshes(art);
    view::MenuCallFrame floorFrame = listFrame();
    floorFrame.scenes.push_back(request(view::MenuSceneKind::CarFloorTile, {2, bitsOf(-1500.0f), 0x10, 0}));
    view::LightFacts reflection;
    reflection.count = 3;
    render::MenuFloorFrame out;
    host::menuFloorFrame(art, reflection, floorFrame, out);
    const assets::RenderMenuFloorMesh& mesh = art.tileMesh;
    CHECK(mesh.vertices.size() == 3 && mesh.indices.size() == 3 && out.tiles.size() == 1 && out.platforms.empty());
    CHECK(out.mirrored.size() == 1 && out.mirrored[0].slot == 1 && out.mirrored[0].light.count == 3);
    if (mesh.vertices.size() == 3 && out.tiles.size() == 1) {
      // The tile is turned a quarter turn about y (local z 100 goes to world x) and put at z -1500; the faded corners carry the flag and the alpha byte the shader takes the step (0x10) off, the other's whole.
      CHECK(std::fabs(out.tiles[0].translationZ + 1500.0f) < 1e-3f && std::fabs(std::fabs(mesh.vertices[0].position[0]) - 100.0f) < 1e-3f && mesh.vertices[0].position[1] == -16.0f);
      CHECK(mesh.vertices[0].fades && mesh.vertices[0].alphaByte == 128.0f && !mesh.vertices[1].fades && mesh.vertices[1].colour[3] == 1.0f && mesh.vertices[0].colour[0] == 0x10 / 128.0f);
    }
    host::menuFloorFrame(art, reflection, listFrame(), out);   // no tile request: no tiles, but the reflection stays
    CHECK(out.tiles.empty() && out.mirrored.size() == 1);

    // The platform (`0x2669F0`): with no picture nothing is asked; with one, the request (x, z, side), and the grid mesh (made once) of 8 by 8 four-corner quads (64 quads, 256 vertices, two triangles a quad) in grid units around
    // (0, y, 0), s and t from 0 to 1 over the grid, the vertex colour the table's entry 0x75.
    view::MenuCallFrame platformFrame;
    platformFrame.scenes.push_back(request(view::MenuSceneKind::CarPlatform, {1, bitsOf(-1600.0f), bitsOf(100.0f), 1}));
    host::menuFloorFrame(art, reflection, platformFrame, out);
    CHECK(out.platforms.empty() && out.tiles.empty());
    art.platform.width = art.platform.height = 1;
    art.platform.levels.push_back({0xFFFFFFFFu});
    art.platformY = -8.0f;
    art.colours.assign(0x80, 0x80402010u);
    host::prepareMenuFloorMeshes(art);
    host::menuFloorFrame(art, reflection, platformFrame, out);
    CHECK(out.platforms.size() == 1 && out.tiles.empty() && out.platforms[0].x == 0.0f && out.platforms[0].z == -1600.0f && out.platforms[0].size == 100.0f);
    const assets::RenderMenuFloorMesh& grid = art.platformGrid;
    CHECK(grid.vertices.size() == 256 && grid.indices.size() == 64 * 6);
    if (grid.vertices.size() == 256) {
      // The first quad's corners: (c, r), (c, r + 1), (c + 1, r), (c + 1, r + 1) from (-4, -4) cells.
      CHECK(grid.vertices[0].position[0] == -4.0f && grid.vertices[0].position[2] == -4.0f && grid.vertices[0].position[1] == -8.0f);
      CHECK(grid.vertices[1].position[2] == -3.0f && grid.vertices[2].position[0] == -3.0f && grid.vertices[3].position[0] == -3.0f && grid.vertices[3].position[2] == -3.0f);
      CHECK(grid.vertices[0].uv[0] == 0.0f && grid.vertices[3].uv[0] == 0.125f && grid.vertices[3].uv[1] == 0.125f && grid.vertices[255].uv[0] == 1.0f && grid.vertices[255].uv[1] == 1.0f);
      CHECK(grid.vertices[0].colour[0] == 0x10 / 128.0f && grid.vertices[0].colour[3] == 1.0f);
    }
  }

  // K10 car selection: the tile mesh and the tile's request give the same bits as the whole transform of every vertex for each tile once the draw has made what the vertex shader makes (the reference below is the code the floor
  // had: the pose turned and moved, `core::transform` of each corner, the alpha byte less the step; the shader's is the mesh's z plus the translation, and the alpha byte less the step over 128 on a corner the mesh marks as fading),
  // for strips of every length, colour entries inside and outside the faded ranges and past the table, and places and steps of every kind.
  {
    host::MenuFloorArt art;
    art.colours.assign(0x30, 0u);
    std::uint32_t seed = 12345;
    const auto next = [&seed] { return seed = seed * 1664525u + 1013904223u; };
    for (std::uint32_t& word : art.colours) word = next();
    for (std::size_t mesh = 0; mesh < art.tile.size(); ++mesh) {
      for (int strips = 0; strips < 6; ++strips) {
        assets::HudMeshStrip strip;
        const unsigned length = next() % 7;   // 0 to 6 vertices: strips of fewer than three draw nothing
        for (unsigned i = 0; i < length; ++i) {
          const std::uint16_t colour = (next() >> 8) % 3 == 0 ? static_cast<std::uint16_t>(0xC + next() % 4) : static_cast<std::uint16_t>(next() % 0x38);   // 0xC to 0xF, else 0 to 0x37 (past the table's 0x30: colour 0)
          strip.vertices.push_back({static_cast<std::int16_t>(next() >> 16), static_cast<std::int16_t>(next() >> 16), static_cast<std::int16_t>(next() >> 16), colour});
        }
        art.tile[mesh].push_back(strip);
      }
    }
    host::prepareMenuFloorMeshes(art);
    const std::array<float, 6> places = {-1500.0f, 0.0f, -0.0f, 123456.7f, -3.0e-6f, 4096.5f};
    const std::array<std::uint32_t, 6> steps = {0, 1, 0x10, 0x7F, 0x80, 0x400};
    const auto faded = [](std::uint32_t id) { return (id >= 0xC && id < 0xC + 4) || (id >= 0x20 && id < 0x20 + 7); };
    for (const float z : places) {
      for (const std::uint32_t step : steps) {
        view::MenuCallFrame tileFrame;
        tileFrame.scenes.push_back(request(view::MenuSceneKind::CarFloorTile, {0, bitsOf(z), step, 0}));
        render::MenuFloorFrame made;
        host::menuFloorFrame(art, view::LightFacts{}, tileFrame, made);
        std::vector<render::SceneVertex> expected;
        const core::Mat4 tile = core::translated(core::turnedAboutY(-1.57079637f), {0.0f, 0.0f, z, 1.0f});
        for (const assets::HudMesh& mesh : art.tile) {
          for (const assets::HudMeshStrip& strip : mesh) {
            const auto& v = strip.vertices;
            for (std::size_t k = 0; k + 2 < v.size(); ++k) {
              for (std::size_t c = 0; c < 3; ++c) {
                const assets::HudMeshVertex& corner = v[k + c];
                const core::Vec4 world = core::transform(tile, {static_cast<float>(corner.x), static_cast<float>(corner.y), static_cast<float>(corner.z), 1.0f});
                const std::uint32_t word = corner.colourIndex < art.colours.size() ? art.colours[corner.colourIndex] : 0;
                std::int32_t alpha = static_cast<std::int32_t>(word >> 24);
                if (faded(corner.colourIndex)) alpha = alpha > static_cast<std::int32_t>(step) ? alpha - static_cast<std::int32_t>(step) : 0;
                render::SceneVertex r;
                r.position[0] = world.x, r.position[1] = world.y, r.position[2] = world.z;
                r.colour[0] = static_cast<float>(word & 0xFF) / 128.0f;
                r.colour[1] = static_cast<float>((word >> 8) & 0xFF) / 128.0f;
                r.colour[2] = static_cast<float>((word >> 16) & 0xFF) / 128.0f;
                r.colour[3] = static_cast<float>(alpha) / 128.0f;
                expected.push_back(r);
              }
            }
          }
        }
        // What the frame draws: the mesh at the request's transform (translation along z) with the request's step as the tint alpha, as the vertex shader makes it.
        CHECK(made.tiles.size() == 1 && made.platforms.empty());
        const assets::RenderMenuFloorMesh& mesh = art.tileMesh;
        CHECK(!expected.empty() && mesh.vertices.size() == expected.size() && mesh.indices.size() == expected.size() && made.tiles.size() == 1);
        if (made.tiles.size() != 1 || mesh.vertices.size() != expected.size()) continue;
        std::vector<render::SceneVertex> drawn;
        for (const assets::RenderMenuFloorVertex& v : mesh.vertices) {
          render::SceneVertex r;
          r.position[0] = v.position[0], r.position[1] = v.position[1], r.position[2] = v.position[2] + made.tiles[0].translationZ;
          for (std::size_t k = 0; k < 3; ++k) r.colour[k] = v.colour[k];
          r.colour[3] = v.fades ? std::max(v.alphaByte - static_cast<float>(made.tiles[0].step), 0.0f) / 128.0f : v.colour[3];
          drawn.push_back(r);
        }
        CHECK(std::memcmp(drawn.data(), expected.data(), expected.size() * sizeof(render::SceneVertex)) == 0);
        bool sequential = true;
        for (std::size_t i = 0; sequential && i < mesh.indices.size(); ++i) sequential = mesh.indices[i] == i;
        CHECK(sequential);
      }
    }
  }

  // No camera request: nothing to draw in 3D, and the facts are left alone.
  view::MenuCallFrame noCamera;
  noCamera.scenes.push_back(request(K::CarListSet, {1, 0, 0}));
  CHECK(!host::menuViewFacts(noCamera, look, shapes, 1, *facts));
  CHECK(facts->carCount == 2);

  {   // The engine page (`0x268BD8`, K8 R1 part 7): its car is the slot of its platform request when that slot's model is the page's; posed at z -1800 with the page's height and angle, and mirrored through the floor frame.
    view::MenuCallFrame page;
    page.scenes.push_back(request(K::CarCamera, {bitsOf(-1.5f), bitsOf(-0.03f), bitsOf(75.0f), bitsOf(-10.0f), bitsOf(-1800.0f), 120}));
    page.scenes.push_back(request(K::CarPlatform, {1, bitsOf(-1800.0f), bitsOf(100.0f), 1}));
    page.scenes.push_back(request(K::CarEngineCar, {2, 5, 120, 0, bitsOf(0.3f), bitsOf(-0.75f)}));
    const auto slot = host::menuEnginePageSlot(page, shapes);
    CHECK(slot.has_value() && *slot == 1);
    auto pageFacts = std::make_unique<view::ViewFacts>();
    CHECK(host::menuViewFacts(page, look, shapes, 3, *pageFacts));
    CHECK(pageFacts->cars[1].visible && !pageFacts->cars[0].visible);
    const core::Vec4 position{0.0f, -(0.2f + 0.3f) * 16.0f, -1800.0f, 1.0f};
    const core::Mat4 expected = sim::bodyMatrix({0.0f, -0.75f, 0.0f, 0.0f}, position, shapes[1].centreOffset, 16.0f, 1.0f);
    CHECK(std::memcmp(&expected, &pageFacts->cars[1].pose, sizeof expected) == 0);
    render::MenuFloorFrame pageFloor;
    host::MenuFloorArt pageArt;
    view::LightFacts pageLight;
    host::menuFloorFrame(pageArt, pageLight, page, pageFloor);
    CHECK(pageFloor.mirrored.size() == 1 && pageFloor.mirrored[0].slot == 1);
    view::MenuCallFrame wrong = page;   // a page naming a model the slot does not hold draws no car
    wrong.scenes[2].words[0] = 9;
    CHECK(!host::menuEnginePageSlot(wrong, shapes).has_value());
    CHECK(!host::menuEnginePageSlot(listFrame(), shapes).has_value());
  }

  // The engines of the colour and gearbox pages (K8 R1 part 4): two requests, the engines 7 and 1 (listed ascending, each once), the matrix of `0x266E00` for the slot of an engine the set holds, none for one it lacks.
  view::MenuCallFrame engines;
  engines.scenes.push_back(request(K::CarChoiceCar, {0, 0, 7, 7, 2, bitsOf(-1800.0f)}));
  engines.scenes.push_back(request(K::CarChoiceCar, {1, 0, 7, 1, 2, bitsOf(-1600.0f)}));
  const auto asked = host::menuEngineIndices(engines);
  CHECK(asked.size() == 2 && asked[0] == 1 && asked[1] == 7);
  host::MenuSceneLook engineLook;
  engineLook.engineScaleTwo = 0.5f;
  engineLook.engineScaleOne = 0.25f;
  engineLook.engineLight.count = 3;
  const std::uint32_t held[] = {1, 9};
  render::MenuFloorFrame out;
  host::menuEngineFrames(engines, engineLook, held, out);
  CHECK(out.models.size() == 1 && out.models[0].slot == 0);
  if (!out.models.empty()) {
    const core::Mat4& world = out.models[0].world;
    CHECK(world.row[3].x == 0.0f && world.row[3].y == -17.0f && world.row[3].z == -1600.0f);   // the translation is not scaled
    CHECK(std::fabs(world.row[0].z) > 0.24f && std::fabs(world.row[0].z) < 0.26f);               // two asked, class 7: not above 11, so the single scale (a turn of a quarter about y puts the x row on z)
    CHECK(out.models[0].light.count == 3);
  }
  // Two engines with a class above 11: the first scale (the two-engine page of the extra and special engines).
  view::MenuCallFrame pair;
  pair.scenes.push_back(request(K::CarChoiceCar, {0, 0, 13, 1, 2, bitsOf(-1800.0f)}));
  pair.scenes.push_back(request(K::CarChoiceCar, {1, 0, 13, 9, 2, bitsOf(-1600.0f)}));
  host::menuEngineFrames(pair, engineLook, held, out);
  CHECK(out.models.size() == 2 && std::fabs(out.models[1].world.row[0].z) > 0.49f && std::fabs(out.models[1].world.row[0].z) < 0.51f);
  // A request for no engine the set holds draws nothing, and the frame's list is cleared first.
  host::menuEngineFrames(view::MenuCallFrame{}, engineLook, held, out);
  CHECK(out.models.empty());

  // Playtest 4 (D1867 paid): the awards. The standings' trophy (`ResultsTrophy`, the words `drawPointsPage` writes: model 14, at (0, 0, -2000), turned by 0.5, scale 0.83) and the garage's trophy and medal views
  // (`GarageModel` views 0x12, 0x13) are asked for by model number and drawn after the set's engines, at `0x266E00`'s matrix, lit by the awards' set, reading the awards' map.
  {
    view::MenuCallFrame awards;
    awards.scenes.push_back(request(K::ResultsTrophy, {14, bitsOf(0.0f), bitsOf(0.0f), bitsOf(-2000.0f), bitsOf(0.5f), bitsOf(0.83f)}));
    awards.scenes.push_back(request(K::GarageModel, {view::garage_model_word::kTrophyView, 0, 10, bitsOf(100.0f), bitsOf(3.0f), bitsOf(-1800.0f), bitsOf(0.0f)}));
    awards.scenes.push_back(request(K::GarageModel, {view::garage_model_word::kMedalView, 0, 2, bitsOf(0.0f), bitsOf(-36.0f), bitsOf(-1800.0f), bitsOf(0.0f)}));
    awards.scenes.push_back(request(K::GarageModel, {view::garage_model_word::kEngineView, 0, 5, bitsOf(0.0f), bitsOf(-18.0f), bitsOf(-1800.0f), bitsOf(0.0f)}));   // an engine: not an award
    CHECK(host::menuAwardIndices(awards) == std::vector<std::uint32_t>({2, 10, 14}));
    CHECK(host::menuAwardIndices(listFrame()).empty());
    host::MenuSceneLook awardLook;
    awardLook.awardLight.count = 3;
    awardLook.awardLight.ambient = {0.3f, 0.3f, 0.3f};
    awardLook.garageTrophyScale = 0.8f;
    awardLook.garageMedalScale = 0.74f;
    const std::uint32_t heldAwards[] = {2, 14};   // award 10 is not held: its request draws nothing
    render::MenuFloorFrame drawn;
    host::menuEngineFrames(awards, awardLook, {}, drawn);
    host::menuAwardFrames(awards, awardLook, heldAwards, 3, drawn);
    CHECK(drawn.models.size() == 2);
    if (drawn.models.size() == 2) {
      const render::MenuModelFrame& trophy = drawn.models[0];
      CHECK(trophy.slot == 4 && trophy.map == render::MenuModelMap::Award && trophy.light.ambient.red == 0.3f);   // after the three engines' slots, its place in the held list
      CHECK(trophy.world.row[3].x == 0.0f && trophy.world.row[3].z == -2000.0f && trophy.world.row[3].w == 1.0f);   // the place is not scaled
      CHECK(std::fabs(trophy.world.row[0].x - 0.83f * std::cos(0.5f)) < 1e-5f && std::fabs(trophy.world.row[1].y - 0.83f) < 1e-5f);   // turned about y, scaled by the request's scale
      const render::MenuModelFrame& medal = drawn.models[1];
      CHECK(medal.slot == 3 && medal.map == render::MenuModelMap::Award && std::fabs(medal.world.row[1].y - 0.74f) < 1e-6f && medal.world.row[3].y == -36.0f);   // the medal view's scale
    }
  }

  // Playtest 4: the turntable's plan (`TurntableSet` with the tick's `CarPaint`): its car's row, the team's paint, the model and the engine; none without the request.
  {
    view::MenuCallFrame turntable;
    turntable.scenes.push_back(request(K::TurntableSet, {4, 1, 6}));
    turntable.scenes.push_back(request(K::CarPaint, {0x030201, 0x060504, 0x090807, 0x0C0B0A}));
    const auto plan = host::menuTurntablePlan(turntable);
    CHECK(plan && plan->rows == std::vector<std::uint32_t>({4}) && plan->turntable && plan->turntable->model == 1 && plan->turntable->engine == 6 && plan->colours[1][0] == 4 && plan->engines.empty());
    CHECK(!host::menuTurntablePlan(listFrame()) && !host::menuCarPlan(turntable));
    CHECK(plan && plan->style == host::MenuCarStyle{});   // a paint with no look words: the defaults
    // Issue #29: the paint's look is the record's style, wheel type and number (`0x274240(model, -1, -1)` and `0x22BC28`), and a new wheel type is another set.
    view::MenuCallFrame styled = turntable;
    styled.scenes[1].words[view::car_paint_word::kBodyVariant] = 1;
    styled.scenes[1].words[view::car_paint_word::kPartSet] = 2;
    styled.scenes[1].words[view::car_paint_word::kNumber] = 42;
    const auto styledPlan = host::menuTurntablePlan(styled);
    CHECK(styledPlan && styledPlan->style == (host::MenuCarStyle{1, 2, 42}) && plan && !host::menuSameCars(*plan, *styledPlan));

    // K8 U5: the park policy. The status report's turntable (no demo word) parks nothing; the garage demo's (word 3 set) parks a list's set in place, not a turntable's and not nothing. While a set is parked, the
    // demo's turntable keeps it, the list it covers puts it back (when the set in place does not cover that list), and any other plan (another list, the status report's turntable, awards) drops it.
    view::MenuCallFrame demo = turntable;
    demo.scenes[0].words[view::turntable_set_word::kGarageDemo] = 1;
    const auto demoPlan = host::menuTurntablePlan(demo);
    const auto list = host::menuCarPlan(listFrame());
    CHECK(demoPlan && demoPlan->turntable && demoPlan->turntable->garageDemo && plan && plan->turntable && !plan->turntable->garageDemo);
    CHECK(demoPlan && plan && !host::menuSameCars(*demoPlan, *plan));   // the demo word is part of the plan: a demo's set is not the status report's
    if (demoPlan && plan && list) {
      CHECK(host::menuParksSet(*demoPlan, list));
      CHECK(!host::menuParksSet(*plan, list));                       // the status report's turntable
      CHECK(!host::menuParksSet(*demoPlan, plan));                   // a turntable's set in place: nothing of a list's to keep
      CHECK(!host::menuParksSet(*demoPlan, std::nullopt));
      CHECK(!host::menuParksSet(*list, list));
      using A = host::MenuParkedAction;
      CHECK(host::menuParkedAction(*list, demoPlan, *demoPlan) == A::Keep);   // the demo runs
      CHECK(host::menuParkedAction(*list, demoPlan, *list) == A::Unpark);     // back in the view
      CHECK(host::menuParkedAction(*list, list, *list) == A::Drop);           // (the list is in place already: the parked copy goes)
      host::MenuCarPlan otherList = *list;
      otherList.rows = {7};
      CHECK(host::menuParkedAction(*list, demoPlan, otherList) == A::Drop);   // another list
      CHECK(host::menuParkedAction(*list, demoPlan, *plan) == A::Drop);       // the status report's turntable
      host::MenuCarPlan awards;
      awards.awards = {3};
      CHECK(host::menuParkedAction(*list, demoPlan, awards) == A::Drop);
      CHECK(host::menuParkedAction(*demoPlan, list, *list) == A::Drop);       // the demo's set parked after the return: the view's list drops it
    }
  }

  // K8 U5: the factory's car page. `FactoryCarSet` names one car (its row) with the tick's paint and look (the record's style, wheel type and number), and wins over a list's set in the same frame (made before it here,
  // so the kind decides, not the order); a new paint of the same car is the same factory car (its old set stands in), another row is not. Its `FactoryCar` request poses the set's car at (0, -10, -2000) turned
  // by the page's spin, lit by the menus' scene set-up's set.
  {
    view::MenuCallFrame factory = listFrame();   // the list's `CarListSet` first
    factory.scenes.push_back(request(K::FactoryCarSet, {9}));
    factory.scenes[1].words[view::car_paint_word::kNumber] = 37;   // the `CarPaint`'s look: the team's number, style and wheel type
    factory.scenes[1].words[view::car_paint_word::kBodyVariant] = 2;
    factory.scenes[1].words[view::car_paint_word::kPartSet] = 1;
    const auto plan = host::menuCarPlan(factory);
    CHECK(plan && plan->rows == std::vector<std::uint32_t>({9}) && plan->style == (host::MenuCarStyle{2, 1, 37}) && plan->singleCar && plan->colours[0][0] == 1 && plan->colours[3][1] == 0x0B);
    if (plan) {
      view::MenuCallFrame repainted = factory;
      repainted.scenes[1].words[0] = 0x101010;   // the `CarPaint`'s first swatch changed
      const auto other = host::menuCarPlan(repainted);
      CHECK(other && !host::menuSameCars(*plan, *other) && host::menuSameFactoryCar(*plan, *other));
      view::MenuCallFrame rewheeled = factory;
      rewheeled.scenes[1].words[view::car_paint_word::kPartSet] = 0;   // issue #29: another wheel type is a new paint of the same car
      const auto wheels = host::menuCarPlan(rewheeled);
      CHECK(wheels && wheels->style.partSet == 0 && !host::menuSameCars(*plan, *wheels) && host::menuSameFactoryCar(*plan, *wheels));
      view::MenuCallFrame anotherCar = factory;
      anotherCar.scenes.back().words[0] = 10;
      const auto moved = host::menuCarPlan(anotherCar);
      CHECK(moved && !host::menuSameFactoryCar(*plan, *moved));
      const auto list = host::menuCarPlan(listFrame());
      CHECK(list && !list->singleCar && !host::menuSameFactoryCar(*list, *list));   // a list's plan is never the factory's car
      view::MenuCallFrame lookedList = listFrame();   // D1464: the list's cars take the team's look too (`0x2694D0` loads each with the record's style, wheel type and number)
      lookedList.scenes[1].words[view::car_paint_word::kNumber] = 99;
      lookedList.scenes[1].words[view::car_paint_word::kPartSet] = 2;
      const auto looked = host::menuCarPlan(lookedList);
      CHECK(looked && !looked->singleCar && looked->style == (host::MenuCarStyle{0, 2, 99}) && list && !host::menuSameCars(*list, *looked));
    }

    view::MenuCallFrame page;
    page.scenes.push_back(request(K::CarCamera, {bitsOf(-1.5f), bitsOf(-0.03f), bitsOf(75.0f), bitsOf(-10.0f), bitsOf(-1800.0f), 120}));
    page.scenes.push_back(request(K::FactoryCar, {9, bitsOf(0.7f)}));
    host::MenuSceneLook factoryLook = look;
    factoryLook.sceneLight.count = 2;   // not the list's car light (3): the page's car takes the scene set-up's
    host::MenuCarShape one[1];
    one[0].model = 5;
    one[0].centreOffset = {0.1f, -0.3f, 1.3f, 1.0f};
    auto pageFacts = std::make_unique<view::ViewFacts>();
    CHECK(host::menuViewFacts(page, factoryLook, one, 4, *pageFacts));
    CHECK(pageFacts->carCount == 1 && pageFacts->cars[0].visible && pageFacts->cars[0].model == 5 && pageFacts->cars[0].light.count == 2 && pageFacts->cars[0].cut == 4);
    const core::Mat4 expected = sim::bodyMatrix({0.0f, 0.7f, 0.0f, 0.0f}, {0.0f, -10.0f, -2000.0f, 1.0f}, one[0].centreOffset, 16.0f, 1.0f);
    CHECK(std::memcmp(&expected, &pageFacts->cars[0].pose, sizeof expected) == 0);
  }

  // D2009: the VS car page. `VsCarSet` names one car with the tick's paint and look (a car with colours: its load's column, row and the player's number; a car with none has no paint); `VsCar` poses it at the origin under the executable's camera row
  // (angles at +0, eye at +0x10), lit by the list's set.
  {
    view::MenuCallFrame vs = listFrame();
    vs.scenes.push_back(request(K::VsCarSet, {4, 2, 1}));
    vs.scenes.push_back(request(K::VsCar, {4, bitsOf(0.7f), 1}));
    vs.scenes[1].words[view::car_paint_word::kNumber] = 12;
    vs.scenes[1].words[view::car_paint_word::kBodyVariant] = 2;
    vs.scenes[1].words[view::car_paint_word::kPartSet] = 1;
    const auto plan = host::menuCarPlan(vs);
    CHECK(plan && plan->rows == std::vector<std::uint32_t>({4}) && plan->style == (host::MenuCarStyle{2, 1, 12}) && plan->singleCar && plan->colours[0][0] == 1);
    view::MenuCallFrame unpaintedFrame = vs;   // a car with no colours: the page makes no paint, so the default look
    unpaintedFrame.scenes.erase(unpaintedFrame.scenes.begin() + 1);
    unpaintedFrame.scenes.back().words[view::vs_car_word::kPainted] = 0;
    const auto unpainted = host::menuCarPlan(unpaintedFrame);
    CHECK(unpainted && unpainted->rows == std::vector<std::uint32_t>({4}) && unpainted->style == host::MenuCarStyle{} && unpainted->singleCar);
    host::MenuCarShape one[1];
    one[0].model = 5;
    one[0].centreOffset = {0.1f, -0.3f, 1.3f, 1.0f};
    auto facts = std::make_unique<view::ViewFacts>();
    host::MenuSceneLook vsLook = look;
    view::MenuCallFrame page;
    page.scenes.push_back(vs.scenes.back());
    CHECK(!host::menuViewFacts(page, vsLook, one, 1, *facts));   // no camera table: not drawn, and the car's row is named for a note
    CHECK(host::menuMissingVsCamera(page, vsLook) == std::optional<std::uint32_t>(4));
    for (std::uint32_t i = 0; i < 24; ++i) {   // the executable's 23 own rows and the shared one (0x314330 + 0x20 i)
      assets::VsCameraRow other;
      other.address = 0x314330 + 0x20 * i;
      other.pitch = 0.01f * static_cast<float>(i);
      vsLook.vsCameras.push_back(other);
    }
    assets::VsCameraRow& row = vsLook.vsCameras[4];   // car row 4's: its angles (pitch, yaw, roll) and eye
    row.pitch = -0.1f;
    row.yaw = 0.5f;
    row.eye = {3.0f, -4.0f, -50.0f};
    CHECK(assets::vsCameraRowOfCar(vsLook.vsCameras, 4) == &vsLook.vsCameras[4]);
    CHECK(assets::vsCameraRowOfCar(vsLook.vsCameras, 0x16) == &vsLook.vsCameras[0x16]);
    CHECK(assets::vsCameraRowOfCar(vsLook.vsCameras, 0x17) == &vsLook.vsCameras.back() && vsLook.vsCameras.back().address == 0x314610);   // the rows from 0x17 on share the last
    CHECK(assets::vsCameraRowOfCar(vsLook.vsCameras, 26) == &vsLook.vsCameras.back());
    CHECK(!host::menuMissingVsCamera(page, vsLook));
    CHECK(host::menuViewFacts(page, vsLook, one, 1, *facts));
    view::MenuCallFrame both = page;   // a CarCamera and a VsCar in one tick: the CarCamera's camera (no page makes both)
    both.scenes.push_back(request(K::CarCamera, {bitsOf(1.0f), bitsOf(0.0f), bitsOf(7.0f), bitsOf(8.0f), bitsOf(9.0f), 0}));
    auto bothFacts = std::make_unique<view::ViewFacts>();
    CHECK(host::menuViewFacts(both, vsLook, one, 1, *bothFacts));
    const view::CameraFacts listCamera = host::menuCamera(1.0f, 0.0f, {7.0f, 8.0f, 9.0f, 1.0f}, vsLook, 1);
    CHECK(std::memcmp(&listCamera.pose, &bothFacts->camera.pose, sizeof listCamera.pose) == 0);
    const core::Mat4 expected = sim::bodyMatrix({0.0f, 0.7f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, one[0].centreOffset, 16.0f, 1.0f);
    CHECK(facts->carCount == 1 && facts->cars[0].visible && facts->cars[0].light.count == vsLook.carLight.count && std::memcmp(&expected, &facts->cars[0].pose, sizeof expected) == 0);
    const view::CameraFacts camera = host::menuCamera(0.5f, -0.1f, {3.0f, -4.0f, -50.0f, 1.0f}, vsLook, 1);
    CHECK(std::memcmp(&camera.pose, &facts->camera.pose, sizeof camera.pose) == 0);
  }

  // Playtest 4: the plan of a tick (`menuTickPlan`, moved out of the painter): a list names its cars and keeps them for the pages that name none; the turntable's set names its own plan; awards without a list (the
  // standings) a plan of awards alone, not the last list's cars; a change of kind drops the histories (no award of the garage follows the turntable).
  {
    host::MenuPlanMemory memory;
    CHECK(!host::menuTickPlan(view::MenuCallFrame{}, memory));   // nothing named yet
    const auto list = host::menuTickPlan(listFrame(), memory);
    CHECK(list && list->rows == std::vector<std::uint32_t>({0, 3}) && list->awards.empty() && memory.kind == host::MenuPlanMemory::Kind::List);
    view::MenuCallFrame page;   // a page that names no list carries on with the last list's cars, and its engine joins
    page.scenes.push_back(request(K::CarChoiceCar, {0, 0, 7, 9, 2, bitsOf(-1800.0f)}));
    const auto carried = host::menuTickPlan(page, memory);
    CHECK(carried && carried->rows == list->rows && carried->engines == std::vector<std::uint32_t>({9}));
    view::MenuCallFrame garageAward = listFrame();   // the garage's trophy view names its list and an award
    garageAward.scenes.push_back(request(K::GarageModel, {view::garage_model_word::kTrophyView, 0, 14, 0, 0, 0, 0}));
    const auto withAward = host::menuTickPlan(garageAward, memory);
    CHECK(withAward && withAward->awards == std::vector<std::uint32_t>({14}) && !withAward->rows.empty());
    view::MenuCallFrame turntable;
    turntable.scenes.push_back(request(K::TurntableSet, {4, 1, 6}));
    const auto turned = host::menuTickPlan(turntable, memory);
    CHECK(turned && turned->turntable && turned->rows == std::vector<std::uint32_t>({4}) && turned->awards.empty() && turned->engines.empty() && memory.kind == host::MenuPlanMemory::Kind::Turntable);
    view::MenuCallFrame standings;
    standings.scenes.push_back(request(K::ResultsTrophy, {12, 0, 0, 0, 0, 0}));
    const auto awardsOnly = host::menuTickPlan(standings, memory);
    CHECK(awardsOnly && awardsOnly->rows.empty() && !awardsOnly->turntable && awardsOnly->awards == std::vector<std::uint32_t>({12}));   // not the garage's 14, not the list's cars
    CHECK(host::menuPlanCovers(*withAward, *list) && !host::menuPlanCovers(*list, *withAward) && !host::menuSameCars(*turned, *list));
    CHECK(!host::menuTickPlan(view::MenuCallFrame{}, memory) && memory.kind == host::MenuPlanMemory::Kind::Awards);   // a 2D tick (the status report's pages) names no plan: the old list is not built behind it
  }

  // The cap on the engines a set holds (D1481): the oldest asked are dropped first, an engine asked again is the newest, and the engines asked this tick are never dropped.
  using Engines = std::vector<std::uint32_t>;
  const auto history = [](Engines h, Engines asked, std::size_t cap) { return host::menuModelHistory(std::move(h), asked, cap); };
  CHECK(history({}, {3}, 4) == Engines({3}));
  CHECK(history({3, 5}, {7}, 4) == Engines({3, 5, 7}));                      // room: nothing is dropped
  CHECK(history({3, 5, 7, 9}, {11}, 4) == Engines({5, 7, 9, 11}));           // the oldest goes
  CHECK(history({3, 5, 7, 9}, {3}, 4) == Engines({5, 7, 9, 3}));             // asked again: the newest, nothing dropped
  CHECK(history({3, 5, 7, 9}, {5, 11}, 4) == Engines({7, 9, 5, 11}));       // 5 asked again and 11 new: only 3 (the oldest not asked) goes, as the cap needs
  CHECK(history({1, 2}, {4, 5, 6}, 2) == Engines({4, 5, 6}));                // more asked than the cap: all of them stay
  CHECK(history({1, 2, 3}, {}, 4) == Engines({1, 2, 3}));
  CHECK(history({1, 2, 3}, {}, 0).empty());                                  // a cap of 0 keeps only what is asked
  CHECK(history({1, 2, 3}, {2}, 0) == Engines({2}));

  if (g_failures != 0) {
    std::printf("%d failures\n", g_failures);
    return 1;
  }
  std::printf("ok\n");
  return 0;
}
