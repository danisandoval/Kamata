// The renderer's scene shader: the course, the sky, the cars and their shadows, one vertex and one pixel entry, told apart by the draw's mode
// (render/execute/execute_layout.h). Everything it reads is reached by index in the descriptor set (the base is a root constant): the material table,
// the transform pairs, the frame constants and the textures. Written for what each surface does (docs/behaviour/render-frontend.md 2 and 5).
#include "rhi/shaders/rhi_heap.hlsli"
#include "rhi/shaders/rhi_samplers.hlsli"
#include "render/execute/execute_layout.h"

struct MaterialGpu {
    uint texture;
    uint flags;
    uint wrapU, wrapV;
    uint regionU, regionV;   // min | max << 16, in texels
    uint maxMip;
    float lodBias;
    uint passTest;            // the alpha test of the material's pass state (PASS_TEST_*)
    uint passShade;           // its texture function, texture alpha, colour unit and blend factor (PASS_*)
    uint cropOrigin;          // the texture cut to the rectangle its draws sample (docs/status/k8/memory.md P1): its corner, x | y << 16, in the whole texture's texels
    uint fullSize;            // the whole texture's width | height << 16; 0: the texture is whole
};
KAMATA_HEAP_DECLARE_STRUCTURED(MaterialGpu);

struct TransformGpu {
    row_major float4x4 world;
    row_major float4x4 previousWorld;
};
KAMATA_HEAP_DECLARE_STRUCTURED(TransformGpu);

struct LitGpu {
    float4 row0, row1, row2;   // M610's rows: a surface's normal in the world times them is the reflected direction
    float4 map;                // x the course's angle, y the fade (0 to 1), z the strips' V offset and w their U offset, in texels
    uint mode, decal, skyTexture, stripTexture;
    uint lightCount;
    uint rtSet, rtOwner, padding;   // K9 RT3: the ray-traced reflection variant reads the ray-tracing set (heap index + 1; 0: no ray) and the draw's owner (rtOwnerOf; 0: none) here; zero elsewhere
    float4 lightDirection[4];  // towards the light, in the world
    float4 lightColour[4];
    float4 ambient;
};
KAMATA_HEAP_DECLARE_STRUCTURED(LitGpu);

cbuffer Root : register(b0) {
    uint gHeapBase;
    uint gMaterial;
    uint gTransform;
    uint gMode;
    float4 gTint;   // a car's paint (white for the course; black with the shadow's strength as its alpha for a shadow)
    uint gLit;   // a lit draw's (a car's body or environment pass, a prop's, a scenery part's, a menu model's): the index of the draw's entry in the lit constants table (its light and its environment); the shadows do not read it
    uint gVariant;   // the part of the material's alpha test the draw takes (PASS_VARIANT_*)
    float2 gUvShift;   // added to the texture coordinates (the window glass's redraw); zero for every other draw
};

float4x4 loadMatrix(ByteAddressBuffer fc, uint offset)
{
    return float4x4(asfloat(fc.Load4(offset)), asfloat(fc.Load4(offset + 16)), asfloat(fc.Load4(offset + 32)), asfloat(fc.Load4(offset + 48)));
}

#ifdef KAMATA_RT_OBJECTS
#include "render/raytrace/shaders/rt_object_light.hlsli"   // (RT lighting L3: the objects' light; this variant only)
#endif

struct VSIn {
    float3 position : POSITION;
    float3 normal : NORMAL;
    float4 colour : COLOR;
    float2 uv : TEXCOORD0;
    float3 colourB : COLOR1;   // a billboard corner's second colour (zero elsewhere)
#ifdef KAMATA_RT_LIGHTING
    // RT lighting (L2a, docs/status/rt/l2a.md): the course's baked light, from the second vertex buffer: the light of the side the vertex's stored normal points to, then of the opposite side.
    float3 lightFront : TEXCOORD1;
    float3 lightBack : TEXCOORD2;
#endif
};

// The opening cinematic's character: a row (a mesh vertex) names the slot of its skinned vertex and the flags of what the table gives in its normal's first two floats (render::setCharacterSlot).
struct CharacterVertexGpu {
    float4 world;    // x, y, z in the world
    float4 colour;   // the lit colour over 128
    float2 uv;       // the reflection's coordinates over the pass's size
};
KAMATA_HEAP_DECLARE_STRUCTURED(CharacterVertexGpu);
uint characterSlotOf(float3 rowNormal) { return (uint)rowNormal.x; }
uint characterFlagsOf(float3 rowNormal) { return (uint)rowNormal.y; }

struct VSOut {
    float4 pos : SV_Position;
    float4 colour : COLOR;
    float2 uv : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 clipNow : TEXCOORD2;      // unjittered clip position, now and in the last frame: the motion vector
    float4 clipBefore : TEXCOORD3;
    float3 carLight : TEXCOORD4;     // a car's draws: the brightness and the reflected direction of the vertex, which the game computes per vertex and the chip interpolates
    float3 carReflection : TEXCOORD5;
    float carFarSide : TEXCOORD6;     // an environment surface of types 6 and 7: 1 at a vertex whose reflected direction does not face the map (e.z not below zero), 0 elsewhere
#if defined(KAMATA_RT_REFLECT) || defined(KAMATA_RT_OBJECTS)
    float3 worldPosition : TEXCOORD7; // (the look checkpoint's ray-traced reflection variant and RT lighting's object variant only: the surface's place in the world)
#endif
#ifdef KAMATA_RT_OBJECTS
    float3 sunLight : TEXCOORD8;      // (RT lighting L3: a car-shaded draw's sun term, n.L times the sun's colour, per vertex: the pixel shader multiplies it by the shadow ray's answer)
#endif
};

// Course-draw-passes.md 1.5. The same visibility scales the entire sun fan. Evaluate at its centre vertex only.
float sunVisibility(float2 centre)
{
    ByteAddressBuffer fc = KAMATA_HEAP(ByteBuffer, gHeapBase + SCENE_SLOT_FRAME);
    Texture2D<float> depth = KAMATA_HEAP(Tex2DFloat, gHeapBase + SCENE_SLOT_DEPTH);
    const float2 size = float2(fc.Load(FC_RENDER_WIDTH), fc.Load(FC_RENDER_WIDTH + 4));
    const float2 scale = float2(size.y * REFERENCE_ASPECT / REFERENCE_COLUMNS, size.y * 2.0 / REFERENCE_ROWS);
    const float2 border = float2(32, 16) * scale;
    float visible = 0.0;
    [loop] for (int y = -3; y <= 4; ++y) {
        [loop] for (int x = -7; x <= 8; ++x) {
            const float2 tap = centre + float2(x, y) * scale;
            if (any(tap < border) || any(tap >= size - border)) continue;
            if (depth.Load(int3(int2(tap), 0)) == 0.0) visible += 1.0;
        }
    }
    return visible / 128.0;
}

VSOut main_vs(VSIn v)
{
    if (gMode == MODE_HALO || gMode == MODE_GLARE) {
        // A lamp's halo or a glare: the vertex is already in clip space (x, y) with the depth the shader tests (z), and carries what the pixel shader reads (docs/behaviour/course-lamps.md 2 and 3). The normal and the second
        // colour travel as they are.
        VSOut o = (VSOut)0;
        o.pos = float4(v.position, 1.0);
        o.colour = v.colour;
        if (gMode == MODE_HALO && v.normal.z == 0.0 && v.colour.a > 0.0)
            o.colour.a *= sunVisibility(v.colourB.xy);
        o.uv = v.uv;
        o.normal = v.normal;
        o.carLight = v.colourB;
        return o;
    }
    ByteAddressBuffer fc = KAMATA_HEAP(ByteBuffer, gHeapBase + SCENE_SLOT_FRAME);
    StructuredBuffer<TransformGpu> transforms = KAMATA_HEAP(TransformGpu, gHeapBase + SCENE_SLOT_TRANSFORMS);
    StructuredBuffer<MaterialGpu> materials = KAMATA_HEAP(MaterialGpu, gHeapBase + SCENE_SLOT_MATERIALS);
    if (gMode == MODE_CHARACTER) {
        // Only loads and selects, no arithmetic: the floats the rest of the shader sees are the table's (and the row's) own.
        StructuredBuffer<CharacterVertexGpu> table = KAMATA_HEAP(CharacterVertexGpu, gHeapBase + SCENE_SLOT_CHARACTER);
        const CharacterVertexGpu entry = table[characterSlotOf(v.normal)];
        const uint flags = characterFlagsOf(v.normal);
        v.position = entry.world.xyz;
        if ((flags & CHARACTER_ROW_COLOUR) != 0) v.colour = entry.colour;
        if ((flags & CHARACTER_ROW_UV) != 0) v.uv = entry.uv;
        v.normal = float3(0.0, 0.0, 0.0);
        v.colourB = float3(0.0, 0.0, 0.0);
    }
    float4 p = float4(v.position, 1.0);
    float4 pBefore = p;   // the same vertex in the last frame (a billboard's corners turn with the camera)
#ifdef KAMATA_RT_LIGHTING
    float3 bakedLight = float3(1.0, 1.0, 1.0);   // (the course's light of the side that faces the camera, chosen below)
#endif
    VSOut o;
    o.colour = v.colour;
    if (gMode == MODE_MENU_FLOOR && v.colourB.x != 0.0) o.colour.a = max(v.colourB.y - gTint.w, 0.0) / 128.0;   // the floor tile's fade (`0x257F00`): the colour entry's alpha byte less the tile's step (the draw's tint alpha), held at 0
    o.uv = v.uv + gUvShift;
    if ((materials[gMaterial].flags & MAT_BILLBOARD) != 0) {
        // A billboard corner (docs/behaviour/course-draw-passes.md 8): the vertex is the quad's anchor and the normal the corner's offset in the quad's own frame. The offset is turned about the vertical axis like the
        // camera: its x along the camera's right axis in the ground plane, its z along the look direction's, its y as it is (the program 0xC0's own arithmetic, unnormalised). The two colours are blended by the frame's weight.
        const float4 axes = asfloat(fc.Load4(FC_BILLBOARD_AXES));
        const float weight = asfloat(fc.Load(FC_BILLBOARD_WEIGHT));
        const float4 axesBefore = asfloat(fc.Load4(FC_PREVIOUS_BILLBOARD_AXES));
        p.xyz += float3(axes.x * v.normal.x + axes.z * v.normal.z, v.normal.y, axes.y * v.normal.x + axes.w * v.normal.z);
        pBefore.xyz += float3(axesBefore.x * v.normal.x + axesBefore.z * v.normal.z, v.normal.y, axesBefore.y * v.normal.x + axesBefore.w * v.normal.z);
        o.colour.rgb = lerp(v.colour.rgb, v.colourB, weight);
    }
    if (gMode == MODE_SKY) {
#if defined(KAMATA_RT_REFLECT) || defined(KAMATA_RT_OBJECTS)
        o.worldPosition = float3(0, 0, 0);
#endif
        o.pos = mul(p, loadMatrix(fc, FC_SKY));
        o.pos.z = 0.0;   // the far plane (reversed-Z): the sky is behind everything, and the finite far plane never clips it
        o.clipNow = mul(p, loadMatrix(fc, FC_UNJITTERED_SKY));
        o.clipBefore = mul(p, loadMatrix(fc, FC_PREVIOUS_UNJITTERED_SKY));
        o.normal = float3(0, 0, 0);
    } else {
        const TransformGpu t = transforms[gTransform];
        const float4 world = mul(p, t.world);
#if defined(KAMATA_RT_REFLECT) || defined(KAMATA_RT_OBJECTS)
        o.worldPosition = world.xyz;
#endif
        o.pos = mul(world, loadMatrix(fc, FC_VIEW_PROJECTION));
        o.clipNow = mul(world, loadMatrix(fc, FC_UNJITTERED));
        o.clipBefore = mul(mul(pBefore, t.previousWorld), loadMatrix(fc, FC_PREVIOUS_UNJITTERED));
        o.normal = (materials[gMaterial].flags & MAT_BILLBOARD) != 0 ? float3(0, 0, 0) : mul(float4(v.normal, 0.0), t.world).xyz;
#ifdef KAMATA_RT_LIGHTING
        // Each vertex takes the baked light of the side that faces the camera, by its own normal and place (so the choice does not depend on the sign of the stored normal, which a strip's alternating winding leaves arbitrary);
        // the chip then interpolates the chosen values.
        const float3 toEye = asfloat(fc.Load4(FC_CAMERA)).xyz - world.xyz;
        bakedLight = dot(o.normal, toEye) >= 0.0 ? v.lightFront : v.lightBack;
#endif
        if (gMode == MODE_SWEEP) {
            // The turntable sweep (VU0 program 0x60, docs/behaviour/menus/status_report.md, "The turntable sweep"): S = clamp((world (M / scalar)).x + 0.5, -10000, 10000), T from y; the program hands the chip (S, T, 1) times Q, so the chip
            // interpolates them with perspective, as here. Rows 0 and 1 of the draw's constants are the matrix's first two columns. The material clamps the read to the picture's edge.
            StructuredBuffer<LitGpu> sweepLit = KAMATA_HEAP(LitGpu, gHeapBase + SCENE_SLOT_LIT);
            const LitGpu sweep = sweepLit[gLit];
            o.uv = clamp(float2(dot(world, sweep.row0), dot(world, sweep.row1)) + 0.5, -10000.0, 10000.0);
        }
    }
    o.carLight = float3(1.0, 1.0, 1.0);
#ifdef KAMATA_RT_OBJECTS
    o.sunLight = float3(0.0, 0.0, 0.0);
#endif
#ifdef KAMATA_RT_LIGHTING
    if (gMode == MODE_WORLD) o.carLight = bakedLight;   // (this variant draws the course's world surfaces only)
#endif
    o.carReflection = float3(0.0, 0.0, -1.0);
    o.carFarSide = 0.0;
    if (gMode == MODE_CAR || gMode == MODE_ENV) {
        // The original's VU0 program lights and reflects each vertex of a car's part (the light as its normal against the car's lights, the direction as the normal as a row times the environment matrix, docs/formats/ENV_MAP.md 6)
        // and the chip interpolates the results: they are computed here, not per pixel (a per-pixel renormalised normal keeps the direction's length across a large triangle, where the game's shortens).
        StructuredBuffer<LitGpu> litVertex = KAMATA_HEAP(LitGpu, gHeapBase + SCENE_SLOT_LIT);
        const LitGpu c = litVertex[gLit];
        const float3 n = normalize(o.normal);
#ifdef KAMATA_RT_OBJECTS
        // RT lighting L3 (rt_object_light.hlsli): the probe of this draw's transform and the object's nearest lamps are the ambient; the sun's n.L is kept apart for the pixel's shadow ray. The lit constants' lights are the frontend's
        // (`addRtObjectLight`: the one sun, or none); their ambient is not read.
        const uint rtBase = c.rtSet - 1u;
        StructuredBuffer<RtProbeGpu> probes = KAMATA_HEAP(RtProbeGpu, rtBase + RT_SLOT_PROBES);
        const RtProbeGpu probe = probes[gTransform];
        float3 sun = float3(0.0, 0.0, 0.0);
        for (uint k = 0; k < min(c.lightCount, 4u); ++k) sun += max(dot(n, c.lightDirection[k].xyz), 0.0) * c.lightColour[k].xyz;
        float3 probeLight = rtProbeLight(probe, n);
        if ((c.rtOwner >> LG_OWNER_KIND_SHIFT) == LG_OWNER_CAR) probeLight *= lerp(RT_CAR_PROBE_OPEN_SCALE, 1.0, probe.cube[0].w);   // a car's probe light (owner's "car sheen"): `kRtCarProbeOpenScale` in the open, 1 in a tunnel (the probe's own tunnelness)
        o.carLight = probeLight + rtLampLight(rtBase, probe, o.worldPosition, n);
        o.sunLight = sun;
#else
        float3 brightness = c.ambient.xyz;
        for (uint k = 0; k < min(c.lightCount, 4u); ++k) brightness += max(dot(n, c.lightDirection[k].xyz), 0.0) * c.lightColour[k].xyz;
        o.carLight = brightness;
#endif
        o.carReflection = n.x * c.row0.xyz + n.y * c.row1.xyz + n.z * c.row2.xyz;
        o.carFarSide = ((materials[gMaterial].flags & MAT_FRONT_ONLY) != 0 && (asuint(o.carReflection.z) >> 31) == 0u) ? 1.0 : 0.0;   // the game's test is the sign flag: a negative zero counts as facing the map
    }
    return o;
}

// The texel the material's texture gives at `uv`: the game's wrap modes per axis (the region ones in texels), the filter and the level of detail. The
// level of detail comes from the unwrapped coordinate, whose derivatives do not jump at a seam. Two repeating axes use the hardware's wrap; an axis
// that repeats beside one that does not wraps by hand and reads through the clamping sampler (a bilinear read at the seam clamps instead of blending
// across it).
// A texture cut to the rectangle its draws sample (`fullSize` set; docs/status/k8/memory.md P1): the coordinate, the wraps and the regions are the whole texture's, as before, and the read moves to the
// rectangle at the end: (texel - corner) / the rectangle's size. The rectangle's size and the whole's are powers of two and its corner whole texels, so the move is exact in float. The level of detail is
// read on the declared coordinate scaled by the whole's size over the rectangle's (a power of two: exact), with no corner: a derivative ignores a constant offset, and the raw coordinate (on a region
// clamp's axis, or in a helper lane) may be far from the rectangle, where subtracting the corner would round. Selects, not branches (the Deck's SPIR-V, PLAN K11 "Shaders").
// A scene texture's read (execute_layout.h, SCENE_TEXTURE_ALPHA): its colour times (1, 1, 1, its alpha entry's red), the two read by the same sampler at the same place. A compressed texture's colour
// decodes to an alpha of exactly 1 and its plane holds the alpha; an RGBA8 texture's alpha entry is a texel of 1 everywhere. The product is exact either way: an RGBA8 texture reads as before.
float4 tapGrad(Texture2D<float4> colour, Texture2D<float4> alpha, SamplerState s, float2 coord, float2 gradX, float2 gradY)
{
    return colour.SampleGrad(s, coord, gradX, gradY) * float4(1.0, 1.0, 1.0, alpha.SampleGrad(s, coord, gradX, gradY).r);
}
float4 tapLevel(Texture2D<float4> colour, Texture2D<float4> alpha, SamplerState s, float2 coord, float lod)
{
    return colour.SampleLevel(s, coord, lod) * float4(1.0, 1.0, 1.0, alpha.SampleLevel(s, coord, lod).r);
}

float4 sampleTexture(MaterialGpu m, float2 uv)
{
    Texture2D<float4> t = KAMATA_HEAP(Tex2DFloat4, gHeapBase + SCENE_TEXTURE_COLOUR(m.texture));
    Texture2D<float4> a = KAMATA_HEAP(Tex2DFloat4, gHeapBase + SCENE_TEXTURE_ALPHA(m.texture));
#ifdef KAMATA_SIMPLE_WRAP
    // The build for the materials whose two axes both repeat or both clamp (`simpleWraps`, pipelines.cpp): what the code below does for them, with nothing else in the program.
    // Neither wrap is done by hand and no region is read, so the coordinate is the declared one, moved to the rectangle of a cut texture by the same expressions, and the sampler wraps or clamps both axes.
    {
        float2 lodUv = uv, coord = uv;
        if (m.fullSize != 0u) {
            uint width, height, levels;
            t.GetDimensions(0, width, height, levels);
            const float2 stored = float2(width, height);
            const float2 size = float2(m.fullSize & 0xFFFFu, m.fullSize >> 16);
            const float2 corner = float2(m.cropOrigin & 0xFFFFu, m.cropOrigin >> 16);
            lodUv = uv * (size / stored);
            coord = (uv * size - corner) / stored;
        }
        float lod = 0.0;
        if (m.flags & MAT_MIPMAPPED) lod = clamp(t.CalculateLevelOfDetail(gLinearClamp, lodUv) + m.lodBias, 0.0, float(m.maxMip));
        const bool repeats = m.wrapU == 0;   // (and `wrapV`: the two are equal)
        // The player's texture filtering (`MAT_ANISO`): the hardware's own level of detail and anisotropy, from the gradients of the unwrapped coordinate (the same `lodUv`: the cropped texture's scale is in the gradient, its corner is not),
        // taken in uniform control flow; the game's filter, bias and cap are not read. The sampler's 16x is the device's (`DeviceOptions::anisotropy`).
        const float2 gradX = ddx(lodUv), gradY = ddy(lodUv);
        if ((m.flags & MAT_ANISO) != 0) return repeats ? tapGrad(t, a, gAnisoWrap, coord, gradX, gradY) : tapGrad(t, a, gAnisoClamp, coord, gradX, gradY);
        if ((m.flags & MAT_MAG_LINEAR) != 0 || (m.flags & MAT_MIN_LINEAR) != 0) {
            return repeats ? tapLevel(t, a, gLinearWrap, coord, lod) : tapLevel(t, a, gLinearClamp, coord, lod);
        }
        return repeats ? tapLevel(t, a, gPointWrap, coord, lod) : tapLevel(t, a, gPointClamp, coord, lod);
    }
#else
    uint width, height, levels;
    t.GetDimensions(0, width, height, levels);
    const float2 stored = float2(width, height);
    const bool cropped = m.fullSize != 0u;
    const float2 size = cropped ? float2(m.fullSize & 0xFFFFu, m.fullSize >> 16) : stored;
    const float2 corner = float2(m.cropOrigin & 0xFFFFu, m.cropOrigin >> 16);
    const uint wraps[2] = {m.wrapU, m.wrapV};
    const uint regions[2] = {m.regionU, m.regionV};
    const bool allRepeat = m.wrapU == 0 && m.wrapV == 0;
    float lod = 0.0;
    const float2 lodUv = cropped ? uv * (size / stored) : uv;
    if (m.flags & MAT_MIPMAPPED) lod = clamp(t.CalculateLevelOfDetail(gLinearClamp, lodUv) + m.lodBias, 0.0, float(m.maxMip));
    const float2 gradX = ddx(lodUv), gradY = ddy(lodUv);   // (`MAT_ANISO`, as above: taken before the wraps, in uniform control flow)
    float2 coord = uv;
    for (uint axis = 0; axis < 2; ++axis) {
        const uint wrapMode = wraps[axis];
        const float texel = coord[axis] * size[axis];
        const float lo = float(regions[axis] & 0xFFFFu);
        const float hi = float(regions[axis] >> 16);
        if (wrapMode == 0 && !allRepeat) {
            coord[axis] = frac(coord[axis]);
        } else if (wrapMode == 2) {         // region clamp: between the region's texels
            coord[axis] = clamp(texel, lo + 0.5, hi + 0.5) / size[axis];
        } else if (wrapMode == 3) {         // region repeat: the game's (u & min) | max on the texel number (two's complement for a negative one)
            const uint whole = (uint(int(floor(texel))) & uint(lo)) | uint(hi);
            coord[axis] = (float(whole) + frac(texel)) / size[axis];
        }
    }
    coord = cropped ? (coord * size - corner) / stored : coord;
    if ((m.flags & MAT_ANISO) != 0) return allRepeat ? tapGrad(t, a, gAnisoWrap, coord, gradX, gradY) : tapGrad(t, a, gAnisoClamp, coord, gradX, gradY);
    const bool linearFilter = (m.flags & MAT_MAG_LINEAR) != 0 || (m.flags & MAT_MIN_LINEAR) != 0;
    if (linearFilter) {
        return allRepeat ? tapLevel(t, a, gLinearWrap, coord, lod) : tapLevel(t, a, gLinearClamp, coord, lod);
    }
    return allRepeat ? tapLevel(t, a, gPointWrap, coord, lod) : tapLevel(t, a, gPointClamp, coord, lod);
#endif
}

// The cars' reflection map read at the map pixel of a reflected direction (docs/formats/ENV_MAP.md; docs/status/k3b-cars.md 8). The game draws the map into a 256 x 256 picture: mode 2
// stretches the sky over all of it, and the strips (the panorama wrapped on an orthographic sphere of radius 126 about (128, 128), the sphere's grid turned by minus the course's angle)
// go over it by source-over; mode 1 has the strips alone. Here the sphere is inverted for the pixel: the latitude and the longitude of the point give the panorama's texel, read with
// the picture's own repeat in U and clamp in V.
float3 environmentMap(LitGpu e, float2 xy)
{
    const float2 p = (xy + 1.0) * 128.0;
    const float2 d = p - 128.0;
    const float c = cos(e.map.x), s = sin(e.map.x);
    const float2 q = float2(d.x * c - d.y * s, d.x * s + d.y * c);   // undo the turn of the grid by minus the angle
    const float fade = e.map.y;
    float3 colour = float3(0, 0, 0);
    if (e.mode == ENV_MODE_OPEN || e.mode == ENV_MODE_SKY_ONLY) {
        Texture2D<float4> sky = KAMATA_HEAP(Tex2DFloat4, gHeapBase + SCENE_TEXTURE_COLOUR(e.skyTexture));   // (its colour only: the alpha is not read)
        colour = sky.SampleLevel(gLinearClamp, p / 256.0, 0).rgb * fade;
        // The scenery objects read the sky picture as it is (docs/behaviour/scenery-objects.md 6: the game's environment list for them is the picture at block 0x1180 itself, not a car's map).
        if (e.mode == ENV_MODE_SKY_ONLY) return colour;
    }
    const float cosLat = q.y / 126.0;
    if (dot(q, q) <= 126.0 * 126.0) {
        const float sinLat = sqrt(max(1.0 - cosLat * cosLat, 1e-6));
        const float cosLon = clamp(-q.x / 126.0 / sinLat, -1.0, 1.0);
        const float lat = acos(clamp(cosLat, -1.0, 1.0)), lon = acos(cosLon);
        Texture2D<float4> strips = KAMATA_HEAP(Tex2DFloat4, gHeapBase + SCENE_TEXTURE_COLOUR(e.stripTexture));
        Texture2D<float4> stripAlpha = KAMATA_HEAP(Tex2DFloat4, gHeapBase + SCENE_TEXTURE_ALPHA(e.stripTexture));
        uint width, height, levels;
        strips.GetDimensions(0, width, height, levels);
        const float u = 128.0 * lon / 3.14159265 + e.map.w;
        const float v = clamp(128.0 * lat / 3.14159265 + (e.map.z - 128.0), 0.5, float(height) - 0.5);
        const float4 strip = tapLevel(strips, stripAlpha, gLinearWrap, float2(u / float(width), v / float(height)), 0);
        // The strips go over by source-over (ALPHA 0x44): their texels are black and the picture's alpha mask (its lower rows, docs/formats/ENV_MAP.md 5) decides how much of the sky they cover.
        colour = lerp(colour, strip.rgb * fade, strip.a);
    }
    return colour;
}

struct PSOut {
    float4 colour : SV_Target0;
    float2 motion : SV_Target1;
    float reactive : SV_Target2;
#if defined(KAMATA_RT_LIGHTING) || defined(KAMATA_RT_OBJECTS)
    float4 light : SV_Target3;   // RT lighting L4: the light the albedo was multiplied by (rgb) and whether it counts (a: 1 stores, 0 keeps what is there); the dynamic light's pass reads it (rt_dynamic.hlsl)
#endif
#ifdef KAMATA_STENCIL_REF
    uint stencil : SV_StencilRef;   // the stencil mark of the pixel (K10 draw steps): the bit the picture's alpha carries, which the pipeline's Replace writes
#endif
};

// The game's alpha test on a pixel's alpha: the alpha as the byte (0x80 is one) against the reference, by the stated compare (the order of `render::Compare`).
// Branch-free on purpose: written as an early return plus a switch of returns, DXC merged the "disabled" and ALWAYS returns and vkd3d-proton's dxil-spirv then
// left the switch by an unstructured branch; Mesa's SPIR-V reader (the Steam Deck's RADV) refuses that SPIR-V and the pipeline's creation crashed.
bool alphaTestPasses(uint test, float alpha)
{
    const uint a = uint(saturate(alpha) * 128.0 + 0.5);
    const uint reference = (test >> PASS_TEST_REF_SHIFT) & 0xFFu;
    const uint compare = (test >> PASS_TEST_COMPARE_SHIFT) & 7u;
    // One bit per compare (bit n = the PASS_COMPARE_* value n) that this alpha passes.
    const uint passing = (1u << PASS_COMPARE_ALWAYS)
                       | (a < reference ? (1u << PASS_COMPARE_LESS) : 0u)
                       | (a <= reference ? (1u << PASS_COMPARE_LESS_EQUAL) : 0u)
                       | (a == reference ? (1u << PASS_COMPARE_EQUAL) : 0u)
                       | (a >= reference ? (1u << PASS_COMPARE_GREATER_EQUAL) : 0u)
                       | (a > reference ? (1u << PASS_COMPARE_GREATER) : 0u)
                       | (a != reference ? (1u << PASS_COMPARE_NOT_EQUAL) : 0u);
    return ((~test & PASS_TEST_ENABLED) | ((passing >> compare) & 1u)) != 0u;   // not enabled, or the compare passes
}

// ---- the course's lamps (docs/behaviour/course-lamps.md) ----------------------------------------------------------------------------------------------------------------------------------------

// The game draws a lamp's glow twice: a coloured disc into a buffer (a fan of twelve triangles whose alpha falls from the centre to the rim, drawn only where it is nearer than the scene), then the halo's fans, which sample that
// buffer bilinearly along the spokes of their own shape. The buffer is not made here: each halo pixel reads the four texels the bilinear read would and evaluates the disc at each, the disc being a twelve-sided ring (a regular
// one, scaled in y: the picture's lines are half the columns' height) with alpha 1 - r / apothem, and the scene's depth at the texel.
// The disc's alpha at an offset from its centre in the game's columns and field lines, for a ring of radius `radius` columns (the ring's first point at angle -pi, then each 30 degrees on), centre alpha `centre`. Zero outside.
float discAlphaAt(float2 offset, float radius, float centre)
{
    const float2 q = float2(offset.x, offset.y / LAMP_RING_Y_SCALE) / radius;
    const float length2 = dot(q, q);
    if (length2 < 1e-12) return centre;
    const float angle = atan2(q.y, q.x);
    const float sector = min(floor((angle - LAMP_RING_START) / LAMP_RING_STEP), LAMP_RING_POINTS - 1.0);
    const float middle = (sector + 0.5) * LAMP_RING_STEP + LAMP_RING_START;
    const float ring = sqrt(length2) * cos(angle - middle) / cos(0.5 * LAMP_RING_STEP);   // 1 on the ring's edge
    return ring < 1.0 ? centre * (1.0 - ring) : 0.0;
}

PSOut overlayOut(float3 rgb)
{
    PSOut o;
    o.colour = float4(rgb, 0.0);
    o.motion = float2(0.0, 0.0);
    o.reactive = 0.0;
#if defined(KAMATA_RT_LIGHTING) || defined(KAMATA_RT_OBJECTS)
    o.light = float4(0.0, 0.0, 0.0, 0.0);
#endif
#ifdef KAMATA_STENCIL_REF
    o.stencil = 0;   // (no pipeline with this shader draws a halo or a glare)
#endif
    return o;
}

PSOut haloPixel(VSOut i)
{
    if (i.normal.z == 0.0) return overlayOut(i.colour.rgb * i.colour.a);
    ByteAddressBuffer fc = KAMATA_HEAP(ByteBuffer, gHeapBase + SCENE_SLOT_FRAME);
    Texture2D<float> depth = KAMATA_HEAP(Tex2DFloat, gHeapBase + SCENE_SLOT_DEPTH);
    const uint2 size = uint2(fc.Load(FC_RENDER_WIDTH), fc.Load(FC_RENDER_WIDTH + 4));
    const float2 centreGame = i.normal.xy;     // the lamp's centre in the picture's columns and field lines
    const float radius = i.normal.z;           // the disc's radius in columns
    const float2 centreOut = i.carLight.xy;    // and in output pixels
    const float discAlpha = i.carLight.z;
    const float2 outputPerGame = float2(float(size.y) * REFERENCE_ASPECT / REFERENCE_COLUMNS, float(size.y) * 2.0 / REFERENCE_ROWS);   // output pixels per column and per field line
    // The bilinear read at this pixel's place on the disc: the buffer's texels are one column wide and one line high, with their centres half way.
    const float2 at = centreGame + i.uv - 0.5;
    const float2 first = floor(at);
    const float2 fraction = at - first;
    float3 texel = float3(0.0, 0.0, 0.0);
    [unroll] for (uint k = 0; k < 4; ++k) {
        const float2 step = float2(k & 1, k >> 1);
        const float2 tap = first + step + 0.5;
        const float weight = (step.x > 0.5 ? fraction.x : 1.0 - fraction.x) * (step.y > 0.5 ? fraction.y : 1.0 - fraction.y);
        const float alpha = discAlphaAt(tap - centreGame, radius, discAlpha);
        if (alpha <= 0.0) continue;
        const int2 pixel = int2(floor(centreOut + (tap - centreGame) * outputPerGame));
        if (any(pixel < 0) || any(pixel >= int2(size))) continue;
        if (i.pos.z >= depth.Load(int3(pixel, 0))) texel += weight * min(alpha, 1.0) * i.colour.rgb;   // the disc is drawn where it is at least as near as the scene; the buffer holds no more than one
    }
    return overlayOut(texel * i.colour.a);
}

PSOut glarePixel(VSOut i)
{
    Texture2D<float> depth = KAMATA_HEAP(Tex2DFloat, gHeapBase + SCENE_SLOT_DEPTH);
    StructuredBuffer<MaterialGpu> materials = KAMATA_HEAP(MaterialGpu, gHeapBase + SCENE_SLOT_MATERIALS);
    const float4 texel = sampleTexture(materials[gMaterial], i.uv);
    if (i.pos.z < depth.Load(int3(int2(i.pos.xy), 0))) discard;
    // Modulated by a vertex colour of 255 (the texel twice, held at one), its alpha the texel's times the glare's blink alpha, added to the picture.
    return overlayOut(saturate(texel.rgb * (255.0 / 128.0)) * saturate(texel.a * i.colour.a));
}

#ifdef KAMATA_RT_REFLECT
#include "render/raytrace/shaders/rt_reflect.hlsli"
#endif

#ifdef KAMATA_RT_OBJECTS
bool rtCarOwner(uint owner) { return (owner >> LG_OWNER_KIND_SHIFT) == LG_OWNER_CAR; }

// A soft shoulder on the brightest channel: unchanged up to `knee`, then it approaches `ceiling` (the slope is 1 at the knee and falls smoothly); the other channels scale with it, so the colour is kept.
float3 rtShoulder(float3 c, float knee, float ceiling)
{
    const float m = max(c.r, max(c.g, c.b));
    if (m <= knee) return c;
    const float room = ceiling - knee;
    const float held = knee + room * (1.0 - exp(-(m - knee) / room));
    return c * (held / m);
}
#endif

// The lamps' halos and glares are drawn with entry points of their own, and the plain steps' builds of the scene shader have `KAMATA_NO_OVERLAY`: the code of the halo (a bilinear read of a twelve-sided disc) and of the
// glare (with its discard) is then not in the program every scene draw runs. The other variants (stencil reference, ray tracing, RT lighting) keep the dispatch below, which they never reach.
PSOut halo_ps(VSOut i) { return haloPixel(i); }
PSOut glare_ps(VSOut i) { return glarePixel(i); }

// `KAMATA_WORLD_MODE` (the plain steps' second build): the shader of the draws that are not a car's body, environment or shadow (the course, the sky, the sweep, the character, the menus' floor), with the mode tests of the three
// that are not known at compile time: no light constants, no reflection, no shadow. The arithmetic of what is left is the car-capable build's.
#ifdef KAMATA_WORLD_MODE
#define PS_IS_CAR false
#define PS_IS_ENV false
#define PS_IS_SHADOW false
#else
#define PS_IS_CAR (gMode == MODE_CAR || gMode == MODE_ENV)
#define PS_IS_ENV (gMode == MODE_ENV)
#define PS_IS_SHADOW (gMode == MODE_SHADOW)
#endif

PSOut main_ps(VSOut i)
{
#ifndef KAMATA_NO_OVERLAY
    if (gMode == MODE_HALO) return haloPixel(i);
    if (gMode == MODE_GLARE) return glarePixel(i);
#endif
    ByteAddressBuffer fc = KAMATA_HEAP(ByteBuffer, gHeapBase + SCENE_SLOT_FRAME);
    StructuredBuffer<MaterialGpu> materials = KAMATA_HEAP(MaterialGpu, gHeapBase + SCENE_SLOT_MATERIALS);
    const MaterialGpu m = materials[gMaterial];

    const bool isCar = PS_IS_CAR;
#if defined(KAMATA_RT_LIGHTING) || defined(KAMATA_RT_OBJECTS)
    // (RT lighting L4: what the light target takes from this pixel: an opaque pixel the variant does not light stores zero, so the dynamic light's pass leaves it alone; a blended draw and the environment passes keep what is there)
    float4 rtLight = float4(0.0, 0.0, 0.0, ((materials[gMaterial].flags & MAT_BLENDED) != 0 || gMode == MODE_ENV) ? 0.0 : 1.0);
#endif
    StructuredBuffer<LitGpu> lits = KAMATA_HEAP(LitGpu, gHeapBase + SCENE_SLOT_LIT);
    const LitGpu lit = lits[isCar ? gLit : 0];
    const bool textured = (m.flags & MAT_TEXTURED) != 0;
    float4 base = i.colour;
    // An untextured surface's vertex colour (a car's part, the course, the sky) is drawn as it is, the byte over 255; a textured one is modulated, the byte over 128 (docs/behaviour/car-draw-passes.md 2,
    // docs/behaviour/course-draw-passes.md 2). The lifted colour is the byte over 128 in both.
    if (!textured && (m.passShade & PASS_COLOUR_OVER_255) != 0) base.rgb *= 128.0 / 255.0;
    if (isCar) {
        // The draw's tint colours a car: the blocks that take their colour from the car's table take it as their colour, the lit blocks multiply by it. The
        // frontend sends white for a car (its paint is in the textures).
        if ((m.flags & MAT_PAINT) != 0) base = gTint;   // the table colour: its alpha is the vertex alpha of these blocks
        else if ((m.flags & MAT_LIT) != 0) base.rgb *= gTint.rgb;
    }
#ifdef KAMATA_RT_OBJECTS
    // RT lighting L3: a prop (the props' lit constants carry `padding` 1, `kLitPropMark`) is baked in the game, its vertex colour carrying its light, as the course's does; like the course (docs/status/rt/l1.md) its
    // albedo is the texture times the class factor and ALL its light is Kamata's. A table-coloured block (a signal lamp: MAT_PAINT), a decal and a billboard keep the game's colour.
    const bool propLit = gMode == MODE_CAR && lit.padding == LG_PROP_MARK && textured && (m.flags & (MAT_PAINT | MAT_BILLBOARD)) == 0u && (m.passShade & PASS_DECAL) == 0u;
    if (propLit) base.rgb = float3(1.0, 1.0, 1.0);
    if (isCar && ((m.flags & MAT_LIT) != 0 || propLit)) {
#else
    if (isCar && (m.flags & MAT_LIT) != 0) {
#endif
        // Each car is lit with its own light (the game lights a car by where it is on the course), per vertex.
#ifdef KAMATA_RT_OBJECTS
        {
            // RT lighting L3: the probe and the lamps (per vertex) plus the sun, which a ray from this pixel decides, times the material's class factor (the course's; 1 where it has none).
            const uint rtBase = lit.rtSet - 1u;
            const float3 geometric = cross(ddx(i.worldPosition), ddy(i.worldPosition));
            float visible = 1.0;
            if (dot(i.sunLight, i.sunLight) > 0.0) {
                const float3 toCamera = asfloat(fc.Load4(FC_CAMERA)).xyz - i.worldPosition;
                const float3 gn = dot(geometric, geometric) > 1e-20 ? normalize(geometric) : normalize(i.normal);
                const float3 faced = dot(gn, i.normal) >= 0.0 ? gn : -gn;
                visible = rtSunVisibility(rtBase, i.worldPosition, faced, normalize(lit.lightDirection[0].xyz), length(toCamera), RT_OBJECT_SUN_BIAS, RT_OBJECT_SUN_BIAS_PER_DISTANCE);
            }
            StructuredBuffer<float> factors = KAMATA_HEAP(StructFloat, rtBase + RT_SLOT_FACTORS);
            const float classFactor = factors[gMaterial];
            rtLight = float4(i.carLight + i.sunLight * visible, gMode == MODE_CAR ? 1.0 : 0.0);   // (the light before the class factor: the dynamic light's pass scales the colour by (L + D) / L, so the factor cancels)
            base.rgb *= (i.carLight + i.sunLight * visible) * (classFactor > 0.0 ? classFactor : 1.0);
        }
#else
        base.rgb *= i.carLight;
#endif
    }

    // MODE_SWEEP (the turntable sweep) takes the world path below: its material is decal with the texel's alpha and unlit, so the colour is the picture's black and the alpha its alpha, which the pipeline's
    // source-over lays over the picture. Its material is not fogged (the run's vertices carry fog 255: none), its reactive mask is 0 (MODE_WORLD only), and its motion vector is the surface's under it: the frame gives the
    // sweep's draws the car's own last-frame matrices (`addTurntableSweepDraws`).
    float3 rgb;
    float alpha;
    bool rtHit = false;   // (the reflection variant: this pixel's mirror ray hit something; the reactive mask)
    if (PS_IS_ENV) {
        // The environment pass: the reflection map read by the car's matrix applied to the normal, modulating the lit colour (or replacing it). Its alpha is one.
        // The reflected direction is the normal as a row times the matrix, per vertex (the original's VU0 program does it so: verified per vertex against the capture's S/Q and T/Q, docs/formats/ENV_MAP.md 6), and
        // interpolated as it is.
        const float3 direction = i.carReflection;
        // Types 6 and 7: the game sets a vertex's map coordinate to (e + 1) / 2 when it faces the map and to e x 20480 (far outside the map) when it does not, and the chip interpolates it, so every pixel of a
        // triangle with a vertex facing away reads outside the map: its corner (black on this course) over the whole triangle. The pixel is still drawn, so it writes its alpha and mark like any other
        // (docs/formats/ENV_MAP.md, docs/behaviour/car-draw-passes.md 2.3; D148).
        const float2 mapPoint = i.carFarSide > 0.0 ? float2(-1.0, -1.0) : direction.xy;   // the flag is set only on a front-only material's far-side vertices
#ifdef KAMATA_RT_REFLECT
        const float3 reflection = rtReflection(i.worldPosition, i.normal, lit, environmentMap(lit, mapPoint), i.carFarSide > 0.0, rtHit);   // (RT3: a mirror ray first)
#else
        const float3 reflection = environmentMap(lit, mapPoint);
#endif
#ifdef KAMATA_RT_OBJECTS
        // RT lighting (owner, 2026-12-01: "cars a bit too reflective, mirror like", "car sheen is a bit too high, some look almost white"): the reflection is weighted by the lit constants' `ambient.w` (`kRtCarReflectionScale`),
        // rising to `RT_CAR_FRESNEL_CEILING` at grazing angles (Fresnel, power 5; both rise to 1 in a tunnel), and a car's reflection goes through a soft shoulder (docs/status/rt/car-sheen.md).
        const float3 toEyeEnv = asfloat(fc.Load4(FC_CAMERA)).xyz - i.worldPosition;
        const float facingEnv = saturate(abs(dot(normalize(i.normal), normalize(toEyeEnv))));
        StructuredBuffer<RtProbeGpu> probesEnv = KAMATA_HEAP(RtProbeGpu, (lit.rtSet - 1u) + RT_SLOT_PROBES);
        const float tunnelness = probesEnv[gTransform].cube[0].w;   // (the probe's own: 1 inside a tunnel, 0 in the open)
        const float headOn = lerp(lit.ambient.w, 1.0, tunnelness);
        const bool carOwner = rtCarOwner(lit.rtOwner);   // (a scenery object's environment pass keeps the weight the CPU gave it and the full Fresnel rise)
        const float grazing = lerp(carOwner ? RT_CAR_FRESNEL_CEILING : 1.0, 1.0, tunnelness);   // (>= headOn: the values assert it)
        const float weightEnv = lerp(headOn, grazing, pow(1.0 - facingEnv, 5.0));
        if (lit.decal != 0) rgb = saturate(reflection * weightEnv);
        else if (carOwner) rgb = rtShoulder(reflection * weightEnv * base.rgb, RT_CAR_REFLECTION_KNEE, RT_CAR_REFLECTION_CEILING);
        else rgb = saturate(reflection * weightEnv * base.rgb);
#else
        rgb = lit.decal != 0 ? saturate(reflection) : saturate(reflection * base.rgb);
#endif
        alpha = 1.0;
    } else {
        // The texture function and the alpha the pixel carries (As): decal takes the texel's colour, modulate multiplies it by the vertex's (the chip's modulate: 0x80 is one and the result is held at one);
        // the texel's alpha counts where the texture has one. The same for a car's part, the course and the sky.
        if (textured) {
            const float4 texel = sampleTexture(m, i.uv);
            const bool decal = (m.passShade & PASS_DECAL) != 0;
            const bool hasTextureAlpha = (m.passShade & PASS_TEXTURE_ALPHA) != 0;
#ifdef KAMATA_RT_LIGHTING
            // RT lighting (L2a): the albedo is the texel times the draw's tint (the class factor, `gTint`), the light the vertex shader chose from the baked stream; the alpha test, the fog and the decal rule are the game's (below).
            rgb = decal ? texel.rgb : saturate(texel.rgb * gTint.rgb * i.carLight);
            if (!decal) rtLight = float4(i.carLight, 1.0);
#else
            rgb = decal ? texel.rgb : saturate(texel.rgb * base.rgb);
#ifdef KAMATA_RT_OBJECTS
            // RT lighting (owner, 2026-12-01, "car sheen is a bit too high"): a car's lit paint is held under a ceiling by a soft shoulder instead of the hard clip (props and scenery keep the clip).
            if (!decal && gMode == MODE_CAR && rtCarOwner(lit.rtOwner) && (m.flags & MAT_LIT) != 0) rgb = rtShoulder(texel.rgb * base.rgb, RT_CAR_PAINT_KNEE, RT_CAR_PAINT_CEILING);
#endif
#endif
            alpha = hasTextureAlpha ? (decal ? texel.a : saturate(texel.a * base.a)) : saturate(base.a);
        } else {
            rgb = saturate(base.rgb);
            alpha = saturate(base.a);
        }
    }

    // The alpha test and what a failing pixel still writes: the pipelines of the two variants say which writes; the shader takes the pixels that pass or the ones that fail.
    const bool passes = alphaTestPasses(m.passTest, alpha);
    const uint side = gVariant & 3u;
#ifndef KAMATA_NO_DISCARD   // (the variant of a draw that takes every pixel, `PASS_VARIANT_ALL`: with `KAMATA_NO_OVERLAY` too, no discard in the shader at all, so a tile-based GPU may use its hidden-surface removal for the draw)
    if (side == PASS_VARIANT_PASSING && !passes) discard;
    if (side == PASS_VARIANT_FAILING && passes) discard;
#endif
    // The stencil mark mirrors the top bit of the alpha written (0x80 is one): where that depends on the pixel the draw is made once for each side of one, the pipeline's reference being constant.
    const bool high = alpha >= 127.5 / 128.0;
#ifndef KAMATA_NO_DISCARD
    if ((gVariant & PASS_VARIANT_BAND_HIGH) != 0 && !high) discard;
    if ((gVariant & PASS_VARIANT_BAND_LOW) != 0 && high) discard;
#endif
    if ((m.passShade & PASS_FACTOR_FIXED) != 0) rgb *= float((m.passShade >> PASS_FIXED_SHIFT) & 0xFFu) / 128.0;   // the blend's fixed factor: the pipeline then adds (Cs x factor + Cd)

    if (PS_IS_SHADOW) {
        // The game's shadow darkens with flat black of alpha 0x40 under the blend (Cs - Cd) As/128 + Cd (docs/behaviour/car-draw-passes.md 4): the draw's tint alpha is that strength, and the
        // pipeline's blend is source over on the colour.
        rgb = float3(0, 0, 0);
        alpha = gTint.a;
    }

    const float4 fog = asfloat(fc.Load4(FC_FOG));
    if (fog.z > 0.5 && (m.flags & MAT_FOGGED) != 0) {
        const float amount = saturate((fog.y - i.pos.w) / max(fog.y - fog.x, 1e-3));
        rgb = lerp(asfloat(fc.Load3(FC_FOG_COLOUR)), rgb, amount);
    }

    PSOut o;
#if defined(KAMATA_RT_LIGHTING) || defined(KAMATA_RT_OBJECTS)
    o.light = rtLight;
#endif
    o.colour = float4(rgb, alpha);
    // The motion vector in texture units (x right, y down), from the surface now to where it was in the last frame (the temporal upscalers' convention).
    const float2 now = i.clipNow.xy / i.clipNow.w;
    const float2 before = i.clipBefore.xy / i.clipBefore.w;
    o.motion = (before - now) * float2(0.5, -0.5);
    // The reactive mask (the temporal resolve reads it): where the world blends translucent texels over the picture.
    if (rtHit) o.reactive = RT_REFLECTION_REACTIVE;   // a hit moves against the picture as fast as the paint it is in: the temporal resolve must not smear it, but 1 would drop all history
    else o.reactive = ((gMode == MODE_WORLD || gMode == MODE_CHARACTER || gMode == MODE_MENU_FLOOR) &&(m.flags & MAT_BLENDED) != 0 && alpha < ALPHA_ONE) ? 1.0 : 0.0;
#ifdef KAMATA_STENCIL_REF
    o.stencil = high ? MARK_STENCIL_BIT : 0;   // the band pair's two references, by the pixel (the draws that name this shader take neither band)
#endif
    return o;
}
