#pragma once

#include <memory>

#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "INode.h"
#include "ImageCable.h"
#include "GLUtil.h"
#include "Mesh.h"
#include "GpuPoints.h"

// Surface properties handed to the renderer. A struct rather than a row of
// out-params: this already carried five, and every material feature after this
// one (emission here, AO and clearcoat later) would otherwise change the
// signature of a virtual with three implementers.
struct Material
{
   float color[3] = { 0.85f, 0.86f, 0.9f };
   float metallic = 0.1f;
   float roughness = 0.45f;
   float opacity = 1.0f;
   bool opacityMapped = false; // an opacity map is patched: draws in the see-through pass
   // Explicit padding so every byte of a Material is defined: ComputeContentRevision() and the
   // memcmp()s below read the raw bytes, and compiler padding in a copy is indeterminate.
   unsigned char padA[3] = { 0, 0, 0 };
   int shading = 0; // lit / normals / uv / flat

   // Light the surface emits on its own. Added after shading and before
   // tonemapping, so a strength above 1 rolls off into a highlight rather than
   // simply clipping.
   float emissionColor[3] = { 1.0f, 1.0f, 1.0f };
   float emission = 0.0f;
   // Fresnel/dielectric response, independent of metallic/roughness - 1.5
   // matches glass and Blender's Principled BSDF default.
   float ior = 1.5f;
   // See-through / refractive path. Distinct from `opacity`, which stays a
   // cutout/dither alpha - transmission is the actual glass-like blend.
   // Screen-space approximated (see Render3D's transmission pass), not
   // raytraced: it will not look correct through thick or overlapping
   // transmissive geometry.
   float transmission = 0.0f;
   float transmissionRoughness = 0.0f;
   // Dielectric specular reflectance at normal incidence, independent of
   // metallic - Blender's "Specular" / "Specular IOR Level" slider.
   float specular = 0.5f;
   // Second, untinted Fresnel-weighted specular lobe layered on top - car
   // paint / lacquer.
   float clearcoat = 0.0f;
   float clearcoatRoughness = 0.03f;
   // Subsurface scattering: subsurfaceColor is the per-channel scatter radius (Blender's Subsurface Radius),
   // subsurfaceRadius scales it (1 = 0.2 m). Settle walks the volume; live and raster soften the terminator by it.
   float subsurface = 0.0f;
   float subsurfaceColor[3] = { 1.0f, 0.2f, 0.1f };
   float subsurfaceRadius = 0.5f;
   // Thin translucency: the share of diffuse light that passes through to the far side (sails, leaves, paper).
   float translucency = 0.0f;

   // Sheen / cloth / velvet microfacet backscattering lobe (Charlie distribution)
   float sheen = 0.0f;
   float sheenColor[3] = { 1.0f, 1.0f, 1.0f };
   float sheenRoughness = 0.5f;
   // Row 5.1: the nap's lean along the uv tangent, -1..1 (0 = isotropic): brushed one way catches the light, the other way
   // goes dark, as velvet and suede do.
   float sheenDirection = 0.0f;

   // Optical thin-film interference / iridescence (soap bubble / oil slick / pearl)
   float iridescence = 0.0f;
   float iridescenceIor = 1.33f;
   float iridescenceThickness = 400.0f; // nanometres

   // Anisotropic specular reflection (brushed metals, grooves, vinyl)
   float anisotropy = 0.0f; // -1.0 to 1.0
   float anisotropyRotation = 0.0f; // 0.0 to 1.0

   // Prismatic chromatic dispersion for transmission
   float dispersion = 0.0f;

   // Industry-standard Principled BSDF v4 additions (Metal path tracer + raster)
   float coatIor = 1.5f;
   float coatTint[3] = { 1.0f, 1.0f, 1.0f };
   float specularTint[3] = { 1.0f, 1.0f, 1.0f };
   float diffuseRoughness = 0.0f; // Oren-Nayar roughness for matte clay, plaster, sand
   bool holdout = false;          // Masks pixel as transparent alpha while occluding GI
   bool shadowCatcher = false;    // Outputs shadow matte on primary hit; bounces GI
   unsigned char padC[2] = { 0, 0 };

   // Alpha test / cutout threshold (0 = smooth alpha blend, >0 = mask cutoff)
   float alphaCutoff = 0.0f;

   // Normal slot: strength scales the tilt; bump=1 reads the slot as a
   // height map (grayscale) and derives the normal from its slope. Carried
   // here, not read off the MaterialNode, so a passthrough node between
   // Material and Render 3D can't drop them.
   float normalStrength = 1.0f;
   int normalBump = 0;

   // Multiply the albedo texture's own alpha into opacity (sparkle / cutout
   // sprites). Off by default so existing patches render unchanged; on, the
   // slot joins Render 3D's sorted translucent pass.
   bool textureAlpha = false;
   unsigned char padB[3] = { 0, 0, 0 };

   // Detail normal: the normal slot read a second time at uv * detailScale (0 = off), its tilt scaled by
   // detailStrength and blended on top - weave or pores over the large folds, from one map.
   float detailScale = 0.0f;
   float detailStrength = 1.0f;

   // Hair model (Render3DHair.h, Chiang): 0 off, 1 Melanin, 2 Colour (the base colour is the hair's). Roughness is
   // the longitudinal roughness and ior the fibre's; the strand axis comes from Fur's Tangent normals.
   int hair = 0;
   float melanin = 0.8f, melaninRedness = 1.0f;
   float hairTint[3] = { 1.0f, 1.0f, 1.0f };
   float radialRoughness = 0.3f;
   float hairShift = 2.0f; // cuticle tilt, degrees

   // Field material program (core/field/MaterialRegistry.h) from Material's `field` input: runs after the maps and
   // replaces the outputs it writes. 0 = none.
   int fieldProgram = 0;
   // Row 2.4: the pictures that program reads with img(slot, uv) (GL textures, 0 none) and their revisions.
   unsigned int fieldImage[4] = { 0, 0, 0, 0 };
   unsigned int fieldImageRev[4] = { 0, 0, 0, 0 };
   // Row 3.4: that program's live knob values (FldMat.prm0..3); a change here is data, the program stays.
   float fieldParams[16] = {};

   // Solid micro-surface (Render3DMicro.h): 0 none, 1 moulded plastic, 2 brushed metal, 3 foam, 4 rubber, 5 skin.
   // Sizes in millimetres. edgeRadius rounds sharp edges when traced, without touching the mesh.
   int microSurface = 0;
   float microSize = 0.5f, microStrength = 0.5f;
   float edgeRadius = 0.0f;
};

// A node that supplies geometry to a Render node. Geometry travels down its own
// kind of cable - it is neither an image nor a control value - so Render's
// inputs hold IGeometrySource pointers rather than ImageCables, the same
// pattern Math uses for modulators.
// Which channel a texture drives. Albedo was the only one for a long time; the
// rest let the existing 2D generators - Noise, Ramp, Formula - author a whole
// material rather than only its colour.
enum MaterialMap
{
   kMapAlbedo = 0,
   kMapRoughness,
   kMapMetallic,
   kMapNormal,
   kMapAmbientOcclusion,
   kMapEmission,
   kMapClearcoat,
   kMapSheen,
   kMapOpacity,
   kMapTransmission,
   kMapSpecular,
   kMapCount
};

// Which coordinates a Mapping node's offset/rotation/scale are applied to,
// mirroring Blender's Texture Coordinate node. UV is the mesh's own baked
// per-vertex UV (what every material map samples with today). Generated is
// the vertex position normalised into its mesh's own object-space bounding
// box, so a texture tiles consistently across an object no matter how it was
// unwrapped. Object is the raw, unnormalised local-space position.
enum MappingSpace
{
   kMapSpaceUv = 0,
   kMapSpaceGenerated,
   kMapSpaceObject
};

// Offset/rotation/scale applied to whichever coordinate space a Mapping node
// picked, before a material map samples it. Identity by default so a source
// with no Mapping patched in front of it renders exactly as it always did.
struct MappingTransform
{
   int space = kMapSpaceUv;
   float translate[3] = { 0.0f, 0.0f, 0.0f };
   float rotate[3] = { 0.0f, 0.0f, 0.0f }; // radians
   float scale[3] = { 1.0f, 1.0f, 1.0f };
   float triplanarBlend = 0.0f; // 0 = sharp pick, >0 = smooth blended triplanar
   float breakup = 0.0f; // 0..1: hides tile repetition by shifting the tile per area (repeats the map)
};

// D1 (geometry-domains audit, Phase 4): cook-time error channel. A consumer
// pin that requires one of GetMesh()/GetPointCloud()/GetCurve() but was fed a
// source that satisfies a *different* one sets this to a message like
// "expected a surface, got a point cloud" during its own rebuild (see
// DescribeGeometryMismatch below); empty means no problem. Deliberately not a
// hard connect-time refusal (per D1's decision) - the cable stays, the node
// just reports what it actually got. Separate from IGeometrySource because a
// few consumers (PathNode) read an IGeometrySource curve/mesh input without
// producing geometry of their own, and still need somewhere to report a
// mismatch; IGeometrySource inherits this rather than declaring its own copy.
class ICookWarningSource
{
public:
   virtual ~ICookWarningSource() {}
   virtual const std::string& CookWarning() const
   {
      static const std::string kEmpty;
      return kEmpty;
   }
};

// Byte-hashes a POD value and bumps `revision` via NextMeshRevision()
// whenever the hash changes from last call, caching the hash in `lastHash`.
// Used to derive MaterialRevision()/MappingRevision() from the *existing*
// GetMaterial()/GetMappingTransform() implementation of any node - including
// passthrough nodes, since GetMaterial() already resolves passthrough
// correctly, so hashing its result handles the "forward through every
// passthrough" requirement for free, no per-class forwarding code needed.
template <typename T>
inline unsigned long long ComputeContentRevision(const T& value, unsigned long long& revision, size_t& lastHash)
{
   size_t h = 1469598103934665603ull; // FNV-1a offset basis
   const unsigned char* bytes = reinterpret_cast<const unsigned char*>(&value);
   for (size_t i = 0; i < sizeof(T); i++)
   {
      h ^= bytes[i];
      h *= 1099511628211ull; // FNV-1a prime
   }
   if (revision == 0 || h != lastHash)
   {
      lastHash = h;
      revision = NextMeshRevision();
   }
   return revision;
}

// The one empty mesh a bypassed (or unconnected) geometry node hands out.
// A bypassed node doesn't cook, so every getter on a geometry *source* must
// answer empty while bypassed and every getter on a one-input *modifier* must
// answer its input's value - INFINITE_BYPASSSWEEPTEST checks both per type.
inline const Mesh& EmptyMesh()
{
   static const Mesh kEmpty;
   return kEmpty;
}

namespace Grain
{
struct Distance;
}

class IGeometrySource : public ICookWarningSource
{
public:
   virtual ~IGeometrySource() {}

   // Whether output pin `index` on this node actually carries GetMesh()'s
   // geometry. Defaults to "only the primary output (index 0)" so a
   // multi-output node (e.g. a Field node with scalar outputs alongside its
   // geo output) doesn't let a non-geometry pin silently act as if it were
   // the mesh output just because the node happens to implement this
   // interface at all. Mirrors IAudioSource::IsAudioOutputIndex (INode.h).
   virtual bool IsGeometryOutputIndex(int index) const { return index == 0; }

   // Mesh in object space, plus the model matrix that places it in the scene.
   virtual const Mesh& GetMesh() = 0;

   // Version stamp for whatever GetMesh() is currently returning, from
   // NextMeshRevision(). Render 3D keeps the mesh on the GPU between frames and
   // only re-uploads when this changes. Pure virtual on purpose: a source that
   // silently returned a constant would freeze its geometry at the first frame.
   virtual unsigned long long MeshRevision() = 0;

   // Lighter versions of GetMesh(), lightest last, for copies that stand far
   // off (Render 3D's `lighterFar`). They change only with MeshRevision().
   virtual const std::vector<Mesh>* FarMeshes() { return nullptr; }

   virtual Mat4 GetModelMatrix() const = 0;
   virtual Material GetMaterial() const = 0;
   // Monotonic stamp that changes iff GetMaterial() would now return a
   // different value than last time this was called. 0 means "never
   // computed yet" (mirrors NextMeshRevision()'s "zero reserved" convention,
   // src/core/Mesh.cpp:11). Base default 0 is correct for any class that
   // doesn't override GetMaterial() at all.
   virtual unsigned long long MaterialRevision() const { return 0; }
   // Optional texture applied to the surface (0 when none is patched in).
   virtual unsigned int GetSurfaceTexture() { return 0; }
   // Per-channel maps. Defaults to routing slot 0 to the albedo texture, so a
   // source that only ever had one texture keeps working untouched.
   virtual unsigned int GetMaterialTexture(int map)
   {
      return map == kMapAlbedo ? GetSurfaceTexture() : 0;
   }
   // Content version stamp for whatever GetSurfaceTexture()/GetMaterialTexture()
   // currently return - unlike the GL handle, this changes when a texture
   // producer recooks new pixels into the same persistent FBO texture. 0 by
   // default (matches GetSurfaceTexture()'s "no texture" default); a source
   // with a real texture input should forward its ImageCable::Revision(), and
   // a passthrough wrapper (Transform, Array, Twist, Mapping, ...) should
   // forward its upstream source's SurfaceTextureRevision().
   virtual unsigned long long SurfaceTextureRevision() const { return 0; }
   // How material maps are looked up on the surface. Identity/UV by default,
   // so nothing changes for a chain with no Mapping node in it.
   virtual MappingTransform GetMappingTransform() const { return MappingTransform(); }
   // Same idea as MaterialRevision(), for GetMappingTransform().
   virtual unsigned long long MappingRevision() const { return 0; }

   // The upstream source this node derives its mesh from, for nodes whose
   // GetMesh() is built by transforming a single upstream mesh (Transform,
   // Array, Subdivide, ...). Render3D walks this chain to find an
   // InstanceOnPoints further upstream, so e.g. instance on points ->
   // transform -> render still draws every instance instead of falling back
   // to a single un-instanced copy. Nullptr by default, meaning "this is
   // where the mesh actually comes from".
   virtual IGeometrySource* PassthroughSource() const { return nullptr; }

   // How the material's maps sample outside 0..1 UV: 0 clamp, 1 repeat, 2 mirror. The Material node sets it; anything
   // placed after it (Transform, Group 3D, 3D View) passes it on, so moving an object never changes its tiling.
   virtual int MaterialWrap() const
   {
      IGeometrySource* up = PassthroughSource();
      return up != nullptr ? up->MaterialWrap() : 0;
   }

   // A container (Group 3D) that hands Render 3D several sources through one
   // pin. Render 3D draws each child as if it were patched into its own slot,
   // so a scene is not capped at its four geometry pins. 0 by default: an
   // ordinary source is its own single draw.
   virtual int GroupChildCount() const { return 0; }
   virtual IGeometrySource* GroupChild(int /*index*/) const { return nullptr; }
   // True when the children are one model's named parts (Model 3D): Material and Transform then hand the parts on
   // instead of one baked mesh, and Material can dress a single part by name.
   virtual bool HasNamedParts() const { return false; }
   // The part's name; nullptr for anything that is not a part.
   virtual const char* PartName() const { return nullptr; }

   // Which of the render's lights reach this source, one bit per light. All of
   // them by default; only the 3D View's placed sources narrow it.
   virtual unsigned int LightMask() const { return ~0u; }
   // Which of the render's lights this source blocks (shadow linking), one bit per light; all by default.
   virtual unsigned int ShadowMask() const { return ~0u; }

   // The number this source writes into Render 3D's Object Index pass. 0 by
   // default, as in Blender; the 3D View's placed sources carry their own.
   virtual int PassIndex() const { return 0; }

   // The colour the Solid view's Object colour mode paints this source with; white by default.
   virtual void ObjectColor(float c[3]) const { c[0] = c[1] = c[2] = 1.0f; }

   // False: the source is drawn to the picture but leaves no shadow (Blender's Object > Visibility > Shadow).
   virtual bool CastsShadow() const { return true; }

   // Path tracer ray visibility bits: 2 hidden from diffuse bounces, 4 glossy, 8 transmission.
   virtual int RayHide() const { return 0; }

   // An extra rigid transform to compose onto each of an upstream instancer's
   // per-instance matrices, for a wrapper (Transform) that sits between an
   // InstanceOnPoints and whatever's drawing it - see GeometryOpNode's
   // override. Identity by default: only a source that actually redirects a
   // transform this way needs to return anything else.
   virtual Mat4 GetInstanceGroupMatrix() const { return Mat4::Identity(); }

   // Per-instance selection produced by a Select node downstream of an
   // InstanceOnPoints. Parallel to InstanceOnPointsNode::InstanceTransforms() -
   // index i here masks InstanceTransforms()[i] (or the override below, if
   // any). nullptr when nothing in the chain has selected instances.
   virtual const std::vector<unsigned char>* InstanceSelection() const { return nullptr; }
   virtual unsigned long long InstanceSelectionRevision() const { return 0; }

   // Instance transforms after this node's edit, replacing the instancer's
   // own list - e.g. Delete(selectionOnly) dropping masked entries, or
   // Transform(selectionOnly) moving only the masked ones. nullptr when this
   // node doesn't modify them, meaning "read InstanceTransforms() from the
   // instancer unchanged".
   virtual const std::vector<Mat4>* InstanceTransformOverride() const { return nullptr; }

   // Optional components alongside (or instead of) the mesh above. A source
   // with no point cloud / curve of its own returns nullptr, which callers
   // treat identically to "not connected to the right kind of thing" - the
   // same guard they already used for a plain null pointer before every
   // geometry-ish source shared one interface.
   virtual const std::vector<Particle>* GetPointCloud() { return nullptr; }
   virtual unsigned long long PointCloudRevision() { return 0; }
   // World-space half-extent that Particle::scale (a relative multiplier, see
   // Mesh.h) is relative to for this source's points. Render3D's sprite draw
   // multiplies p.scale by this to get an actual world size - a source whose
   // p.scale is already absolute (ParticleSystemNode, Distribute*, Mesh to
   // Points) returns 1.0f; a source that documents p.scale as a 0-1-ish
   // multiplier of its own cell size (Image to Points) returns that cell size.
   virtual float PointBaseSize() const { return 1.0f; }
   // The same points as GetPointCloud(), already on the GPU (core/GpuPoints.h).
   // nullptr by default, and that default is the safety rule: a node that
   // changes points in a way it cannot express as GpuPoints::pointMatrix must
   // not forward it, so Render 3D falls back to reading its GetPointCloud().
   // Render 3D and the mini viewport prefer this; nothing else reads it.
   virtual const GpuPoints* GetGpuPoints() { return nullptr; }
   virtual const Polyline* GetCurve() { return nullptr; }
   virtual unsigned long long CurveStamp() { return 0; }
};

// What a consumer pin actually needs from an upstream IGeometrySource,
// mirroring the four requirement categories in the phase 2 rule matrix
// (docs/reference/geometry-domains.md, "Satisfaction rule").
enum class GeometryRequirement
{
   kMeshSurface,   // real face topology (GetMesh().indices non-empty)
   kMeshVertices,  // positions only, faces optional (GetMesh() non-empty)
   kCloud,         // GetPointCloud()
   kCurve,         // GetCurve()
};

// Cook-time classification for D1: if `source` doesn't satisfy `requirement`,
// returns a message describing what it offered instead; empty string means
// the pin's requirement is satisfied and there is nothing to warn about.
// `source` may be null (unconnected pin) - callers that treat "unconnected"
// as its own state should check that separately, this always returns empty
// for it since an unconnected pin isn't a *mismatched* connection.
inline std::string DescribeGeometryMismatch(IGeometrySource* source, GeometryRequirement requirement)
{
   if (source == nullptr)
      return std::string();

   // Mesh::Empty() is true for vertices with no faces, so test the two arrays
   // directly: a vertices-only mesh is "vertices", not "nothing".
   const Mesh& mesh = source->GetMesh();
   const bool hasVerts = !mesh.vertices.empty();
   const bool hasSurface = hasVerts && !mesh.indices.empty();
   // GPU points first: asking a GPU producer for its CPU cloud reads it back.
   const GpuPoints* gpuCloud = source->GetGpuPoints();
   const std::vector<Particle>* cloud = gpuCloud != nullptr ? nullptr : source->GetPointCloud();
   const bool hasCloud = (gpuCloud != nullptr && gpuCloud->count > 0) || (cloud != nullptr && !cloud->empty());
   const bool hasCurve = source->GetCurve() != nullptr;

   switch (requirement)
   {
      case GeometryRequirement::kMeshSurface:
         if (hasSurface)
            return std::string();
         if (hasCloud)
            return "expected a surface, got a point cloud";
         if (hasCurve)
            return "expected a surface, got a curve";
         if (hasVerts)
            return "expected a surface, got vertices only (no faces)";
         return "expected a surface, got nothing";
      case GeometryRequirement::kMeshVertices:
         if (hasVerts)
            return std::string();
         if (hasCloud)
            return "expected mesh vertices, got a point cloud";
         if (hasCurve)
            return "expected mesh vertices, got a curve";
         return "expected mesh vertices, got nothing";
      case GeometryRequirement::kCloud:
         if (hasCloud)
            return std::string();
         if (hasSurface || hasVerts)
            return "expected a point cloud, got a mesh";
         if (hasCurve)
            return "expected a point cloud, got a curve";
         return "expected a point cloud, got nothing";
      case GeometryRequirement::kCurve:
         if (hasCurve)
            return std::string();
         if (hasSurface || hasVerts)
            return "expected a curve, got a mesh";
         if (hasCloud)
            return "expected a curve, got a point cloud";
         return "expected a curve, got nothing";
   }
   return std::string();
}

// --- Geometry -----------------------------------------------------------
class GeometryNode : public INode, public IGeometrySource
{
public:
   static INode* Create() { return new GeometryNode(); }
   // Each primitive is also registered under its own name, all sharing this
   // class. The dropdown still works and still switches shape without
   // rewiring - this just means "cube" is findable by typing "cube" rather
   // than by knowing it lives inside a node called Geometry.
   static INode* CreateFor(int shapeIndex)
   {
      auto* node = new GeometryNode();
      node->shape = shapeIndex;
      return node;
   }
   static const std::vector<std::string>& ShapeNames();
   static const std::vector<std::string>& ShadingNames();

   ~GeometryNode() override;

   // Geometry nodes have no image output; the preview shows a small solo render.
   unsigned int GetOutputTexture() override;
   int GetOutputWidth() const override { return mPreview.w; }
   int GetOutputHeight() const override { return mPreview.h; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override;
   Mat4 GetModelMatrix() const override;
   Material GetMaterial() const override;
   unsigned long long MaterialRevision() const override;
   unsigned int GetSurfaceTexture() override;
   unsigned long long SurfaceTextureRevision() const override { return mTextureInput.Revision(); }

   ImageCable& TextureInput() { return mTextureInput; }
   const char* InputLabel(int) const override { return "texture"; }
   size_t TriangleCount() const { return mMesh.indices.size() / 3; }

   int shape = 1;        // cube by default
   int detail = 24;      // segments / rings
   int sides = 16;
   float tubeRadius = 0.4f;
   int knotP = 2;
   int knotQ = 3;
   float bevel = 0.0f;
   int bevelSegments = 1;
   // Supershape exponents. knotP and knotQ double as its two m values, since
   // both are "how many lobes" parameters and reusing them keeps the panel from
   // growing a second set of near-identical sliders.
   float superN2 = 1.0f, superN3 = 1.0f;
   // Disc's hole. Kept separate from superN2 because that defaults to 1.0 (it
   // is a supershape exponent) and a node called Disc should spawn solid.
   float discInner = 0.0f;
   float superP2 = 1.0f, superP3 = 1.0f;

   float posX = 0.0f, posY = 0.0f, posZ = 0.0f;
   float rotX = 0.0f, rotY = 0.0f, rotZ = 0.0f;
   float scaleX = 1.0f, scaleY = 1.0f, scaleZ = 1.0f;
   float uniformScale = 1.0f;
   float spinY = 0.0f;   // extra rotation per beat, so shapes can turn on their own

   float color[3] = { 0.85f, 0.86f, 0.9f };
   float metallic = 0.1f;
   float roughness = 0.45f;
   float opacity = 1.0f;
   int shading = 0;      // lit / normals / uv / wireframe-ish flat
   float emissionColor[3] = { 1.0f, 0.85f, 0.6f };
   float emission = 0.0f;
   // Fresnel/dielectric response, independent of metallic/roughness - 1.5
   // matches glass and Blender's Principled BSDF default.
   float ior = 1.5f;
   // See-through / refractive path. Distinct from `opacity`, which stays a
   // cutout/dither alpha - transmission is the actual glass-like blend.
   // Screen-space approximated (see Render3D's transmission pass), not
   // raytraced: it will not look correct through thick or overlapping
   // transmissive geometry.
   float transmission = 0.0f;
   float transmissionRoughness = 0.0f;
   // Dielectric specular reflectance at normal incidence, independent of
   // metallic - Blender's "Specular" / "Specular IOR Level" slider.
   float specular = 0.5f;
   // Second, untinted Fresnel-weighted specular lobe layered on top - car
   // paint / lacquer.
   float clearcoat = 0.0f;
   float clearcoatRoughness = 0.03f;
   // Fake subsurface scattering via wrap lighting (N.L extended past the
   // terminator, tinted by subsurfaceColor) - not true multi-scatter.
   float subsurface = 0.0f;
   float subsurfaceColor[3] = { 1.0f, 0.2f, 0.1f };
   float subsurfaceRadius = 0.5f;
   float sheen = 0.0f;
   float sheenColor[3] = { 1.0f, 1.0f, 1.0f };
   float sheenRoughness = 0.5f;
   float sheenDirection = 0.0f;
   float iridescence = 0.0f;
   float iridescenceIor = 1.33f;
   float iridescenceThickness = 400.0f;
   float anisotropy = 0.0f;
   float anisotropyRotation = 0.0f;
   float dispersion = 0.0f;
   float alphaCutoff = 0.0f;

   // 0 on a patch saved before the primitives were made outward-wound: the shapes that used to
   // come out inside-out are flipped back so the saved look is unchanged. Not a control.
   int windingFix = 1;
   void BeforeLoadParams() override { windingFix = 0; }

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("windingFix", windingFix);
      v.Int("shape", shape); v.Int("detail", detail); v.Int("sides", sides);
      v.Float("tube", tubeRadius); v.Int("knotP", knotP); v.Int("knotQ", knotQ);
      v.Float("bevel", bevel); v.Int("bevelSegments", bevelSegments);
      v.Float("superN2", superN2); v.Float("superN3", superN3);
      v.Float("discInner", discInner);
      v.Float("superP2", superP2); v.Float("superP3", superP3);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ);
      v.Float("rotX", rotX); v.Float("rotY", rotY); v.Float("rotZ", rotZ);
      v.Float("scaleX", scaleX); v.Float("scaleY", scaleY); v.Float("scaleZ", scaleZ);
      v.Float("scale", uniformScale); v.Float("spin", spinY);
      v.Color("color", color); v.Float("metallic", metallic);
      v.Float("roughness", roughness); v.Float("opacity", opacity);
      v.Int("shading", shading);
      v.Color("emissionColor", emissionColor); v.Float("emission", emission);
      v.Float("ior", ior); v.Float("transmission", transmission);
      v.Float("transmissionRoughness", transmissionRoughness);
      v.Float("specular", specular);
      v.Float("clearcoat", clearcoat); v.Float("clearcoatRoughness", clearcoatRoughness);
      v.Float("subsurface", subsurface); v.Color("subsurfaceColor", subsurfaceColor);
      v.Float("subsurfaceRadius", subsurfaceRadius);
      v.Float("sheen", sheen); v.Color("sheenColor", sheenColor);
      v.Float("sheenRoughness", sheenRoughness); v.Float("sheenDirection", sheenDirection);
      v.Float("iridescence", iridescence); v.Float("iridescenceIor", iridescenceIor);
      v.Float("iridescenceThickness", iridescenceThickness);
      v.Float("anisotropy", anisotropy); v.Float("anisotropyRotation", anisotropyRotation);
      v.Float("dispersion", dispersion); v.Float("alphaCutoff", alphaCutoff);
   }

private:
   void RebuildIfNeeded();

   Mesh mMesh;
   int mBuiltShape = -1, mBuiltDetail = -1, mBuiltSides = -1, mBuiltP = -1, mBuiltQ = -1;
   float mBuiltTube = -1.0f;
   float mBuiltBevel = -1.0f;
   int mBuiltBevelSegments = -1;
   float mBuiltN2 = -999.0f, mBuiltN3 = -999.0f, mBuiltP2 = -999.0f, mBuiltP3 = -999.0f;
   float mBuiltDiscInner = -999.0f;
   unsigned long long mMeshRevision = 0;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;

   ImageCable mTextureInput;
   GLUtil::Fbo mPreview;
   int mLastCookFrame = -1;
};

// --- Render 3D ----------------------------------------------------------
// Rasterises up to four geometry inputs into a texture with a depth buffer,
// a camera and two lights. This is the bridge from 3D back into the 2D graph:
// its output is an ordinary image cable.
class Render3DNode : public INode
{
public:
   static const int kSlots = 4;
   // Most sources one Render 3D draws once Group 3D containers are expanded.
   static const int kMaxDraw = 1024;
   // Lights the shader can take. The pins stop at kLightSlots; a Rig may use all of these.
   static const int kMaxLights = 64;

   static INode* Create() { return new Render3DNode(); }
   static const std::vector<std::string>& ProjectionNames();
   static const std::vector<std::string>& FisheyeLensNames();
   static const std::vector<std::string>& RenderPassNames();
   // 0 = color, 1 = linear depth, 2 = raw Z depth, 3 = normals, 4 = position, 5 = mist,
   // 6 = object index, 7 = emission, 8 = shadow, 9 = AO, 10 = environment
   int renderPass = 0;
   // Mist pass: 0 from `mistStart` out to start + depth, shaped by the falloff
   // (quadratic / linear / inverse quadratic). `mistIntensity` is the least mist
   // anywhere; `mistHeight` > 0 thins it out to nothing at that height.
   static const std::vector<std::string>& MistFalloffNames();
   float mistStart = 5.0f;
   float mistDepth = 25.0f;
   int mistFalloff = 0;
   float mistIntensity = 0.0f;
   float mistHeight = 0.0f;
   // Data passes (depth, normals, position, mist, index, emission, shadow, AO)
   // leave out surfaces whose alpha is under this.
   float passThreshold = 0.5f;
   // Row 7.3: with `passes` on, depth, normal, albedo, mask and id are extra image outputs next to the image,
   // drawn by the data passes above. `passMask` is the object index the mask is white on.
   bool passes = false;
   int passMask = 1;
   int OutputCount() const override { return passes ? 6 : 1; }
   const char* OutputLabel(int index) const override;
   unsigned int GetOutputTexture(int index) override;

   ~Render3DNode() override;

   unsigned int GetOutputTexture() override { return mFinished ? mFinish.tex : mPanoValid ? mPano.tex : mColorTex; }
   int GetOutputWidth() const override { return mPanoValid ? mPano.w : mWidth; }
   int GetOutputHeight() const override { return mPanoValid ? mPano.h : mHeight; }
   void CookIfNeeded(int frameId) override;
   unsigned long long TextureRevision() const override { return mRevision; }

   IGeometrySource* geometry[kSlots] = { nullptr, nullptr, nullptr, nullptr };
   IGeometrySource** GeometryInputSlot(int slot) override
   {
      return (slot >= 0 && slot < kSlots) ? &geometry[slot] : nullptr;
   }
   // Rebuild and return the flattened list of sources this node draws (the
   // four pins with Group 3D containers expanded, at most kMaxDraw).
   const std::vector<IGeometrySource*>& CollectDraw();
   // Cooks the containers on the pins (a Material or Transform over a model's parts, a Group 3D): what is drawn is
   // their children, which do not cook themselves.
   void CookContainers(int frameId);
   // Same list without touching GPU state, for UI and framing code.
   std::vector<IGeometrySource*> FlattenedGeometry() const;

   // Optional scene nodes. When null, the built-in camera/light values below
   // are used, so a Render node works on its own.
   static const int kLightSlots = 3;
   class CameraNode* camera = nullptr;
   class LightNode* lights[kLightSlots] = { nullptr, nullptr, nullptr };

   // An HDRI node feeds this. Unlike geometry/camera/light, this is an
   // ordinary image cable rather than a raw pointer - an Environment node is
   // just another texture source as far as connection plumbing is concerned.
   static const int kEnvSlot = kSlots + 1 + kLightSlots;
   ImageCable envInput;
   ImageCable& EnvironmentInput() { return envInput; }
   // When an HDRI is patched in, draw it as the background too. Off leaves
   // the flat bgColor clear while still using the HDRI for lighting and
   // reflections - useful when compositing the render over something else.
   bool envAsBackground = true;

   // The 3D View's override of this render's view and lights (Scene3DNode owns
   // it). A camera or light placed in a scene is the node's own result moved by
   // the placement, so it arrives here already computed rather than as a node.
   struct RigLight
   {
      float vec[3] = { 0, 1, 0 };
      float color[3] = { 1, 1, 1 };
      float intensity = 1.0f;
      int type = 0;
      float spotAngle = 45.0f, spotPenumbra = 0.2f, areaW = 1.0f, areaH = 1.0f;
      int areaShape = 0; float areaSpread = 180.0f; // area: 0 rectangle / 1 disc; emission spread in degrees
      float aim[3] = { 0, -1, 0 };       // where a spot or area light points
      float diffuse = 1.0f, specular = 1.0f, transmission = 1.0f;
      float falloff = 0.25f;             // distance falloff; negative = hard (no soft core)
      bool castShadow = true;
      float shadowSoft = 1.0f;           // multiplies the look's shadow softness
      int shadowRes = 0;                 // 0 = the look's quality, else 1024 / 2048 / 4096
      float shadowClip = 0.05f;
      float cutoff = 0.0f;               // point, spot, area: no light past this distance; 0 = none
      std::string ies;                   // point, spot: an IES profile file (row 4.2); empty = none
      // Everything above that the light node sets, from its params.
      void From(const class LightNode& n);
   };
   struct Rig
   {
      bool hasView = false;
      Mat4 view;
      float eye[3] = { 0, 0, 0 };
      class CameraNode* lens = nullptr;  // projection comes from it; null = this node's fov
      bool hasProj = false;              // an exact projection, ahead of lens and fov
      Mat4 proj;
      bool hasLights = false;
      std::vector<RigLight> lights;
      bool wireframe = false;            // black outlines, no shading
      float ambient[3] = { 0, 0, 0 };    // the world's light, added to the ambient
      bool clipOn = false;               // the 3D View's clipping region: keep where dot(clip[i], (p, 1)) >= 0
      float clip[4][4] = {};
      unsigned long long revision = 0;   // bumped by the owner on any change above
   };
   const Rig* rig = nullptr;

   const char* InputLabel(int slot) const override
   {
      static const char* kNames[] = { "geo A", "geo B", "geo C", "geo D",
                                      "camera", "light 1", "light 2", "light 3",
                                      "env" };
      return (slot >= 0 && slot < 9) ? kNames[slot] : nullptr;
   }

   // The view of the last render and its depth buffer, for a node that draws into
   // the same picture (Volume). Depth is a hardware depth value in 0..1. A
   // multisampled render only resolves depth once someone asks for it, so the
   // first frame after RequestDepth() has none (DepthValid() says so).
   // Where a point of an object lands in this render's picture (Screen Point). Works from this frame's camera and
   // objects, before the render itself.
   struct ScreenAsk
   {
      IGeometrySource* target = nullptr;   // null = everything drawn
      std::string part;                    // of a model that keeps its parts
      float offset[3] = { 0, 0, 0 };       // from the middle of it, along its own axes
      bool hide = true;                    // ask what stands in front
      bool selfHides = false;              // the object itself counts too
      float slack = 0.002f;                // how near the point a surface may be and still not hide it
   };
   struct ScreenAnswer { float x = 0.5f, y = 0.5f, depth = 0.0f; bool visible = false; };
   bool PointOnScreen(const ScreenAsk& ask, ScreenAnswer& out);   // false: behind the camera

   struct SceneCamera { Mat4 view, proj; float eye[3] = { 0, 0, 0 }; bool valid = false; };
   const SceneCamera& LastCamera() const { return mLastCamera; }
   unsigned int DepthTexture() const { return mDepthTex; }
   bool DepthValid() const { return mDepthResolved; }
   void RequestDepth()
   {
      if (!mDepthWanted)
      {
         mDepthWanted = true;
         mHasSceneBuilt = false;   // draw again so depth is resolved
      }
   }

   size_t LastTriangleCount() const { return mLastTriangles; }
   size_t LastDrawCalls() const { return mLastDrawCalls; }
   size_t LastGpuBytes() const { return mLastGpuBytes; } // engine path's device allocation (R18), 0 = none
   // Slots that had to re-upload this frame; 0 means everything came from cache.
   size_t LastUploads() const { return mLastUploads; }

   float width = 1024.0f;
   float height = 1024.0f;
   // perspective / orthographic / equirect 360 / cubemap 3x2 / fisheye dome /
   // cylindrical 360. The last four render six 90 degree cube faces from the camera's eye and
   // resample them into the output (Render3DPano.cpp); they need the built-in
   // camera, so a patched Camera node keeps its own projection.
   int projection = 0;
   enum { kPerspective = 0, kOrthographic = 1, kEquirect = 2, kCubemap3x2 = 3, kFisheye = 4, kCylindrical = 5 };
   float domeAngle = 180.0f; // fisheye: the field across the dome circle, 60 to 360 degrees
   int fisheyeLens = 0;      // fisheye: 0 equidistant, 1 equisolid, 2 polynomial
   // Polynomial lens (Blender / Cycles convention): angle = -(k0 + k1 r + k2 r^2 + k3 r^3 + k4 r^4), r in mm on a 36 mm sensor.
   float fisheyeK[5] = { -1.1735144e-05f, -0.019988736f, -3.3525323e-06f, 3.0992753e-06f, -2.6064647e-08f }; // Blender's defaults
   float domeTilt = 0.0f;    // fisheye: 0 = the dome centre looks straight up, 90 = straight ahead
   // Equirect: the latitude and longitude the frame spans, degrees (a full sphere by default).
   float latMin = -90.0f, latMax = 90.0f, lonMin = -180.0f, lonMax = 180.0f;
   bool PanoActive() const { return projection >= kEquirect && camera == nullptr; }
   float fov = 45.0f;
   float orthoHeight = 1.5f;
   float camDistance = 3.0f;
   float camAzimuth = 34.3775f;
   float camElevation = 22.9183f;
   float targetX = 0.0f, targetY = 0.0f, targetZ = 0.0f;
   float nearPlane = 0.05f;
   float farPlane = 100.0f;

   float lightAzimuth = 51.5662f;
   float lightElevation = 51.5662f;
   float lightColor[3] = { 1.0f, 0.98f, 0.94f };
   float lightIntensity = 1.2f;
   // Draw through the Metal engine (ray-traced shadows/reflections, live GI) instead of the GL raster.
   // Off by default; macOS only. Falls back to the GL render when the engine cannot run.
   bool liveEngine = false;
   int liveEngineFeatures = 15;   // bit 0 RT shadows, 1 RT reflections, 2 GI, 3 settle (path trace once still)
   float ambientColor[3] = { 0.28f, 0.32f, 0.42f };
   float rimIntensity = 0.35f;
   bool probesOff = false;   // no GI probes (a lone object on a 2D page: nothing to bounce off)

   // Procedural surround, sampled for both reflections and ambient. Not an
   // HDRI: a three-stop vertical gradient, which is enough to stop metal
   // reading as flat grey.
   static constexpr float kEnvSky[3] = { 0.42f, 0.53f, 0.75f };
   static constexpr float kEnvHorizon[3] = { 0.55f, 0.56f, 0.60f };
   static constexpr float kEnvGround[3] = { 0.16f, 0.14f, 0.13f };
   float envSky[3] = { kEnvSky[0], kEnvSky[1], kEnvSky[2] };
   float envHorizon[3] = { kEnvHorizon[0], kEnvHorizon[1], kEnvHorizon[2] };
   float envGround[3] = { kEnvGround[0], kEnvGround[1], kEnvGround[2] };
   float envIntensity = 1.0f;

   float bgColor[3] = { 0.04f, 0.04f, 0.06f };
   float bgOpacity = 1.0f;
   bool depthTest = true;
   bool backfaceCull = true;

   // How a connected point cloud slot draws (when GetPointCloud() returns
   // non-null for that slot). Applies to every cloud slot uniformly, since
   // it's a property of how this node renders points, not of any one source.
   static const std::vector<std::string>& SpriteShapeNames();
   int spriteShape = 0;      // circle / square
   static const std::vector<std::string>& SpriteSizeModeNames();
   int spriteSizeMode = 0;   // world / screen

   // Shadows. Rendered from the first directional or sun light, or from the
   // built-in light when none is patched in. Point lights are deliberately not
   // supported: an omnidirectional light needs a depth cube map and six passes,
   // which is a different piece of work from this one.
   static const std::vector<std::string>& ShadowQualityNames();
   bool shadowsEnabled = false;
   int shadowQuality = 1;      // index into ShadowQualityNames: 1024/2048/4096
   float shadowBias = 0.0025f;
   float shadowSoftness = 1.0f;
   float shadowStrength = 0.8f;
   int ActiveShadowSize() const { return mShadowSize; }

   // Multisample count for edge antialiasing: 0 is off, otherwise 2/4/8. The
   // scene is drawn into a multisampled buffer and resolved into the ordinary
   // output texture, so the 2D graph downstream sees a normal image either way.
   // Clamped to the driver's GL_MAX_SAMPLES at resource-creation time.
   static const std::vector<std::string>& SampleNames();
   int samples = 2; // index into SampleNames(), so 4x

   // Lighting is computed in linear space and tonemapped on the way out. The
   // clear colour is left alone: it is written straight to the target by
   // glClear, so it is already in the same encoded space the shader outputs.
   static const std::vector<std::string>& TonemapNames();
   float exposure = 1.0f;
   int tonemap = 3; // none / ACES / Reinhard / AgX / Neutral / Brand true; a loaded patch starts from ACES (BeforeLoadParams)

   // HDR: the scene is drawn untonemapped into a 16-bit float target, bloom is
   // taken from the light above `bloomThreshold`, and the tonemap runs once at
   // the end over scene + bloom. On for a new node, off for a patch saved before
   // it existed (BeforeLoadParams), so those render exactly as they did.
   bool hdr = true;
   float bloom = 0.0f;          // amount 0..1; 0 is off
   float bloomThreshold = 1.0f; // linear light, 0.5..8
   float bloomRadius = 0.5f;    // 0 tight .. 1 wide
   // The film finish (Render3DFinish.cpp), over the finished picture of whichever engine drew it. All off by default.
   // Each step scales a pixel's three channels alike, so none of them shifts a colour's hue.
   float glare = 0.0f;      // 0..1: light spilling across the lens, wide and soft (bloom is the glow close around a light)
   float contrast = 1.0f;   // 1 = as it is; steeper above, flatter below
   float vignette = 0.0f;   // 0..1: darker toward the corners
   float grain = 0.0f;      // 0..1: film grain, new on every frame
   float grainSize = 1.5f;  // the grain's size in pixels of a 1080-line picture
   bool FinishActive() const { return renderPass == 0 && (glare > 0.0f || contrast != 1.0f || vignette > 0.0f || grain > 0.0f); }
   bool HdrActive() const { return hdr && renderPass == 0 && !SolidActive(); }
   void BeforeLoadParams() override { hdr = false; tonemap = 1; passThreshold = 0.0f; }
   void BeforeLoadRev3() override { meshColours = false; enginePoints = false; }
   int ActiveSamples() const { return mActiveSamples; }

   // --- Render quality (v0.6 3.5). All off by default, so a patch saved before
   // they existed renders exactly as it did.
   // Ambient occlusion: darkens creases and contact points from the depth
   // buffer (screen space, view-space hemisphere taps, depth-aware blur).
   // `ao` is the strength 0..1, `aoRadius` the reach in world units.
   float aoStrength = 0.0f;
   float aoRadius = 0.5f;
   // Depth of field: a thin-lens blur from the depth buffer. `dofAperture` 0
   // is off; `focusDistance` is the distance from the camera that stays sharp.
   float dofAperture = 0.0f;
   float focusDistance = 4.0f;
   // The aperture's shape: 0 blades is round, 3 or more a polygon turned by `dofRotation` degrees;
   // `dofRatio` stretches it tall (above 1) or wide (below 1), as an anamorphic lens does.
   int dofBlades = 0;
   // Fog (row 5.3): one homogeneous medium filling the box fogMin..fogMax (world units), traced by the settle path
   // tracer. fogDensity is extinction per unit, fogColor the share scattered (the rest absorbed), fogAnisotropy
   // the Henyey-Greenstein g (0 even, toward 1 forward). 0 density is off.
   float fogDensity = 0.0f;
   float fogColor[3] = { 0.9f, 0.9f, 0.9f };
   float fogAnisotropy = 0.0f;
   // Absorption in the same box: light lost per unit, by channel, density x (1 - colour) as Blender's Volume
   // Absorption. Water takes red first, so far things turn blue. 0 is off.
   float fogPatchiness = 0.0f, fogPatchSize = 4.0f; // drifting murk in the haze: how uneven, and how big a patch is
   float fogAbsorption = 0.0f;
   float fogAbsorptionColor[3] = { 0.35f, 0.8f, 0.92f };
   bool aiClean = false; // settle: finish the picture with Open Image Denoise when it is installed
   bool enginePoints = true;  // ray engine: loose points (particles, sand grains) show as small balls; off in a patch saved before rev 3
   bool meshColours = true;   // ray engine: colours stored on a mesh's points show, as in the plain view; off in a patch saved before rev 3
   bool lighterFar = false;   // live: copies that look small are drawn from a lighter mesh, where the source has one
   bool lightFollows = false; // live: bounce light and reflections keep up when the camera, objects or lamps move
   bool caustics = true; // settle: light focused through glass and water
   float fogFalloff = 0.0f; // row 4.1: 0 fills the box evenly, 1 thins it to a soft puff toward the faces
   float fogMin[3] = { -1000.0f, -1000.0f, -1000.0f }, fogMax[3] = { 1000.0f, 1000.0f, 1000.0f };
   float dofRotation = 0.0f;
   float dofRatio = 1.0f;
   // Settle's lens (row 6.2): cat-eye bokeh toward the edges (0..1), radial distortion (+ pincushion, - barrel)
   // and lateral chromatic aberration. All 0 = an ideal lens.
   float dofCatEye = 0.0f, lensDistortion = 0.0f, lensCA = 0.0f;
   // Keep the output texture as 16-bit float instead of 8-bit, so a 16-bit PNG
   // or EXR carries real precision and, with tonemap off, light above 1.0.
   bool floatOutput = false;
   // Offline renders only (export, --frame, a take): draw this many sub-pixel
   // jittered passes and average them, on top of the multisampling. 1 is one pass.
   int supersample = 1;
   // Cavity (Blender's Solid-mode option, here on the lit render): darkens valleys
   // and lightens ridges. World cavity measures them across `cavityDistance` in
   // scene units, screen cavity from the pixel-to-pixel turn of the surface.
   static const std::vector<std::string>& CavityTypeNames();
   // Solid shading: the scene's shapes without its materials' lighting, for
   // blocking out and checking form. Lit by a studio rig, a matcap or nothing,
   // coloured by material, vertex colour, one colour, a colour per object, or
   // the texture. Only the Color pass; no HDR, bloom or tonemap.
   static const std::vector<std::string>& ViewShadingNames();
   static const std::vector<std::string>& SolidLightingNames();
   static const std::vector<std::string>& SolidColorNames();
   static const std::vector<std::string>& MatcapNames();
   int viewShading = 0;         // rendered / solid
   int solidLighting = 0;       // studio / matcap / flat
   int solidColor = 0;          // material / attribute / single / random / texture
   float solidSingle[3] = { 0.8f, 0.8f, 0.8f };
   int matcap = 0;
   bool solidSpecular = true;
   bool studioWorld = false;    // the studio rig turns with the world instead of the camera
   float studioRotation = 0.0f; // degrees about the world's up axis, world-space rig only
   float studioIntensity = 1.0f; // how bright the studio rig or matcap lights the shapes
   bool matcapFlip = false;     // the matcap mirrored left to right
   bool solidShadows = false;   // the casting light's shadow over the solid shapes
   float solidShadowIntensity = 0.5f;
   bool SolidActive() const { return viewShading == 1 && renderPass == 0; }
   bool cavity = false;
   int cavityType = 0;          // world / screen / both
   float cavityRidge = 1.0f, cavityValley = 1.0f;
   float curvatureRidge = 1.0f, curvatureValley = 1.0f;
   float cavityDistance = 0.2f;
   bool PostActive() const
   {
      return renderPass == 9 || (renderPass == 0 && (aoStrength > 0.0f || dofAperture > 0.0f || cavity));
   }
   // Motion blur: each pixel smeared along how far it moved since the last frame,
   // for `motionShutter` of a frame, before, around or after the frame's moment.
   // Object and camera motion; a shape that changes in place does not blur.
   static const std::vector<std::string>& MotionPositionNames();
   bool motionBlur = false;
   float motionShutter = 0.5f;  // fraction of a frame
   int motionPosition = 1;      // start / center / end
   float motionMax = 32.0f;     // longest smear, pixels at 1080 high
   // Pass 26 (Vector): screen motion since the last frame, 0.5 grey = still, drawn by the motion-blur velocity cook.
   static constexpr int kVectorPass = 26;
   bool MotionActive() const { return ((motionBlur && motionShutter > 0.0f && renderPass == 0) || renderPass == kVectorPass) && !PanoActive(); }

   // Engine: raster (the live shader) or path trace (Render3DPathTrace: bounced light, a shadow from
   // every light, real refraction). Path trace renders the beauty pass of a perspective or
   // orthographic camera; every other case stays raster. Live, it shows the raster frame while
   // anything moves and refines toward `ptSamples` once the view is still; an offline render
   // traces all `ptSamples` for every frame.
   static const std::vector<std::string>& EngineNames();
   static bool LiveEngineAvailable(); // the Metal live engine is built in (macOS today)
   bool LiveActive() const { return liveEngine || (engine >= 2 && LiveEngineAvailable()); }
   int engine = 0;
   int ptSamples = 128;
   int ptBounces = 6;
   bool PathTraceActive() const { return engine == 1 && renderPass == 0 && !SolidActive() && !PanoActive(); }
   int PathTraceSampleCount() const;

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("engine", engine); v.Int("ptSamples", ptSamples); v.Int("ptBounces", ptBounces);
      v.Float("ao", aoStrength); v.Float("aoRadius", aoRadius);
      v.Float("dofAperture", dofAperture); v.Float("focusDistance", focusDistance);
      v.Int("dofBlades", dofBlades); v.Float("dofRotation", dofRotation); v.Float("dofRatio", dofRatio);
      v.Float("dofCatEye", dofCatEye); v.Float("lensDistortion", lensDistortion); v.Float("lensCA", lensCA);
      v.Float("fogDensity", fogDensity); v.Color("fogColor", fogColor); v.Float("fogAnisotropy", fogAnisotropy); v.Float("fogFalloff", fogFalloff);
      v.Float("fogPatchiness", fogPatchiness); v.Float("fogPatchSize", fogPatchSize); v.Float("fogAbsorption", fogAbsorption); v.Color("fogAbsorptionColor", fogAbsorptionColor); v.Bool("caustics", caustics); v.Bool("aiClean", aiClean); v.Bool("lightFollows", lightFollows); v.Bool("lighterFar", lighterFar); v.Bool("meshColours", meshColours); v.Bool("enginePoints", enginePoints);
      v.Float("fogMinX", fogMin[0]); v.Float("fogMinY", fogMin[1]); v.Float("fogMinZ", fogMin[2]);
      v.Float("fogMaxX", fogMax[0]); v.Float("fogMaxY", fogMax[1]); v.Float("fogMaxZ", fogMax[2]);
      v.Bool("floatOutput", floatOutput); v.Int("supersample", supersample);
      v.Float("width", width); v.Float("height", height);
      v.Int("renderPass", renderPass);
      v.Float("mistStart", mistStart); v.Float("mistDepth", mistDepth); v.Int("mistFalloff", mistFalloff);
      v.Float("mistIntensity", mistIntensity); v.Float("mistHeight", mistHeight);
      v.Float("passThreshold", passThreshold);
      v.Bool("passes", passes); v.Int("passMask", passMask);
      v.Bool("cavity", cavity); v.Int("cavityType", cavityType);
      v.Int("viewShading", viewShading); v.Int("solidLighting", solidLighting); v.Int("solidColor", solidColor);
      v.Color("solidSingle", solidSingle); v.Int("matcap", matcap); v.Bool("solidSpecular", solidSpecular);
      v.Bool("studioWorld", studioWorld); v.Float("studioRotation", studioRotation);
      v.Float("studioIntensity", studioIntensity); v.Bool("matcapFlip", matcapFlip);
      v.Bool("solidShadows", solidShadows); v.Float("solidShadowIntensity", solidShadowIntensity);
      v.Float("cavityRidge", cavityRidge); v.Float("cavityValley", cavityValley);
      v.Float("curvatureRidge", curvatureRidge); v.Float("curvatureValley", curvatureValley);
      v.Float("cavityDistance", cavityDistance);
      v.Bool("motionBlur", motionBlur); v.Float("motionShutter", motionShutter);
      v.Int("motionPosition", motionPosition); v.Float("motionMax", motionMax);
      v.Int("projection", projection); v.Float("fov", fov);
      v.Float("orthoHeight", orthoHeight); v.Float("domeAngle", domeAngle); v.Float("domeTilt", domeTilt); v.Int("fisheyeLens", fisheyeLens); v.Float("camDistance", camDistance);
      v.Float("fisheyeK0", fisheyeK[0]); v.Float("fisheyeK1", fisheyeK[1]); v.Float("fisheyeK2", fisheyeK[2]); v.Float("fisheyeK3", fisheyeK[3]); v.Float("fisheyeK4", fisheyeK[4]);
      v.Float("latMin", latMin); v.Float("latMax", latMax); v.Float("lonMin", lonMin); v.Float("lonMax", lonMax);
      v.Float("camAzimuth", camAzimuth); v.Float("camElevation", camElevation);
      v.Float("targetX", targetX); v.Float("targetY", targetY); v.Float("targetZ", targetZ);
      v.Float("near", nearPlane); v.Float("far", farPlane);
      v.Float("lightAzimuth", lightAzimuth); v.Float("lightElevation", lightElevation);
      v.Color("lightColor", lightColor); v.Float("lightIntensity", lightIntensity);
      v.Color("ambient", ambientColor); v.Float("rim", rimIntensity);
      v.Color("envSky", envSky); v.Color("envHorizon", envHorizon);
      v.Color("envGround", envGround); v.Float("envIntensity", envIntensity);
      v.Bool("envAsBackground", envAsBackground);
      v.Color("bg", bgColor); v.Float("bgOpacity", bgOpacity);
      v.Bool("depthTest", depthTest); v.Bool("cull", backfaceCull);
      v.Int("spriteShape", spriteShape); v.Int("spriteSizeMode", spriteSizeMode);
      v.Int("samples", samples); v.Int("tonemap", tonemap); v.Float("exposure", exposure);
      v.Bool("hdr", hdr); v.Float("bloom", bloom);
      v.Float("bloomThreshold", bloomThreshold); v.Float("bloomRadius", bloomRadius);
      v.Float("glare", glare); v.Float("contrast", contrast); v.Float("vignette", vignette); v.Float("grain", grain); v.Float("grainSize", grainSize);
      v.Bool("shadows", shadowsEnabled); v.Int("shadowQuality", shadowQuality);
      v.Float("shadowBias", shadowBias); v.Float("shadowSoftness", shadowSoftness);
      v.Float("shadowStrength", shadowStrength);
   }

private:
   // One set of GPU buffers per input slot, kept across frames. Re-uploading a
   // subdivided mesh every frame was costing more than drawing it; now the
   // upload only happens when the source's mesh stamp actually moves.
   //
   // Keyed per slot rather than by source pointer so there is no map to sweep
   // and no chance of a freed node leaving a dangling key behind: a slot that
   // changes source simply invalidates and re-uploads.
   struct GpuMesh
   {
      unsigned int vao = 0, vbo = 0, ibo = 0, instanceVbo = 0, instanceColorVbo = 0, vertexColorVbo = 0, wearVbo = 0;
      // Object-space bounds, computed once per upload. The shadow volume has to
      // be fitted to the scene every frame, and walking every vertex of a
      // hundred-thousand-triangle mesh to do that would cost more than the
      // shadow pass itself.
      float lo[3] = { 0, 0, 0 };
      float hi[3] = { 0, 0, 0 };
      bool hasBounds = false;
      const void* source = nullptr;
      unsigned long long meshRevision = 0;
      unsigned long long instanceRevision = 0;
      unsigned long long instanceColorRevision = 0;
      int indexCount = 0;
      // Vertex count, used instead of indexCount to draw a vertices-only mesh
      // (Points to Vertices' output - no edges, no faces) as GL_POINTS rather
      // than silently drawing nothing.
      int vertexCount = 0;
      int instanceCount = 0;
      size_t instanceVboBytes = 0;
      size_t instanceColorVboBytes = 0;
      bool instanceAttribsOn = false;
      bool instanceColored = false;
      bool hasVertexColor = false;
      bool hasWear = false; // row 4.4: location 9 carries curvature, cavity
      // The GetInstanceGroupMatrix() baked into the uploaded instance buffer
      // last time it was rebuilt, so a Transform node's own params changing -
      // which doesn't bump the instancer's own InstanceRevision() - still
      // triggers a re-upload.
      Mat4 instanceGroupMatrix;
      // A selectionOnly Delete/Transform downstream of the instancer publishes
      // its own transform list via InstanceTransformOverride() instead of
      // touching the instancer, so neither instanceRevision nor
      // instanceGroupMatrix above catch it changing on its own. The owning
      // node bumps its own MeshRevision() on every real rebuild of that list
      // (GetMesh() always stamps a fresh revision, override or not), so this
      // mirrors `revision`/`meshRevision` at the point the instance buffer was
      // last uploaded.
      unsigned long long instanceOverrideRevision = 0;
      // A translucent instanced mesh uploads its copies sorted far-to-near from the camera (see drawSlot); the eye
      // they were sorted for, so a camera move re-sorts and a still camera uploads nothing.
      bool instanceSorted = false;
      float instanceSortEye[3] = { 0.0f, 0.0f, 0.0f };
   };

   bool EnsureResources(int w, int h, int sampleCount);
   bool EnsureShader();
   bool EnsureShadowResources(int size);
   bool EnsureShadowShader();
   bool EnsureEnvBgShader();
   void ReleaseGpuMesh(GpuMesh& gpu);
   void ReleaseTargets();
   void ReleaseShadowTargets();

   // Everything the actual draw (shadow + opaque + transmissive passes)
   // depends on. When this is identical to the last cook, the previous
   // mColorTex/mSceneColorTex contents are still correct and the whole
   // draw can be skipped - mirrors GeometryOpNode::Signature on the mesh
   // side, just gathered from more places (own params, an optional camera
   // node, up to kLightSlots optional light nodes, each geometry slot's
   // mesh revision + material + world transform + instancing state, and
   // the optional env map).
   //
   // Deliberately conservative in one place rather than tracking it exactly:
   // a camera/light with orbitPerBeat != 0 moves continuously from Transport
   // beats alone, with no param edit to detect, so that always forces a
   // redraw - a correctness-safe no-op for the non-orbiting case this cache
   // actually targets. The surface/albedo texture used to need the same
   // treatment (IGeometrySource had no revision stamp for a texture's
   // *contents*, only GetSurfaceTexture()'s GL handle, which a persistent-FBO
   // producer like Formula/Filter keeps unchanged across recooks), but
   // SurfaceTextureRevision() now provides that stamp, so it's tracked like
   // meshRev/cloudRev/curveRev below instead of forcing a redraw. The
   // remaining per-channel material maps (roughness/metallic/normal/ao)
   // still have no revision stamp of their own, so any of those being bound
   // still forces a redraw.
   //
   // meshRev/cloudRev/curveRev are kept as three SEPARATE fields rather than
   // folded into one via XOR (or any other combiner). Several
   // IGeometrySource implementations deliberately return the same counter
   // from two of MeshRevision()/PointCloudRevision()/CurveStamp() - e.g.
   // MeshToPointsNode, DistributePointsOnFacesNode, DistributePointsInGridNode
   // (mesh cache and point cache rebuilt together, sharing mMeshRevision) and
   // CurveNode (mesh and curve share mRevision). That sharing is correct on
   // the producer side. But XOR-folding those three counters into one
   // geomRev means a ^ a == 0 for any node aliasing two of them, so the fold
   // was a constant 0 forever no matter how much the geometry changed - the
   // signature never moved and the viewport froze on the first frame. Keeping
   // the three stamps separate here makes that cancellation impossible: a
   // change to any one component always shows up in its own field.
   // RENDER3DCACHESWEEPTEST checks this generically.
   //
   // modelMatrix/instanceGroupMatrix cover a Geometry node's own
   // spin/orbit-driven transform (evaluated live off the transport clock,
   // with no revision bump of its own - see GeometryNode::GetModelMatrix)
   // and a wrapping Transform node sitting between an instancer and this
   // node (which likewise doesn't bump the instancer's InstanceRevision()).
   // instanceRev/instanceCount cover a Particle System -> Instance on Points
   // chain: the instanced mesh's own MeshRevision()/PointCloudRevision()/
   // CurveStamp() never change (the instance shape is constant, and the
   // instancer doesn't override the point-cloud/curve stamps), so without
   // these the moving instance transforms would never invalidate the cache.
   struct SceneSignature
   {
      std::vector<float> own;
      bool hasCamera = false;
      Mat4 fitView, fitProj;   // where "fit to object" put the camera: it follows things no other entry here sees
      std::vector<float> camera;
      bool hasLight[kLightSlots] = { false, false, false };
      std::vector<float> light[kLightSlots];
      // One entry per drawn source (the flattened draw list, groups expanded),
      // sized by BuildSceneSignature. A different count is a different scene.
      std::vector<unsigned char> hasGeom;
      std::vector<unsigned long long> meshRev;
      std::vector<unsigned long long> cloudRev;
      std::vector<unsigned long long> curveRev;
      std::vector<unsigned long long> surfaceTexRev;
      std::vector<Material> material;
      std::vector<MappingTransform> mapping;
      std::vector<Mat4> modelMatrix;
      std::vector<unsigned long long> instanceRev;
      std::vector<size_t> instanceCount;
      std::vector<int> rayHide;      // path tracer ray visibility bits per source
      std::vector<unsigned long long> grain; // Crumble settings per source, 0 none
      std::vector<Mat4> instanceGroupMatrix;
      bool envConnected = false;
      unsigned long long rigRevision = 0;
      unsigned long long envRev = 0;
      float envRotation = 0.0f;
      float envIntensity = 1.0f;
      std::vector<float> envSun;
      bool animated = false;
      bool texturedMaterial = false;

      bool operator==(const SceneSignature& o) const
      {
         if (rigRevision != o.rigRevision)
            return false;
         if (animated || o.animated || texturedMaterial || o.texturedMaterial)
            return false; // never treated as a cache hit
         if (own != o.own || hasCamera != o.hasCamera || camera != o.camera || !(fitView == o.fitView) || !(fitProj == o.fitProj))
            return false;
         for (int i = 0; i < kLightSlots; i++)
            if (hasLight[i] != o.hasLight[i] || light[i] != o.light[i])
               return false;
         if (hasGeom.size() != o.hasGeom.size())
            return false;
         for (size_t i = 0; i < hasGeom.size(); i++)
         {
            if (hasGeom[i] != o.hasGeom[i] || meshRev[i] != o.meshRev[i] ||
                cloudRev[i] != o.cloudRev[i] || curveRev[i] != o.curveRev[i] ||
                surfaceTexRev[i] != o.surfaceTexRev[i] || instanceRev[i] != o.instanceRev[i] ||
                instanceCount[i] != o.instanceCount[i])
               return false;
            if (hasGeom[i] && memcmp(&material[i], &o.material[i], sizeof(Material)) != 0)
               return false;
            if (hasGeom[i] && memcmp(&mapping[i], &o.mapping[i], sizeof(MappingTransform)) != 0)
               return false;
            if (hasGeom[i] && !(modelMatrix[i] == o.modelMatrix[i]))
               return false;
            if (hasGeom[i] && !(instanceGroupMatrix[i] == o.instanceGroupMatrix[i]))
               return false;
         }
         return envConnected == o.envConnected && envRev == o.envRev && envRotation == o.envRotation &&
                envIntensity == o.envIntensity && envSun == o.envSun;
      }
   };
   SceneSignature BuildSceneSignature();
   // The camera this frame is drawn through: the 3D View's, the Camera node's or the built-in one, then its fit.
   void ResolveCamera(float aspect, float eye[3], Mat4& view, Mat4& proj);
   void FitPoints(const CameraNode& lens, std::vector<float>& out);
   // The drawn sources that come from `target` (null = all of them) and whose part name fits.
   std::vector<IGeometrySource*> DrawnFrom(IGeometrySource* target, const std::string& part) const;
   struct ScreenBox { unsigned long long revision = 0; float lo[3], hi[3]; };
   std::map<const IGeometrySource*, ScreenBox> mScreenBoxes;    // object space, for PointOnScreen
   struct FitOutline { unsigned long long revision = 0; std::vector<float> points; bool seen = false; };
   std::map<const IGeometrySource*, FitOutline> mFitOutlines;   // object space, made again when a mesh changes
   // World-space bounds of everything patched in, from the cached per-slot
   // object-space boxes pushed through each source's model matrix.
   bool SceneBounds(float outLo[3], float outHi[3]);
public:
   // World box of one source of the last draw, from the same bounds.
   bool SourceBounds(const IGeometrySource* source, float outLo[3], float outHi[3]) const;
private:

   // Resolve target: a plain texture, and what the rest of the graph reads.
   unsigned int mFbo = 0;
   unsigned int mColorTex = 0;
   unsigned int mDepthTex = 0; // a texture, so the post stage can sample it
   SceneCamera mLastCamera;
   bool mDepthWanted = false, mDepthResolved = false;
   bool mFloatTarget = false;
   // Post stage (AO, depth of field) and offline accumulation.
   GLUtil::Fbo mPostAo[2], mPostOut;
   unsigned int mProgAo = 0, mProgAoBlur = 0, mProgPost = 0;
   bool mPostShadersTried = false;
   GLUtil::Fbo mAccum[2];
   unsigned int mProgAccum = 0, mProgAccumDone = 0;
   int mJitterIndex = -1; // >= 0 while an offline pass is being accumulated
   bool mAccumEngine = false; // Accumulate's passes are live engine frames
   bool mInAccumulate = false;
   bool EnsurePostShaders();
   void RunPost(const Mat4& proj, bool ortho, int w, int h);
   // Motion blur state: last frame's matrices per source, and this frame's as they are drawn.
   std::map<const void*, Mat4> mPrevModel, mCurModel;
   Mat4 mPrevViewProj, mCurViewProj;
   bool mHasPrev = false;
   int mMotionFrame = -1;
   bool mVelocityPass = false;     // this cook draws screen motion instead of colour
   GLUtil::Fbo mVelocity, mMotionOut;
   unsigned int mProgMotion = 0;
   Mat4 MotionDelta(const void* source, const Mat4& model);
   void RunMotionBlur(const Mat4& proj, const Mat4& viewProj, int w, int h);
   void ReleasePost();
   // HDR finish (Render3DHdr.cpp): bloom chain, then tonemap, back into mColorTex.
   static constexpr int kBloomLevels = 6;
   GLUtil::Fbo mBloomDown[kBloomLevels], mBloomUp[kBloomLevels], mHdrOut;
   unsigned int mProgBloomPre = 0, mProgBloomDown = 0, mProgBloomUp = 0, mProgHdr = 0;
   bool mHdrShadersTried = false;
   bool mEnvBgDrawn = false;
   bool EnsureHdrShaders();
   void RunHdr(unsigned int colorTex, unsigned int depthTex, int w, int h, unsigned int dstFbo);
   void ReleaseHdr();
   // The film finish (Render3DFinish.cpp), into a texture of its own so a picture that is shown again is not finished twice.
   void CookPicture(int frameId);
   void RunFinish();
   void ReleaseFinish();
   GLUtil::Fbo mFinish;
   unsigned int mProgFinish = 0, mProgGlare = 0;
   bool mFinished = false;
   std::vector<float> mFinishedWith;           // what the finished picture was made with
   unsigned long long mFinishedOf = 0;

   // 360 / dome (Render3DPano.cpp): six faces into a cube map, then one
   // resample pass to the chosen layout. mFaceOverride >= 0 while CookOnce is
   // drawing face N at mFaceSide.
   void CookPano(int frameId);
   bool EnsurePanoShaders();
   void ReleasePano();
   void ReleasePanoTargets();   // frees the cube and output targets, keeps the compiled programs
   int mFaceOverride = -1;
   int mFaceSide = 0;
   bool mPanoValid = false;
   bool mHasPanoSig = false;
   SceneSignature mPanoSig;
   GLUtil::Fbo mPano, mPanoDepth;
   unsigned int mCubeColor = 0, mCubeDepth = 0, mCubeFbo = 0;
   int mCubeSide = 0;
   unsigned int mProgCubeCopy = 0, mProgPano = 0;
   bool mPanoShadersTried = false;
   void CookOnce(int frameId);
   bool Accumulate(int frameId);

   // Path trace engine (Render3DPathTraceCook.cpp). CookPathTrace runs before the raster cook and
   // returns true when this frame's mColorTex is the traced image (raster skipped). Live, any change
   // since the last frame hands the frame to raster; once a frame is the same as the one before, the
   // BVH is rebuilt if the geometry or materials differ from mPtBuiltSig and the samples restart.
   // The camera and lights come from the last raster cook (mLastCamera, mPtLights), which drew the
   // same scene; an offline render runs one raster cook first for that.
   bool CookPathTrace(int frameId);
   // Metal engine path (Apple only; see Render3DEngine.cpp). True when it drew this frame.
   bool CookEngine(int frameId);
public:
   // Why the Metal engine path is not drawing (a shader or pipeline that failed to build), empty when it is fine
   // or not in use. Shown on the node: a failed pipeline is an error, not a quiet fallback to raster.
   const std::string& EngineError() const { return mEngineError; }
private:
   std::string mEngineError;
   void ReleaseEngine();
public:
   struct EngineState; // public so Render3DEngine.cpp's file-local helpers can take it
private:
   EngineState* mEng = nullptr;
   void ReleasePathTrace();
   static bool PtSameGeometry(const SceneSignature& a, const SceneSignature& b);
   static bool PtSameView(const SceneSignature& a, const SceneSignature& b);
   void StashPathTraceLights(int count, const int* types, const float* dirs, const float* aims, const float* colsSrgb,
                             const float* power, const float* spotAngle, const float* spotPenumbra,
                             const float* area, const float* terms, const float* cutoff);
   class Render3DPathTrace* mPathTrace = nullptr;
   std::vector<float> mPtLights;   // kPtLightFloats per light, packed by StashPathTraceLights
   SceneSignature mPtLastSig;
   SceneSignature mPtBuiltSig;
   bool mPtHasLastSig = false;
   bool mPtSceneBuilt = false;
   bool mPtStill = false;
   // The Crumble body's mean distance field, rebuilt only when the mesh itself changes.
   std::unique_ptr<Grain::Distance> mGrainSdf;
   unsigned long long mGrainSdfKey = 0;
   // Raster GI probes (Render3DPathTraceCook.cpp): a grid over the scene, traced by a second path
   // tracer and kept as one ambient cube per probe in mProbeTex (six face slabs along z, alpha =
   // validity) with each face's mean hit distance and its square in mProbeDepthTex. Rebuilt when
   // geometry, lights or world change.
   void UploadPtScene(class Render3DPathTrace& pt);
   void SetPtWorld(class Render3DPathTrace& pt);
   void UpdateProbes(const SceneSignature& sig);
   void ReleaseProbes();
   class Render3DPathTrace* mProbeTrace = nullptr;
   std::vector<float> mProbeKey;
   SceneSignature mProbeBuiltSig, mProbeLastSig;
   bool mProbeSceneBuilt = false, mProbeValid = false, mProbeHasLastSig = false;
   unsigned int mProbeTex = 0, mProbeDepthTex = 0;   // depth: per face mean first-hit distance and its square
   float mProbeLo[3] = { 0, 0, 0 }, mProbeStep[3] = { 1, 1, 1 };
   int mProbeDims[3] = { 0, 0, 0 };
   // Multisampled draw target, blitted into the above. Unused when samples == 0.
   unsigned int mMsFbo = 0;
   unsigned int mMsColor = 0;
   unsigned int mMsDepth = 0;
   int mActiveSamples = 0;
   int mWidth = 0, mHeight = 0;

   // Snapshot of the opaque pass, sampled by the transmissive pass below for
   // screen-space refraction. Mipmapped so transmissionRoughness can blur the
   // sample the same way sampleEnv() blurs a reflection - a cheap stand-in for
   // a real rough-refraction filter. This is a screen-space approximation, not
   // raytraced glass: geometry hidden behind other transmissive geometry, or
   // seen only through it, is not captured and will look wrong for thick or
   // overlapping transmissive objects.
   unsigned int mSceneColorFbo = 0;
   unsigned int mSceneColorTex = 0;
   float mSceneMaxLod = 0.0f;

   // The program draws go through, one of the two below: every uniform call
   // names mProgram, so switching it switches where they land.
   unsigned int mProgram = 0;
   unsigned int mProgramFull = 0;
   // Same shader with both discards compiled out (INF_NO_DISCARD), for opaque
   // mesh draws with no alpha cutoff; 0 if it failed to link.
   unsigned int mProgramOpaque = 0;
   bool mShaderTried = false;
   // Row 1.3: the Field material library spliced into the forward shader, and its program set's key.
   std::string mFldGlsl;
   unsigned long long mFldKey = 0;
   void SyncFieldPrograms();
   unsigned int mEnvBgProgram = 0;
   bool mEnvBgShaderTried = false;
   // Empty VAO for the background's vertexless "big triangle" - core profile
   // requires one bound to draw at all, even when no attribute is read.
   unsigned int mEnvBgVao = 0;
   unsigned int mShadowProgram = 0;
   bool mShadowShaderTried = false;
   unsigned int mShadowFbo = 0;
   unsigned int mShadowTex = 0;
   int mShadowSize = 0;
   Mat4 mLightViewProj;
   std::vector<GpuMesh> mGpu;
   // The sources actually drawn: the four geometry pins with every Group 3D
   // expanded into its children, rebuilt each cook.
   std::vector<IGeometrySource*> mDraw;
   int mLastCookFrame = -1;
   // Last sprite-fill clamp factor this node reported (1 = not clamping).
   // The clamp is evaluated on every instance-buffer rebuild, which for an
   // animating cloud is every frame, so the warning is only printed when the
   // factor actually moves - on Windows stderr is the rolling log file
   // (CrashHandlerWin.cpp), and a per-frame line would bury everything else.
   float mLastFillClamp = 1.0f;
   size_t mLastTriangles = 0;
   size_t mLastDrawCalls = 0;
   size_t mLastGpuBytes = 0;
   size_t mLastUploads = 0;
   bool mHasSceneBuilt = false;
   SceneSignature mSceneBuilt;
   // Row 7.3: the pass outputs (depth, normal, albedo, mask, id) and the scene they were drawn for.
   GLUtil::Fbo mPassFbo[5];
   bool mPassValid = false, mPassKeepFloat = false;
   SceneSignature mPassSig;
   void CookPasses(int frameId);
   unsigned long long mRevision = 0;
};
