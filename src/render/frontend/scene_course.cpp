#include <algorithm>
#include <optional>
#include <string>

#include "assets/geometry/units.h"
#include "render/frontend/detail/scene_parts.h"
#include "render/frontend/pass_behaviour.h"

namespace kamata::render::detail {

namespace {

namespace geo = assets::geometry;

// What a draw of the course needs to find a picture and read it: the scene's table and the rule its pictures are read by (`MipRule`).
struct CourseTextures {
  const TextureTable& table;
  MipRule rule;
};

SceneMesh toSceneMesh(const geo::Mesh<geo::CourseVertex>& mesh) {
  SceneMesh out;
  out.vertices.reserve(mesh.vertices.size());
  for (const geo::CourseVertex& v : mesh.vertices) {
    SceneVertex vertex;
    std::copy(v.position, v.position + 3, vertex.position);
    std::copy(v.colour, v.colour + 4, vertex.colour);
    std::copy(v.uv, v.uv + 2, vertex.uv);
    out.vertices.push_back(vertex);
  }
  out.indices = mesh.indices;
  return out;
}

bool verticesTranslucent(const geo::Mesh<geo::CourseVertex>& mesh, const geo::DrawRange& range) {
  for (std::uint32_t i = range.firstIndex; i < range.firstIndex + range.indexCount; ++i) {
    if (mesh.vertices[mesh.indices[i]].colour[3] < 1.0f) return true;
  }
  return false;
}

// The billboards' vertices appended to a pass's mesh, four to an anchor: the position is the anchor, the normal the corner's offset and the two colours the anchor's (docs/behaviour/course-draw-passes.md 8; the
// shader turns the offsets to face the camera and blends the colours). A batch that carries one colour only blends nothing; one that carries none is white (the colour of an unmodulated texture, 1.0 is the byte 0x80).
// Two triangles to a quad: the strip of four.
std::uint32_t appendBillboards(SceneMesh& mesh, const geo::BillboardBatch& batch) {
  const auto first = static_cast<std::uint32_t>(mesh.indices.size());
  for (const geo::BillboardAnchor& anchor : batch.anchors) {
    const float* colourA = batch.hasColourA ? anchor.colourA : (batch.hasColourB ? anchor.colourB : nullptr);
    const float* colourB = batch.hasColourB ? anchor.colourB : colourA;
    const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
    for (std::size_t k = 0; k < 4; ++k) {
      SceneVertex vertex;
      std::copy(anchor.position, anchor.position + 3, vertex.position);
      std::copy(batch.corner[k], batch.corner[k] + 3, vertex.normal);
      for (std::size_t c = 0; c < 3; ++c) {
        vertex.colour[c] = colourA != nullptr ? colourA[c] : 1.0f;
        vertex.colourB[c] = colourB != nullptr ? colourB[c] : 1.0f;
      }
      vertex.colour[3] = 1.0f;
      std::copy(batch.uv[k], batch.uv[k] + 2, vertex.uv);
      mesh.vertices.push_back(vertex);
    }
    for (const std::uint32_t corner : {0u, 1u, 2u, 1u, 2u, 3u}) mesh.indices.push_back(base + corner);
  }
  return first;
}

// The material context of a lifted surface: its picture's id, and whether the surface is translucent (its vertices are, or its picture is).
core::Outcome<MaterialContext> materialContextOf(const geo::Material& lifted, bool translucent, const CourseTextures& textures) {
  MaterialContext context;
  if (lifted.primitive.textured) {
    auto id = findTexture(textures.table.keys, lifted.texture);
    if (!id.ok()) return core::Outcome<MaterialContext>::failure(id.error);
    context.texture = id.value;
    translucent = translucent || textures.table.translucent[static_cast<std::size_t>(id.value)];
  }
  context.translucent = translucent;
  context.mipRule = textures.rule;
  return core::Outcome<MaterialContext>::success(context);
}

// The window glass's redraw of a strip batch (program 0xA0, docs/behaviour/course-draw-passes.md 6) as an item of its pass: the batch's vertices again, with the redraw's texture coordinates and a colour of 1.0
// (the byte 0x80), the batch's triangles over them. The positions are the batch's own, copied bit for bit, and the draw goes the same vertex path as the batch's, so the two agree to the last bit in depth
// (the redraw draws at an equal depth). Nothing for a redraw that redraws no strip batch; fails for texture coordinates that do not cover the batch's vertices.
core::Outcome<std::optional<MeshItem>> addGlassItem(SceneBuilder& builder, SceneMesh& mesh, const geo::PassGeometry& pass, const geo::RedrawBatch& redraw, const geo::TextureKey& picture, const CourseTextures& textures) {
  using Result = core::Outcome<std::optional<MeshItem>>;
  const auto at = geo::redrawnBatch(pass, redraw);
  if (!at) return Result::success(std::nullopt);
  const geo::DrawRange& base = pass.mesh.ranges[pass.order[*at].item];
  if (!geo::redrawCovers(pass, base, redraw)) return Result::failure("a window glass redraw's texture coordinates do not cover the vertices of the batch it redraws");
  geo::Material lifted = base.material;
  lifted.texture = picture;
  lifted.primitive.textured = true;
  auto context = materialContextOf(lifted, false, textures);   // the glass material does not read whether the picture is translucent: the picture's own alpha is what it blends by
  if (!context.ok()) return Result::failure(context.error);
  const std::uint32_t first = pass.mesh.indices[base.firstIndex];
  const auto firstVertex = static_cast<std::uint32_t>(mesh.vertices.size());
  for (std::size_t k = 0; k < redraw.uv.size(); ++k) {
    SceneVertex vertex = mesh.vertices[first + k];
    std::fill(vertex.colour, vertex.colour + 4, 1.0f);
    vertex.uv[0] = redraw.uv[k][0];
    vertex.uv[1] = redraw.uv[k][1];
    mesh.vertices.push_back(vertex);
  }
  const auto firstIndex = static_cast<std::uint32_t>(mesh.indices.size());
  for (std::uint32_t i = base.firstIndex; i < base.firstIndex + base.indexCount; ++i) mesh.indices.push_back(pass.mesh.indices[i] - first + firstVertex);
  MeshItem item{firstIndex, base.indexCount, builder.addMaterial(convertGlassMaterial(lifted, context.value))};
  item.glass = true;
  std::copy(redraw.position, redraw.position + 3, item.glassPoint);
  return Result::success(item);
}

// The strip batches of a pass that a redraw covers (by their place in the pass's order): the batches whose pixels the redraw tests for the glass's mark, so they write the picture's alpha.
std::vector<bool> redrawnBatches(const geo::PassGeometry& pass) {
  std::vector<bool> redrawn(pass.order.size(), false);
  for (const geo::BatchRef& batch : pass.order) {
    if (batch.kind != geo::BatchKind::Redraw || batch.item >= pass.redraws.size()) continue;
    if (const auto at = geo::redrawnBatch(pass, pass.redraws[batch.item])) redrawn[*at] = true;
  }
  return redrawn;
}

// One lifted pass as a mesh and its draws, in the order the game draws its batches (`PassGeometry::order`): neighbouring strip ranges of one material and contiguous indices are one item; a billboard batch
// is an item of its own (a pass with billboards draws them among its strips, docs/behaviour/course-draw-passes.md 3.1) whose material is the pass's own conversion with the billboard flag. The batches
// that draw nothing here (a flip of the unit's buffers) and the ones plan W8 draws (glow points, flare sprites) add no item. The order must name every strip range exactly once, or a range would never be drawn.
// A redraw of the window glass is an item of its own right where the game draws it, after the batch it redraws (`addGlassItem`), and the batch's material is `convertRedrawn` (it also writes the picture's
// alpha, which the redraw tests): the course's, with `glassPicture` the reflection picture; the sky has no redraws and passes none.
// `convert` makes the renderer's material of a lifted one: the course's or the sky record's.
template <typename Convert, typename ConvertRedrawn>
core::Outcome<MeshDraws> addPass(SceneBuilder& builder, const geo::PassGeometry& pass, const CourseTextures& textures, Convert convert, ConvertRedrawn convertRedrawn, const geo::TextureKey* glassPicture) {
  using Result = core::Outcome<MeshDraws>;
  SceneMesh scene = toSceneMesh(pass.mesh);
  MeshDraws draws;
  std::size_t strips = 0;
  const std::vector<bool> redrawn = glassPicture != nullptr ? redrawnBatches(pass) : std::vector<bool>(pass.order.size(), false);
  for (std::size_t at = 0; at < pass.order.size(); ++at) {
    const geo::BatchRef& batch = pass.order[at];
    switch (batch.kind) {
      case geo::BatchKind::Strips: {
        if (batch.item != strips || batch.item >= pass.mesh.ranges.size()) return Result::failure("the pass's batch order names strip range " + std::to_string(batch.item) + " out of turn (the pass has " + std::to_string(pass.mesh.ranges.size()) + ")");
        ++strips;
        const geo::DrawRange& range = pass.mesh.ranges[batch.item];
        auto context = materialContextOf(range.material, verticesTranslucent(pass.mesh, range), textures);
        if (!context.ok()) return Result::failure(context.error);
        const core::Outcome<Material> material = redrawn[at] ? convertRedrawn(range.material, context.value) : convert(range.material, context.value);
        if (!material.ok()) return Result::failure(material.error);
        appendMerged(draws, {range.firstIndex, range.indexCount, builder.addMaterial(material.value)});
        break;
      }
      case geo::BatchKind::Billboards: {
        if (batch.item >= pass.billboards.size()) return Result::failure("the pass's batch order names billboard batch " + std::to_string(batch.item) + ", and the pass has " + std::to_string(pass.billboards.size()));
        const geo::BillboardBatch& billboards = pass.billboards[batch.item];
        auto context = materialContextOf(billboards.material, false, textures);
        if (!context.ok()) return Result::failure(context.error);
        const core::Outcome<Material> converted = convert(billboards.material, context.value);
        if (!converted.ok()) return Result::failure(converted.error);
        Material material = converted.value;
        material.billboard = true;
        const std::uint32_t first = appendBillboards(scene, billboards);
        appendMerged(draws, {first, static_cast<std::uint32_t>(scene.indices.size()) - first, builder.addMaterial(material)});
        break;
      }
      case geo::BatchKind::Redraw: {
        if (glassPicture == nullptr || batch.item >= pass.redraws.size()) break;
        auto item = addGlassItem(builder, scene, pass, pass.redraws[batch.item], *glassPicture, textures);
        if (!item.ok()) return Result::failure(item.error);
        if (item.value) draws.items.push_back(*item.value);
        break;
      }
      case geo::BatchKind::Flip:
      case geo::BatchKind::Glow:
      case geo::BatchKind::Sprite:
        break;
    }
  }
  if (strips != pass.mesh.ranges.size()) return Result::failure("the pass's batch order names " + std::to_string(strips) + " of its " + std::to_string(pass.mesh.ranges.size()) + " strip ranges");
  draws.mesh = builder.addMesh(std::move(scene));
  return Result::success(std::move(draws));
}

// A lit block's lamps (pass 2) and glares (pass 3) as the scene holds them. The glares' pictures are in the course's textures (the lifted sprites' materials are listed in the texture requests). Three steps, in this order:
// the glow lamps, the glares and the blinking strips.
core::Status addGlowLamps(const geo::PassGeometry& glowPass, SceneBlockLamps& out) {
  for (const geo::BatchRef& batch : glowPass.order) {
    if (batch.kind != geo::BatchKind::Glow) continue;
    if (batch.item >= glowPass.glows.size()) return core::failed("the pass's batch order names glow batch " + std::to_string(batch.item) + ", and the pass has " + std::to_string(glowPass.glows.size()));
    const geo::GlowBatch& glow = glowPass.glows[batch.item];
    for (const auto& position : glow.positions) {
      SceneLamp lamp;
      std::copy(position.begin(), position.end(), lamp.position);
      std::copy(glow.colour, glow.colour + 4, lamp.colour);
      lamp.haloAlpha = glow.haloAlpha;
      out.lamps.push_back(lamp);
    }
  }
  return core::done();
}

core::Status addGlares(SceneBuilder& builder, const geo::PassGeometry& glarePass, const CourseTextures& textures, SceneBlockLamps& out) {
  for (const geo::BatchRef& batch : glarePass.order) {
    if (batch.kind != geo::BatchKind::Sprite) continue;
    if (batch.item >= glarePass.sprites.size()) return core::failed("the pass's batch order names sprite " + std::to_string(batch.item) + ", and the pass has " + std::to_string(glarePass.sprites.size()));
    const geo::SpriteInstance& sprite = glarePass.sprites[batch.item];
    auto context = materialContextOf(sprite.material, false, textures);
    if (!context.ok()) return core::failed(context.error);
    SceneGlare glare;
    const core::Outcome<Material> converted = convertCourseMaterial(sprite.material, context.value);
    if (!converted.ok()) return core::failed(converted.error);
    Material material = converted.value;
    material.state = PassState{};   // the glare pass is drawn by its own pipeline (ScenePipelines::overlay) and tests its depth in the shader: the lifted state would only make pipelines nothing uses
    glare.material = builder.addMaterial(material);
    std::copy(sprite.anchor, sprite.anchor + 3, glare.anchor);
    for (std::size_t k = 0; k < 2; ++k) {
      std::copy(sprite.corner[k], sprite.corner[k] + 3, glare.corner[k]);
      std::copy(sprite.uv[k], sprite.uv[k] + 2, glare.uv[k]);
    }
    if (sprite.parameter[0] < 0 || sprite.parameter[0] >= 120) return core::failed("a glare's blink phase " + std::to_string(sprite.parameter[0]) + " is outside 0 to 119 (docs/behaviour/course-lamps.md 3.2)");
    glare.phase = sprite.parameter[0];
    glare.selector = sprite.parameter[1];
    out.glares.push_back(glare);
  }
  return core::done();
}

core::Status addBlinkStrips(SceneBuilder& builder, const geo::PassGeometry& glarePass, const CourseTextures& textures, SceneBlockLamps& out) {
  // The blinking strips: the strip batches of the program 0x60 in pass 3. The lift keeps a strip's blink phase as its vertices' alpha over 128 (course_pass.cpp `appendStrips`: exact for the phases 0 to 59).
  constexpr std::uint16_t kBlinkProgram = 0x60;
  constexpr std::int32_t kBlinkPeriod = 60;
  const SceneMesh lifted = toSceneMesh(glarePass.mesh);
  for (const geo::BatchRef& batch : glarePass.order) {
    if (batch.kind != geo::BatchKind::Strips || batch.program != kBlinkProgram) continue;
    if (batch.item >= glarePass.mesh.ranges.size()) return core::failed("the pass's batch order names strip range " + std::to_string(batch.item) + ", and the pass has " + std::to_string(glarePass.mesh.ranges.size()));
    const geo::DrawRange& range = glarePass.mesh.ranges[batch.item];
    if (range.indexCount == 0) continue;
    auto context = materialContextOf(range.material, true, textures);
    if (!context.ok()) return core::failed(context.error);
    SceneBlinkStrips strips;
    strips.material = builder.addMaterial(convertBlinkStripMaterial(range.material, context.value));
    std::uint32_t low = lifted.indices[range.firstIndex], high = low;
    for (std::uint32_t i = range.firstIndex; i < range.firstIndex + range.indexCount; ++i) {
      low = std::min(low, lifted.indices[i]);
      high = std::max(high, lifted.indices[i]);
    }
    for (std::uint32_t v = low; v <= high; ++v) {
      const SceneVertex& vertex = lifted.vertices[v];
      const float phase = vertex.colour[3] * 128.0f;
      if (!(phase >= 0.0f && phase < static_cast<float>(kBlinkPeriod)) || phase != static_cast<float>(static_cast<std::int32_t>(phase)))
        return core::failed("a blinking strip's phase is not a whole number of 0 to 59 (docs/behaviour/course-lamps.md 4)");
      strips.vertices.push_back(vertex);
      strips.phase.push_back(static_cast<std::int16_t>(phase));
    }
    for (std::uint32_t i = range.firstIndex; i < range.firstIndex + range.indexCount; ++i) strips.indices.push_back(lifted.indices[i] - low);
    for (std::size_t i = 0; i + 2 < strips.indices.size(); i += 3) {
      if (strips.phase[strips.indices[i]] != strips.phase[strips.indices[i + 1]] || strips.phase[strips.indices[i]] != strips.phase[strips.indices[i + 2]])
        return core::failed("a triangle of the blinking strips joins two strips");
    }
    out.strips.push_back(std::move(strips));
  }
  return core::done();
}

core::Outcome<SceneBlockLamps> lampsOf(SceneBuilder& builder, const geo::PassGeometry& glowPass, const geo::PassGeometry& glarePass, const CourseTextures& textures) {
  using Result = core::Outcome<SceneBlockLamps>;
  SceneBlockLamps out;
  if (auto s = addGlowLamps(glowPass, out); !s.ok()) return Result::failure(s.error);
  if (auto s = addGlares(builder, glarePass, textures, out); !s.ok()) return Result::failure(s.error);
  if (auto s = addBlinkStrips(builder, glarePass, textures, out); !s.ok()) return Result::failure(s.error);
  return Result::success(std::move(out));
}

}  // namespace

// The texture id of a key: its position in the ascending list the texture table was made in.
core::Outcome<TextureId> findTexture(const std::vector<geo::TextureKey>& keys, const geo::TextureKey& key) {
  const auto at = std::lower_bound(keys.begin(), keys.end(), key);
  if (at == keys.end() || *at != key) {
    return core::Outcome<TextureId>::failure("a draw names a texture (texels at block " + std::to_string(key.base) + ") that the course's texture table does not hold");
  }
  return core::Outcome<TextureId>::success(TextureId{static_cast<std::uint32_t>(at - keys.begin())});
}

core::Status addCourse(SceneBuilder& builder, const assets::RenderCourse& course, const TextureTable& table, MipRule rule) {
  const CourseTextures textures{table, rule};
  Scene& scene = builder.scene();
  scene.sun.enabled = course.sun.enabled;
  for (std::size_t i = 0; i < 3; ++i) {
    scene.sun.position[i] = course.sun.position[i] * geo::kPositionUnit;
    scene.sun.colour[i] = course.sun.colour[i] / 255.0f;
  }
  for (std::size_t b = 0; b < course.geometry.blocks.size(); ++b) {
    std::array<MeshDraws, 2> passes;
    for (std::size_t p = 0; p < 2; ++p) {
      auto pass = addPass(builder, course.geometry.blocks[b].passes[p], textures, convertCourseMaterial, convertRedrawnCourseMaterial, &course.redrawTexture);
      if (!pass.ok()) return core::failed("course block " + std::to_string(b) + " pass " + std::to_string(p) + ": " + pass.error);
      passes[p] = std::move(pass.value);
    }
    scene.courseBlocks.push_back(std::move(passes));
    auto lamps = lampsOf(builder, course.geometry.blocks[b].passes[2], course.geometry.blocks[b].passes[3], textures);
    if (!lamps.ok()) return core::failed("course block " + std::to_string(b) + " lamps: " + lamps.error);
    scene.courseLamps.push_back(std::move(lamps.value));
  }
  // The game draws three sky records (docs/behaviour/course-draw-passes.md 1.1, `addSkyDraws`); a record beyond them would never be drawn.
  if (course.geometry.sky.size() > behaviour::kSkyRecordCount) {
    return core::failed("the course has " + std::to_string(course.geometry.sky.size()) + " sky records, and the game draws " + std::to_string(behaviour::kSkyRecordCount) + " (docs/behaviour/course-draw-passes.md 1.1)");
  }
  for (std::size_t s = 0; s < course.geometry.sky.size(); ++s) {
    const auto convertSky = [s](const geo::Material& lifted, const MaterialContext& context) { return core::Outcome<Material>::success(convertSkyMaterial(lifted, context, s)); };
    auto record = addPass(builder, course.geometry.sky[s], textures, convertSky, convertSky, nullptr);
    if (!record.ok()) return core::failed("sky record " + std::to_string(s) + ": " + record.error);
    scene.sky.push_back(std::move(record.value));
  }
  return core::done();
}

}  // namespace kamata::render::detail
