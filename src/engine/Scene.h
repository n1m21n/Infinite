#pragma once
// The engine's scene description (docs/plans/realtime-engine). Plain data, no GPU types, so the app builds it from
// nodes, a test builds it by hand, and any backend renders it. R1 carries what Render 3D's raster path draws with
// default materials: meshes, instances with a base-colour/metal/rough material, up to 8 lights, a gradient sky.

#include <cstdint>
#include <string>
#include <vector>

namespace engine
{
   struct MeshData
   {
      std::vector<float> posNormal; // x y z nx ny nz per vertex
      std::vector<uint32_t> indices;
      std::vector<float> uv;        // u v per vertex (GL convention, v = 0 is the image's first row); empty = none
      // Row 4.3: the rays' mesh when it differs from the drawn one (a bump map tessellated and displaced into real
      // relief). Empty = the rays see the drawn mesh. Same layout as above; the BLAS and every ray-hit read use it.
      std::vector<float> tracePosNormal;
      std::vector<uint32_t> traceIndices;
      std::vector<float> traceUv;
      // Rows 4.4 / 3.3: curvature, cavity, attr per vertex (MeshWear::Stream), present only when a material program
      // reads one of them; empty = none (all read 0). traceWear: the same over the trace mesh, when there is one.
      std::vector<float> wear, traceWear;
      // Linear r g b per vertex, multiplied into the material's colour; empty = none. traceTint: over the trace mesh.
      // Drawn only by instances with `tint` set. The ray tracers draw it; the Vulkan raster does not yet.
      std::vector<float> tint, traceTint;
   };

   struct Instance
   {
      int mesh = 0;
      float model[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };       // column-major, GL conventions
      float normalMatrix[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 }; // inverse transpose of model
      // Row 6.1: settle's motion blur. moving: model at shutter open (shut0) and close (shut1), from the frame before.
      bool moving = false;
      float shut0[16] = {}, shut1[16] = {};
      float baseSrgb[3] = { 0.8f, 0.8f, 0.8f };
      float metallic = 0.0f;
      float roughness = 0.5f;
      float transmission = 0.0f; // glass: live = two refractions through the hit object, then the scene beyond
      float ior = 1.5f;
      float emission[3] = { 0.0f, 0.0f, 0.0f }; // linear light leaving the surface (colour * strength)
      // Material maps, as Render 3D's GL path reads them: indices into Frame::textures, -1 = none. Albedo is sRGB and
      // multiplies the base colour; roughness and metallic multiply by the red channel; normal is a tangent-space map
      // (or a grey height map with normalBump) through the screen-space cotangent frame. Sheen is the Charlie lobe.
      int mapAlbedo = -1, mapRoughness = -1, mapMetallic = -1, mapNormal = -1;
      int wrap = 0;              // 0 clamp, 1 repeat, 2 mirror (Material's wrapMode)
      float normalStrength = 1.0f;
      int normalBump = 0;
      float sheen = 0.0f, sheenColor[3] = { 1.0f, 1.0f, 1.0f }, sheenRoughness = 0.5f, sheenDir = 0.0f; // sheenColor as GL uses it (raw)
      // The rest of the Material's maps (red channel multiplies the value; emission is sRGB and multiplies the colour),
      // as GL reads them. Detail: the normal map read again at uv * detailScale (0 = off), blended over the first.
      int mapAo = -1, mapEmission = -1, mapSheen = -1, mapOpacity = -1, mapClearcoat = -1, mapTransmission = -1, mapSpecular = -1;
      float clearcoat = 0.0f, clearcoatRoughness = 0.03f;
      float specular = 0.5f;               // dielectric F0 = ((ior - 1) / (ior + 1))^2 * 2 * specular, as GL
      float transmissionRoughness = 0.0f;  // > 0: frosted glass microfacet roughness independent of surface roughness
      float dispersion = 0.0f;             // > 0: prismatic chromatic dispersion on glass refraction
      float anisotropy = 0.0f, anisotropyRotation = 0.0f;
      float coatIor = 1.5f;
      float coatTint[3] = { 1.0f, 1.0f, 1.0f };
      float specTint[3] = { 1.0f, 1.0f, 1.0f };
      float diffuseRoughness = 0.0f;
      uint32_t matFlags = 0;               // bit 0: holdout, bit 1: shadowCatcher
      float opacity = 1.0f, alphaCutoff = 0.0f; // cutoff > 0: cut below it; else opacity is a stochastic coverage
      float detailScale = 0.0f, detailStrength = 1.0f;
      // Mapping (the Mapping node): the coordinate space (0 uv, 1 generated, 2 object), its transform, triplanar blend
      // and the mesh's own box for generated; breakup > 0 hides tiling (two offset reads blended by a noise).
      int mapSpace = 0;
      float mapScale[3] = { 1.0f, 1.0f, 1.0f }, mapRotate[3] = { 0.0f, 0.0f, 0.0f }, mapTranslate[3] = { 0.0f, 0.0f, 0.0f };
      float triplanar = 0.0f, breakup = 0.0f;
      float objLo[3] = { 0.0f, 0.0f, 0.0f }, objHi[3] = { 1.0f, 1.0f, 1.0f };
      // Hair (Render3DHair.h): hairRadial > 0 shades the Chiang fibre BSDF along the vertex normal (the strand axis),
      // with absorption hairSigma, cuticle tilt hairShift (radians), from triangle hairFrom on (a Fur mesh's strands; the
      // skin below keeps the Principled material).
      float hairSigma[3] = { 0.0f, 0.0f, 0.0f };
      float hairRadial = 0.0f, hairShift = 0.0f;
      int hairFrom = 0;
      int strandFrom = -1; // row 5.2: a two-sided ribbon mesh's first strand triangle (Fur), -1 none
      // Subsurface (weight, per-channel mean free path in scene units) and thin translucency (share of diffuse
      // passed to the back side).
      float subsurface = 0.0f, sssRadius[3] = { 0.0f, 0.0f, 0.0f };
      float translucency = 0.0f;
      float iridescence = 0.0f, iridescenceIor = 1.3f, iridescenceThickness = 400.0f; // thin film (Render3DThinFilm.h)
      // Micro-surface (Render3DMicro.h): 0 none, 1 moulded plastic, 2 brushed metal, 3 foam, 4 rubber, 5 skin; its feature
      // size in mm. bevel: the radius sharp edges are rounded to when traced, scene units, 0 = as modelled.
      int microKind = 0;
      float microSize = 0.5f, microStrength = 0.5f, bevel = 0.0f;
      bool castShadow = true; // false: drawn and seen by bounces, but shadow rays and the shadow map pass it by
      int rayHide = 0; // path tracer: bit 1 hidden from diffuse bounces, 2 glossy, 3 transmission, 4 the camera
      // Field material program (core/field/MaterialRegistry.h): the id the shader switches on, 0 = none. It runs after
      // the maps are read and replaces the outputs it writes. seeThrough: it writes opacity or mask.
      int fieldProgram = 0;
      bool fieldSeeThrough = false;
      int fieldImage[4] = { -1, -1, -1, -1 }; // row 2.4: what img(slot, uv) reads, indices into Frame::textures
      float fieldParams[16] = {};               // row 3.4: the program's live knobs (FldMat.prm0..3)
      // Row 7.2: copies of one scatter (Instance on Points) share copyGroup (>= 0) and sit consecutively; every field
      // but model, normalMatrix and objRand is the same across them. objRand: Shade Geometry's per-object random, 0..1.
      int copyGroup = -1;
      // One of several copies whose mesh follows the camera: the backend draws the group's equal ones together, and
      // keeps it out of the merged ray structures, which are too slow to rebuild whenever one changes.
      bool farCopy = false;
      float objRand = 0.0f;
      bool tint = false; // the mesh's own colours (MeshData::tint) multiply the base colour
      // Row 4.2 light linking: bit i set = frame light i (0..31) does not light this object (Scene 3D's per-item list).
      uint32_t unlitMask = 0;
      // Row 4.2 shadow linking: bit i set = this object does not block frame light i (0..31).
      uint32_t noShadowMask = 0;
   };

   // RGBA8 pixels of a material map (row 0 = GL's first row). key changes when the pixels do; the backend keeps the
   // GPU copy between frames by key.
   struct TextureData
   {
      const uint8_t* rgba = nullptr;
      int w = 0, h = 0;
      int channels = 4; // 4 = RGBA8Unorm (colour/normal/emission), 1 = R8Unorm (scalar PBR map, 4x less GPU RAM)
      unsigned long long key = 0;
   };
   constexpr int kMaxTextures = 64;

   // Many copies of one mesh drawn with one instanced call (R5). Raster only: batches are not in the ray-traced
   // structure (no RT shadows/reflections/GI on them) and cast no shadow-map shadow. Uniform scale per copy.
   struct InstanceBatch
   {
      int mesh = 0;
      std::vector<float> models; // 16 floats per copy, column-major
      float baseSrgb[3] = { 0.8f, 0.8f, 0.8f };
      float metallic = 0.0f;
      float roughness = 0.5f;
      size_t Count() const { return models.size() / 16; }
   };

   enum class LightType { Directional = 0, Point = 1, Sun = 2, Ambient = 3, Spot = 4, Area = 5 };

   struct Light
   {
      LightType type = LightType::Directional;
      float vec[3] = { 0, 1, 0 };   // direction toward the light, or its position (point, spot)
      float aim[3] = { 0, -1, 0 };  // spot axis
      float colorSrgb[3] = { 1, 1, 1 };
      float intensity = 1.0f;
      float spotAngleDeg = 45.0f, spotPenumbra = 0.2f;
      float areaW = 1.0f, areaH = 1.0f; // area: a rectangle facing aim; traced as one, lit live from its centre
      int areaShape = 0; float areaSpread = 180.0f; // area: 0 rectangle / 1 disc; emission spread in degrees
      float diffuse = 1.0f, specular = 1.0f;
      float falloff = 1.0f; // k of 1 / (1 + d^2 k); negative = inverse square
      float cutoff = 0.0f;  // 0 = none
      bool castShadow = true; // false: this light is never blocked
      float sunAngleDeg = 0.0f; // directional / sun: degrees across its disc (0 = a point); softens its highlight and settled shadow
      int iesRow = -1;          // point / spot: its IES table in Frame::ies (row of kIesRow floats, Ies.h); -1 = none
   };

   // One shadow-casting light (the first), a depth map fitted to the scene bounds. Spot and directional/sun only.
   struct Shadow
   {
      bool enabled = false;
      int size = 2048;
      float bias = 0.0025f;     // distance in the scene, as Render 3D's shadowBias
      float strength = 0.8f;
      float softness = 1.0f;    // PCF kernel in texels (<= 2 supported)
      float clipNear = 0.05f;
   };

   struct Frame
   {
      std::vector<Instance> instances;
      std::vector<TextureData> textures; // up to kMaxTextures; maps past that fall back to the plain material
      std::vector<InstanceBatch> batches;
      std::vector<Light> lights; // up to kMaxLights
      std::vector<float> ies;    // the lights' IES tables, kIesRow floats each (Ies.h), indexed by Light::iesRow
      float viewProj[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 }; // GL clip space, z in -1..1
      float eye[3] = { 0, 0, 5 };
      float exposure = 1.0f;
      float rim = 0.35f;
      int tonemap = 1; // 0 none, 1 ACES, 2 Reinhard, 3 AgX, 4 Neutral, 5 Brand true
      float ambientSrgb[3] = { 0.28f, 0.32f, 0.42f };
      float envSkySrgb[3] = { 0.35f, 0.5f, 0.75f }, envHorizonSrgb[3] = { 0.7f, 0.75f, 0.8f },
            envGroundSrgb[3] = { 0.2f, 0.2f, 0.22f };
      float envIntensity = 1.0f;
      float clearSrgb[3] = { 0.04f, 0.04f, 0.06f };
      // Equirectangular HDRI (Render 3D's Environment input): linear RGB floats, row 0 = the top. Replaces the gradient
      // sky everywhere the env is read; envRev changes when the pixels do. envBaseLod: the GL mip the pixels came from,
      // so roughness picks the same mip as Render 3D (lod = rough * envMaxLod, in GL's levels).
      const float* envPixels = nullptr;
      int envW = 0, envH = 0;
      unsigned long long envRev = 0;
      float envRotationRad = 0.0f, envMaxLod = 0.0f, envBaseLod = 0.0f;
      bool envBackground = false; // draw the HDRI behind the scene instead of clearSrgb
      Shadow shadow;
      bool rtShadows = false; // ray-traced hard shadows for every light (point and spot too); replaces the shadow map
      bool gi = false;            // one-bounce diffuse GI: cosine-sampled rays, 3x3 + temporal accumulation (needs the TLAS)
      int giRays = 1;
      int giDenoise = 4;          // a-trous passes over the GI (steps 1, 2, 4, 8); 0 = the 3x3 gather alone
      float giStrength = 1.0f;
      float giBlend = 0.15f;      // temporal blend toward the new frame when the camera is still
      bool giFollow = false;      // the light history follows moving things and lets go where the light changed
      unsigned frameIndex = 0;
      bool keepDepth = false;       // row 8.4: keep the depth target after Render (the upscaler reads it)
      bool deferWait = false;       // C6: commit without waiting (Render and the Upscale after it); the renderer's next call,
      bool settleMid = false; // path trace: more samples follow at once, so this call neither cleans nor shows them
                                    // or Finish, waits. The caller shows the picture a frame later, so encode and GPU overlap.
      bool reuseShadowMask = false; // same camera, scene and lights as the last Render: keep its half-res RT shadow mask
      bool rtReflections = false; // one ray along the reflection vector for glossy surfaces (hit = flat shade, miss = env)
      float rayBias = 0.003f; // origin offset along the normal, scene units
      // Depth of field (settle's path tracer): a thin lens of this radius focused at focusDist along camFwd; bokeh =
      // blades (below 3 round), their turn in radians, tall/wide ratio, as Render 3D's lens. 0 radius = pinhole.
      float lensRadius = 0.0f, focusDist = 4.0f;
      // Row 5.3: one homogeneous medium in the box fogMin..fogMax (settle only): extinction per unit, scattered share, HG g.
      float fogDensity = 0.0f, fogAnisotropy = 0.0f, fogFalloff = 0.0f; // row 4.1: falloff 0 even box .. 1 soft puff
      float fogColor[3] = { 0.9f, 0.9f, 0.9f }, fogMin[3] = { -1000, -1000, -1000 }, fogMax[3] = { 1000, 1000, 1000 };
      float fogPatch = 0.0f, fogPatchSize = 4.0f; // 0 even haze .. 1 drifting patches of this size (settle)
      float fogAbsorb[3] = { 0, 0, 0 }; // absorption per unit and channel in the same box (water: red first), on top of fogDensity
      bool caustics = true; // settle: light focused through glass and water, by photons
      float dofAperture = 0.0f; // live: Render 3D's depth blur, a circle of dofAperture x 24 px across 1080 rows at |d - focus| / d
      float bokeh[3] = { 0.0f, 0.0f, 1.0f };
      // Row 6.2, settle only: cat-eye 0..1 (aperture clipped toward the edges), radial distortion k (r^2, + pincushion, - barrel; on the
      // image, + pushes out), lateral chromatic aberration (red and blue scaled by -/+ this).
      float lensCatEye = 0.0f, lensDistortion = 0.0f, lensCA = 0.0f;
      // Row 6.3 bloom on the finished picture (live and settle), as Render 3D's: amount 0..1 (0 off), radiance
      // threshold, radius 0..1.
      float bloom = 0.0f, bloomThreshold = 1.0f, bloomRadius = 0.5f;
      float camRight[3] = { 1, 0, 0 }, camUp[3] = { 0, 1, 0 }, camFwd[3] = { 0, 0, -1 };
      // The MSL library for the instances' Field material programs (MaterialRegistry BuildMaterialLibrary), empty when
      // none; the backend rebuilds its pipelines when fieldMslKey changes. fieldTime is the programs' t.
      std::string fieldMsl;
      unsigned long long fieldMslKey = 0;
      // The same library in GLSL (Vulkan backend builds only).
      std::string fieldGlsl;
      unsigned long long fieldGlslKey = 0;
      float fieldTime = 0.0f;
      // Optional native out-of-core tile/region rendering (0 = full frame)
      int tileX = 0, tileY = 0, fullW = 0, fullH = 0;
   };

   constexpr int kMaxLights = 64;

   // Row 7.2: Shade Geometry's random for copy k of a scatter, 0..1 (a single object reads 0). The same PCG hash
   // runs in GL raster's vertex shader on gl_InstanceID (Geometry3DNodes.cpp), so the engines agree.
   inline float CopyRandom(uint32_t k)
   {
      uint32_t h = k * 747796405u + 2891336453u;
      h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
      h = (h >> 22u) ^ h;
      return (float)(h >> 8) * (1.0f / 16777216.0f);
   }
}
