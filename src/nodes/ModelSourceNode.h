#pragma once

#include <algorithm>
#include <string>
#include <vector>

#include "Geometry3DNodes.h"
#include "GltfImport.h"
#include "ModelParts.h"
#include "RigPose.h"

// Loads a mesh off disk and feeds it into the geometry graph, so an imported
// model can be run through the same operators as a generated primitive.
//
// Decoding goes through ModelIO in the platform shim rather than a bundled
// importer, matching how images and video are handled: OBJ, PLY, STL, USD and
// USDZ come free with the OS. glTF goes through core/GltfImport; FBX is not
// covered.
//
// A skinned or morphing glTF poses on the CPU (core/Skinning.h): Clip picks an
// animation, Speed / Phase / Sync drive its time from the transport, and each
// morph target gets a weight. All of them are params, so modulation can scrub
// a clip or push a shape key. The rest pose sets the unit-box fit, and every
// posed frame reuses it so the model doesn't breathe as it moves.
//
// A STEP file (core/StepImport.h), or a glTF with "keep parts" on, keeps its named parts (ModelParts.h): Render 3D
// draws each on its own, `parts` moves, turns and colours them by name and `explode` spreads them. Any other
// node gets them baked into one mesh, as Group 3D does.
//
// A .ply with no faces (a scan, a Gaussian-splat export) loads as a point
// cloud instead (core/PlyPoints.h, read the same on every platform): the mesh
// is empty, GetPointCloud() carries the points with the file's colours, and
// GetGpuPoints() uploads them once per load or point-size change.
class ModelSourceNode : public INode, public IGeometrySource, public IRigged
{
public:
   static INode* Create() { return new ModelSourceNode(); }

   ~ModelSourceNode() override;

   // Like GeometryNode, this emits no image; the preview is a text summary.
   unsigned int GetOutputTexture() override;
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override
   {
      if (bypassed)
      {
         static const Mesh kEmptyMesh;
         return kEmptyMesh;
      }
      UpdatePose();
      BakeParts();
      return mMesh;
   }
   unsigned long long MeshRevision() override
   {
      if (bypassed)
         return 0;
      UpdatePose();
      BakeParts();
      return mMeshRevision;
   }
   Mat4 GetModelMatrix() const override;
   Material GetMaterial() const override;
   unsigned long long MaterialRevision() const override;
   unsigned int GetSurfaceTexture() override;
   unsigned long long SurfaceTextureRevision() const override { return mTextureInput.Revision(); }

   const std::vector<Particle>* GetPointCloud() override;
   unsigned long long PointCloudRevision() override;
   const GpuPoints* GetGpuPoints() override;

   ImageCable& TextureInput() { return mTextureInput; }
   const char* InputLabel(int) const override { return "texture"; }

   bool Load(const std::string& path);
   const std::string& Path() const { return mPath; }
   const std::string& Status() const { return mStatus; }
   size_t TriangleCount() const { return mParts.empty() ? mMesh.indices.size() / 3 : mPartTriangles; }
   bool IsPointCloud() const { return mIsPoints; }
   size_t PointCount() const { return mIsPoints ? mPoints.size() : 0; }

   int GroupChildCount() const override { return bypassed ? 0 : (int)mParts.size(); }
   IGeometrySource* GroupChild(int i) const override { return i >= 0 && i < (int)mParts.size() ? mParts[i].get() : nullptr; }
   bool HasNamedParts() const override { return !mParts.empty(); }
   // Each name once, in the file's order.
   const std::vector<std::string>& PartNames() const { return mPartNames; }
   bool IsStep() const { return mIsStep; }
   bool IsGltf() const { return mIsGltf; }
   // Works out every part's matrix and slot again when a setting they come from moved.
   void SyncParts();

   static constexpr int kMaxMorphs = 64;
   bool HasRig() const { return !mRig.joints.empty() || !mRig.morphDeltas.empty(); }
   bool HasSkin() const { return !mRig.joints.empty(); }
   // "rest pose" followed by the file's clip names.
   std::vector<std::string> ClipNames() const;
   int MorphCount() const { return (int)std::min<size_t>(mRig.morphNames.size(), kMaxMorphs); }
   const std::string& MorphName(int i) const { return mRig.morphNames[i]; }
   // Seconds into the current clip as last posed (0 in the rest pose).
   float ClipTime() const { return mPosedTime; }

   // IRigged (the 3D View's Pose mode): pose slots and IK live in `pose`.
   bool Poseable() const override { return HasSkin(); }
   int JointCount() const override { return (int)mRig.joints.size(); }
   const std::string& JointName(int j) const override { return mRig.joints[j].name; }
   int JointParent(int j) const override { return mRig.joints[j].parent; }
   // The joint's posed matrix in this node's mesh space (after the unit-box
   // fit), column-major; false when the joint does not exist.
   bool JointMatrix(int j, float out[16]) override;
   RigPose& Pose() override { return pose; }

   // Imported files arrive at wildly different scales - millimetres, metres,
   // whatever the authoring tool used. Fitting to a unit box on load means a
   // model always shows up framed rather than invisible or filling the scene.
   bool normalizeScale = true;
   bool recenter = true;
   // Normals worked out again so faces meeting at this many degrees or less shade round; 0 keeps the file's own.
   float smoothAngle = 0.0f;
   // STEP only: how finely round faces are cut, 1 (coarse) to 5.
   int stepDetail = 3;
   // glTF only: every object of the file is a part of its own, in all its materials.
   bool keepParts = false;

   ModelParts::Slot parts[ModelParts::kSlots];
   // Every part moves away from the middle of the model by this many times its distance from it.
   float explode = 0.0f;
   int explodeAxis = 0;   // 0 every way, 1..3 along x, y, z only

   float posX = 0.0f, posY = 0.0f, posZ = 0.0f;
   float rotX = 0.0f, rotY = 0.0f, rotZ = 0.0f;
   float uniformScale = 1.0f;
   float spinY = 0.0f;
   // Point clouds only: each point's sprite half-size, in the fitted model's
   // units (a unit box when "fit to unit size" is on).
   float pointSize = 0.005f;

   // Rig (skinned / morphing glTF only). clip 0 is the rest pose, 1..n the
   // file's animations. Sync 0 runs the clip in transport seconds times
   // speed; sync 1 fits one loop of the clip to clipBeats beats. Phase (0-1
   // of the clip) is added on top, so modulating it scrubs.
   // Which of a glTF's materials this node shows (one part per material).
   int part = 0;
   int PartCount() const { return mPartCount; }
   int clip = 0;
   float clipSpeed = 1.0f;
   float clipPhase = 0.0f;
   int clipSync = 0;
   float clipBeats = 4.0f;
   float morph[kMaxMorphs] = {};
   // Pose mode's 16 joint turns and the IK goal (RigPose.h).
   RigPose pose;

   float color[3] = { 0.82f, 0.83f, 0.86f };
   float metallic = 0.1f;
   float roughness = 0.45f;
   float opacity = 1.0f;
   int shading = 0;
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

   void VisitParams(ParamVisitor& v) override
   {
      v.Text("path", mPath);
      v.Int("part", part);
      v.Bool("normalize", normalizeScale); v.Bool("recenter", recenter);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ);
      v.Float("rotX", rotX); v.Float("rotY", rotY); v.Float("rotZ", rotZ);
      v.Float("scale", uniformScale); v.Float("spin", spinY);
      v.Float("pointSize", pointSize);
      v.Int("clip", clip); v.Float("clipSpeed", clipSpeed); v.Float("clipPhase", clipPhase);
      v.Int("clipSync", clipSync); v.Float("clipBeats", clipBeats);
      static const char* const kMorphKeys[kMaxMorphs] = {
         "morph0",  "morph1",  "morph2",  "morph3",  "morph4",  "morph5",  "morph6",  "morph7",
         "morph8",  "morph9",  "morph10", "morph11", "morph12", "morph13", "morph14", "morph15",
         "morph16", "morph17", "morph18", "morph19", "morph20", "morph21", "morph22", "morph23",
         "morph24", "morph25", "morph26", "morph27", "morph28", "morph29", "morph30", "morph31",
         "morph32", "morph33", "morph34", "morph35", "morph36", "morph37", "morph38", "morph39",
         "morph40", "morph41", "morph42", "morph43", "morph44", "morph45", "morph46", "morph47",
         "morph48", "morph49", "morph50", "morph51", "morph52", "morph53", "morph54", "morph55",
         "morph56", "morph57", "morph58", "morph59", "morph60", "morph61", "morph62", "morph63",
      };
      for (int i = 0; i < kMaxMorphs; i++)
         v.Float(kMorphKeys[i], morph[i]);
      pose.Visit(v);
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
      v.Float("smoothAngle", smoothAngle); v.Int("stepDetail", stepDetail); v.Bool("keepParts", keepParts);
      v.Float("explode", explode); v.Int("explodeAxis", explodeAxis);
      static const char* const kPartKeys[ModelParts::kSlots][14] = {
         { "part1", "part1X", "part1Y", "part1Z", "part1RotX", "part1RotY", "part1RotZ", "part1PivotX", "part1PivotY", "part1PivotZ", "part1OwnLook", "part1Color", "part1Metallic", "part1Roughness" },
         { "part2", "part2X", "part2Y", "part2Z", "part2RotX", "part2RotY", "part2RotZ", "part2PivotX", "part2PivotY", "part2PivotZ", "part2OwnLook", "part2Color", "part2Metallic", "part2Roughness" },
         { "part3", "part3X", "part3Y", "part3Z", "part3RotX", "part3RotY", "part3RotZ", "part3PivotX", "part3PivotY", "part3PivotZ", "part3OwnLook", "part3Color", "part3Metallic", "part3Roughness" },
         { "part4", "part4X", "part4Y", "part4Z", "part4RotX", "part4RotY", "part4RotZ", "part4PivotX", "part4PivotY", "part4PivotZ", "part4OwnLook", "part4Color", "part4Metallic", "part4Roughness" },
         { "part5", "part5X", "part5Y", "part5Z", "part5RotX", "part5RotY", "part5RotZ", "part5PivotX", "part5PivotY", "part5PivotZ", "part5OwnLook", "part5Color", "part5Metallic", "part5Roughness" },
         { "part6", "part6X", "part6Y", "part6Z", "part6RotX", "part6RotY", "part6RotZ", "part6PivotX", "part6PivotY", "part6PivotZ", "part6OwnLook", "part6Color", "part6Metallic", "part6Roughness" },
         { "part7", "part7X", "part7Y", "part7Z", "part7RotX", "part7RotY", "part7RotZ", "part7PivotX", "part7PivotY", "part7PivotZ", "part7OwnLook", "part7Color", "part7Metallic", "part7Roughness" },
         { "part8", "part8X", "part8Y", "part8Z", "part8RotX", "part8RotY", "part8RotZ", "part8PivotX", "part8PivotY", "part8PivotZ", "part8OwnLook", "part8Color", "part8Metallic", "part8Roughness" },
         { "part9", "part9X", "part9Y", "part9Z", "part9RotX", "part9RotY", "part9RotZ", "part9PivotX", "part9PivotY", "part9PivotZ", "part9OwnLook", "part9Color", "part9Metallic", "part9Roughness" },
         { "part10", "part10X", "part10Y", "part10Z", "part10RotX", "part10RotY", "part10RotZ", "part10PivotX", "part10PivotY", "part10PivotZ", "part10OwnLook", "part10Color", "part10Metallic", "part10Roughness" },
         { "part11", "part11X", "part11Y", "part11Z", "part11RotX", "part11RotY", "part11RotZ", "part11PivotX", "part11PivotY", "part11PivotZ", "part11OwnLook", "part11Color", "part11Metallic", "part11Roughness" },
         { "part12", "part12X", "part12Y", "part12Z", "part12RotX", "part12RotY", "part12RotZ", "part12PivotX", "part12PivotY", "part12PivotZ", "part12OwnLook", "part12Color", "part12Metallic", "part12Roughness" },
      };
      for (int i = 0; i < ModelParts::kSlots; i++)
      {
         ModelParts::Slot& s = parts[i];
         const char* const* k = kPartKeys[i];
         v.Text(k[0], s.name);
         for (int a = 0; a < 3; a++)
         {
            v.Float(k[1 + a], s.move[a]); v.Float(k[4 + a], s.turn[a]); v.Float(k[7 + a], s.pivot[a]);
         }
         v.Bool(k[10], s.dress); v.Color(k[11], s.color); v.Float(k[12], s.metallic); v.Float(k[13], s.roughness);
      }
   }

   // Reloads from whatever path a patch restored. Called after loading.
   void ReloadFromPath()
   {
      if (!mPath.empty())
      {
         const std::string p = mPath;
         Load(p);
      }
   }

private:
   void Normalize();
   // Parts mode: takes the pieces Load gathered, makes one source of each and fits them all as one.
   void FinishParts();
   // Parts mode: mMesh is every part as it stands now, made only when another node asks for it.
   void BakeParts();
   std::vector<std::unique_ptr<ModelParts::Part>> mParts;
   std::vector<std::string> mPartNames;
   size_t mPartTriangles = 0;
   float mPartsCentre[3] = { 0, 0, 0 };
   std::vector<float> mPartKey;
   std::string mPartKeyNames;
   unsigned long long mPartsMoved = 0, mPartsBaked = ~0ull;
   bool mIsStep = false, mIsGltf = false;
   float mLoadedSmooth = 0.0f;
   int mLoadedDetail = 3;
   bool mLoadedKeep = false;

   // Re-poses the mesh when the clip, its sampled time or a morph weight
   // moved since the last pose; cheap when nothing did.
   void UpdatePose();
   void ApplyFit(std::vector<Vertex>& out, const std::vector<Platform::ModelVertex>& src) const;

   // Writes pointSize into every point's scale when it changed since the
   // last call, moving the point revision.
   void ApplyPointSize();

   Mesh mMesh;
   // Rest vertices plus joints, weights, clips and morphs; empty for a
   // static model. Images are not kept here.
   GltfImport::GltfDecodePackage mRig;
   float mFitCentre[3] = { 0, 0, 0 };
   float mFitScale = 1.0f;
   int mLoadedPart = 0, mPartCount = 1;
   // A multi-part file fits all its parts as one, so they stay lined up.
   bool mHasFileBounds = false;
   float mFileLo[3] = { 0, 0, 0 }, mFileHi[3] = { 0, 0, 0 };
   std::vector<float> mPoseKey;
   std::vector<float> mJointWorld;    // 16 per joint, mesh space, after the fit
   float mPosedTime = 0.0f;
   unsigned long long mMeshRevision = 0;
   bool mIsPoints = false;
   std::vector<Particle> mPoints;
   unsigned long long mPointRevision = 0;
   float mAppliedPointSize = -1.0f;
   GpuPointsGL::Target mGpuTarget;
   GpuPoints mGpuPoints;
   unsigned long long mGpuUploadedRevision = 0;
   bool mGpuValid = false;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   std::string mPath;
   std::string mStatus = "no model loaded";

   ImageCable mTextureInput;
   GLUtil::Fbo mPreview;
   int mLastCookFrame = -1;
};
