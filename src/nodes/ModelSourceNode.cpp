#include "ColorSpace.h"
#include "ModelSourceNode.h"

#include "gl3.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "AssetCache.h"
#include "GltfImport.h"
#include "MeshShading.h"
#include "Platform.h"
#include "platform/AppPaths.h"
#include "PlyPoints.h"
#include "Skinning.h"
#include "StepImport.h"
#include "Transport.h"

namespace
{
   // Case-insensitive joint name matcher for auto-populating RigPose slots on load.
   // Prefers an exact match, then falls back to a substring match (avoiding *_end
   // leaf markers when a primary joint exists).
   int FindRigJoint(const std::vector<GltfImport::GltfJoint>& joints, const char* const* patterns, int patternCount)
   {
      auto toLower = [](const std::string& s) {
         std::string out = s;
         for (char& c : out)
            c = (char)std::tolower((unsigned char)c);
         return out;
      };
      auto endsWithEnd = [](const std::string& lower) {
         return lower.size() >= 4 &&
                (lower.compare(lower.size() - 4, 4, "_end") == 0 ||
                 lower.compare(lower.size() - 4, 4, ".end") == 0);
      };

      int substringMatch = -1;
      int fallbackEndMatch = -1;
      for (int j = 0; j < (int)joints.size(); j++)
      {
         const std::string lower = toLower(joints[j].name);
         for (int p = 0; p < patternCount; p++)
         {
            if (lower == patterns[p])
               return j;
            if (lower.find(patterns[p]) != std::string::npos)
            {
               if (!endsWithEnd(lower))
               {
                  if (substringMatch < 0)
                     substringMatch = j;
               }
               else if (fallbackEndMatch < 0)
               {
                  fallbackEndMatch = j;
               }
            }
         }
      }
      return substringMatch >= 0 ? substringMatch : fallbackEndMatch;
   }

   void AutoPopulateHeadPoseSlots(RigPose& pose, const std::vector<GltfImport::GltfJoint>& joints)
   {
      if (joints.empty())
         return;
      static const char* const kHead[] = { "head" };
      static const char* const kNeck[] = { "neck" };
      static const char* const kJaw[] = { "jaw" };
      static const char* const kLeftEye[] = { "lefteye", "eye_l", "left_eye", "eye.l" };
      static const char* const kRightEye[] = { "righteye", "eye_r", "right_eye", "eye.r" };
      struct SlotGroup { const char* const* patterns; int count; };
      const SlotGroup groups[] = {
         { kHead, 1 },
         { kNeck, 1 },
         { kJaw, 1 },
         { kLeftEye, 4 },
         { kRightEye, 4 },
      };
      for (const SlotGroup& g : groups)
      {
         const int j = FindRigJoint(joints, g.patterns, g.count);
         if (j >= 0)
            pose.Slot(j, true);
      }
   }

   struct RawModelData
   {
      std::vector<Platform::ModelVertex> vertices;
      std::vector<unsigned int> indices;
   };

   // Shared across every ModelSourceNode respawn in the process - see
   // AssetCache.h. Caches the raw decoded vertex/index buffers, before
   // per-node Normalize() runs, so two nodes pointed at the same file (or
   // one node respawned by undo/redo) don't re-run Platform::LoadModel.
   AssetCache<RawModelData>& GetModelDecodeCache()
   {
      static AssetCache<RawModelData> cache(512ull * 1024 * 1024);
      return cache;
   }

   // The same for .ply point clouds, before Normalize().
   AssetCache<PlyPoints::Cloud>& GetPointDecodeCache()
   {
      static AssetCache<PlyPoints::Cloud> cache(512ull * 1024 * 1024);
      return cache;
   }
}

ModelSourceNode::~ModelSourceNode()
{
   GLUtil::DestroyFbo(mPreview);
   GpuPointsGL::DestroyTarget(mGpuTarget);
}

namespace
{
   // Case-insensitive, no bundled extension-utility shared with main.cpp's
   // kModelExt/kGltfExt (that lives at the drop-handler layer, not the node
   // layer), so this is its own tiny check.
   bool HasLowerExtension(const std::string& path, const char* ext)
   {
      const size_t dot = path.find_last_of('.');
      if (dot == std::string::npos)
         return false;
      std::string got = path.substr(dot + 1);
      for (char& c : got) c = (char)std::tolower((unsigned char)c);
      return got == ext;
   }
}

bool ModelSourceNode::Load(const std::string& path)
{
   const bool isGltf = HasLowerExtension(path, "gltf") || HasLowerExtension(path, "glb");
   const bool isStep = HasLowerExtension(path, "stp") || HasLowerExtension(path, "step");
   stepDetail = std::clamp(stepDetail, 1, 5);
   std::vector<std::unique_ptr<ModelParts::Part>> pieces;
   auto addPiece = [&](const std::string& name)
   {
      pieces.push_back(std::make_unique<ModelParts::Part>());
      pieces.back()->owner = this;
      pieces.back()->name = name.empty() ? "part" : name;
      return pieces.back().get();
   };
   auto copyVertex = [](const Platform::ModelVertex& s)
   {
      Vertex v;
      v.px = s.px; v.py = s.py; v.pz = s.pz;
      v.nx = s.nx; v.ny = s.ny; v.nz = s.nz;
      v.u = s.u; v.v = s.v;
      return v;
   };

   std::string note;
   // A face-less .ply is a point cloud. A .ply with faces, or one this reader
   // skips, goes on to the mesh path below as before.
   const PlyPoints::Cloud* cloud = nullptr;
   PlyPoints::Cloud readCloud;
   std::string plyError;
   if (HasLowerExtension(path, "ply") && GetModelDecodeCache().Get(path) == nullptr)
   {
      auto& pointCache = GetPointDecodeCache();
      if (const PlyPoints::Cloud* hit = pointCache.Get(path))
         cloud = hit;
      else if (PlyPoints::Read(path, readCloud, plyError) == PlyPoints::Kind::kPoints)
      {
         pointCache.Put(path, readCloud, readCloud.points.size() * sizeof(Particle));
         cloud = &readCloud;
      }
   }

   if (cloud != nullptr)
   {
      if (cloud->points.empty())
      {
         mStatus = "PLY has no points";
         return false;
      }
      mMesh = Mesh();
      mPoints = cloud->points;
      mIsPoints = true;
      if (!cloud->hasColor)
         note += " (no colour)";
   }
   else if (isStep)
   {
      std::string error;
      const StepImport::File* file = StepImport::ReadCached(path, stepDetail, error);
      if (file == nullptr)
      {
         mStatus = error.empty() ? "could not read the STEP file" : error;
         return false;
      }
      for (const StepImport::Part& src : file->parts)
      {
         ModelParts::Part* p = addPiece(src.name);
         p->mesh.vertices.reserve(src.vertices.size());
         for (const Platform::ModelVertex& v : src.vertices)
            p->mesh.vertices.push_back(copyVertex(v));
         p->mesh.indices = src.indices;
         p->mesh.vertexColor.reserve(src.vertexColor.size());
         for (const float c : src.vertexColor)
            p->mesh.vertexColor.push_back(ColorSpace::SrgbToLinear(c));
         p->hasLook = src.hasColor;
         std::copy(src.color, src.color + 3, p->color);
         p->opacity = src.opacity;
      }
      char text[160];
      snprintf(text, sizeof(text), ", %d %s, %.4g x %.4g x %.4g mm", (int)file->parts.size(), file->parts.size() == 1 ? "part" : "parts",
               file->size[0], file->size[1], file->size[2]);
      note = text;
      if (!file->unit.empty() && file->unit != "mm")
         note += " (drawn in " + file->unit + ")";
      if (file->badFaces > 0)
         note += " (" + std::to_string(file->badFaces) + " of " + std::to_string(file->faces) + " faces could not be read)";
   }
   else if (isGltf && keepParts)
   {
      std::string error;
      const GltfImport::GltfDecodePackage* file = GltfImport::DecodeCached(path, error);
      if (file == nullptr)
      {
         mStatus = error.empty() ? "could not load glTF model" : error;
         return false;
      }
      for (int n = 0; n < file->PartCount(); n++)
      {
         const GltfImport::GltfDecodePackage* pkg = file->Part(n);
         std::vector<Platform::ModelVertex> rest;
         if (!pkg->joints.empty())
            Skinning::Evaluate(*pkg, -1, 0.0f, {}, rest);
         const std::vector<Platform::ModelVertex>& all = rest.size() == pkg->vertices.size() ? rest : pkg->vertices;
         for (const auto& piece : pkg->pieces)
         {
            ModelParts::Part* p = addPiece(piece.name);
            p->mesh.vertices.reserve(piece.vertexCount);
            for (size_t i = 0; i < piece.vertexCount; i++)
               p->mesh.vertices.push_back(copyVertex(all[piece.firstVertex + i]));
            p->mesh.indices.reserve(piece.indexCount);
            for (size_t i = 0; i < piece.indexCount; i++)
               p->mesh.indices.push_back(pkg->indices[piece.firstIndex + i] - (unsigned int)piece.firstVertex);
            p->hasLook = true;
            for (int k = 0; k < 3; k++)
               p->color[k] = ColorSpace::LinearToSrgb(pkg->baseColor[k]);
            p->opacity = pkg->baseColor[3];
            p->metallic = pkg->metallicFactor;
            p->roughness = pkg->roughnessFactor;
         }
      }
      note = ", " + std::to_string(pieces.size()) + (pieces.size() == 1 ? " part" : " parts");
      if (!file->joints.empty() || !file->morphDeltas.empty())
         note += " (rig not used with keep parts)";
   }
   else if (isGltf)
   {
      std::string error;
      const GltfImport::GltfDecodePackage* file = GltfImport::DecodeCached(path, error);
      if (file == nullptr)
      {
         mStatus = error.empty() ? "could not load glTF model" : error;
         return false;
      }
      mPartCount = file->PartCount();
      part = std::clamp(part, 0, mPartCount - 1);
      const GltfImport::GltfDecodePackage* pkg = file->Part(part);
      mHasFileBounds = mPartCount > 1;
      if (mHasFileBounds)
      {
         for (int k = 0; k < 3; k++) { mFileLo[k] = 1e30f; mFileHi[k] = -1e30f; }
         for (int n = 0; n < mPartCount; n++)
         {
            const GltfImport::GltfDecodePackage* p = file->Part(n);
            std::vector<Platform::ModelVertex> rest;
            if (!p->joints.empty())
               Skinning::Evaluate(*p, -1, 0.0f, {}, rest);
            for (const Platform::ModelVertex& v : rest.empty() ? p->vertices : rest)
            {
               const float q[3] = { v.px, v.py, v.pz };
               for (int k = 0; k < 3; k++)
                  if (std::isfinite(q[k]))
                  {
                     mFileLo[k] = std::min(mFileLo[k], q[k]);
                     mFileHi[k] = std::max(mFileHi[k], q[k]);
                  }
            }
         }
      }

      mMesh.vertices.clear();
      mMesh.indices = pkg->indices;
      mMesh.vertices.reserve(pkg->vertices.size());
      for (const Platform::ModelVertex& src : pkg->vertices)
      {
         Vertex v;
         v.px = src.px; v.py = src.py; v.pz = src.pz;
         v.nx = src.nx; v.ny = src.ny; v.nz = src.nz;
         v.u = src.u; v.v = src.v;
         mMesh.vertices.push_back(v);
      }

      mRig = GltfImport::GltfDecodePackage();
      if (Skinning::HasRig(*pkg))
      {
         mRig.vertices = pkg->vertices;
         mRig.skinJoints = pkg->skinJoints;
         mRig.skinWeights = pkg->skinWeights;
         mRig.joints = pkg->joints;
         mRig.clips = pkg->clips;
         mRig.morphNames = pkg->morphNames;
         mRig.morphDeltas = pkg->morphDeltas;
         mRig.morphDefaults = pkg->morphDefaults;
         // A newly picked file starts on its first clip with the file's own
         // morph weights; a patch reopening the same path keeps its values.
         if (path != mPath)
         {
            clip = mRig.clips.empty() ? 0 : 1;
            for (int i = 0; i < kMaxMorphs; i++)
               morph[i] = i < (int)mRig.morphDefaults.size() ? mRig.morphDefaults[i] : 0.0f;
            pose.Clear();
            AutoPopulateHeadPoseSlots(pose, mRig.joints);
         }
         std::string rig;
         if (!mRig.joints.empty())
            rig = std::to_string(mRig.joints.size()) + " joints, " + std::to_string(mRig.clips.size()) + " clips";
         if (!mRig.morphDeltas.empty())
            rig += (rig.empty() ? "" : ", ") + std::to_string(mRig.morphDeltas.size()) +
                   (mRig.morphDeltas.size() == 1 ? " morph" : " morphs");
         note += " (" + rig + ")";
      }

      if (mPartCount > 1)
         note += " (" + pkg->materialName + ", part " + std::to_string(part + 1) + " of " + std::to_string(mPartCount) + ")";
      if (pkg->hadMultipleUVSets)
         note += " (TEXCOORD_0 only)";
   }
   else
   {
      auto& cache = GetModelDecodeCache();
      const RawModelData* cached = nullptr;
      RawModelData decoded;
      if (const RawModelData* hit = cache.Get(path))
      {
         cached = hit;
      }
      else
      {
         std::string error;
         if (!Platform::LoadModel(path, decoded.vertices, decoded.indices, error))
         {
            if (error.empty())
               error = plyError;
            mStatus = error.empty() ? "could not load model" : error;
            return false;
         }
         const size_t bytes = decoded.vertices.size() * sizeof(Platform::ModelVertex) +
                               decoded.indices.size() * sizeof(unsigned int);
         cache.Put(path, decoded, bytes);
         cached = &decoded;
      }

      mMesh.vertices.clear();
      mMesh.indices = cached->indices;
      mMesh.vertices.reserve(cached->vertices.size());
      for (const Platform::ModelVertex& src : cached->vertices)
      {
         Vertex v;
         v.px = src.px; v.py = src.py; v.pz = src.pz;
         v.nx = src.nx; v.ny = src.ny; v.nz = src.nz;
         v.u = src.u; v.v = src.v;
         mMesh.vertices.push_back(v);
      }
   }

   mParts = std::move(pieces);
   mIsStep = isStep && cloud == nullptr;
   mIsGltf = isGltf;
   if (!isGltf || cloud != nullptr || !mParts.empty())
   {
      mRig = GltfImport::GltfDecodePackage();
      mHasFileBounds = false;
      mPartCount = 1;
   }
   mLoadedPart = part;
   if (cloud == nullptr)
   {
      mIsPoints = false;
      mPoints.clear();
   }
   // A skin draws its rest pose, not the raw bind vertices (a skeleton with
   // its own scale or turn moves them), so the fit is taken from that.
   if (!mRig.joints.empty() && mRig.vertices.size() == mMesh.vertices.size())
   {
      std::vector<Platform::ModelVertex> rest;
      Skinning::Evaluate(mRig, -1, 0.0f, {}, rest);
      for (size_t i = 0; i < rest.size(); i++)
      {
         Vertex& v = mMesh.vertices[i];
         v.px = rest[i].px; v.py = rest[i].py; v.pz = rest[i].pz;
         v.nx = rest[i].nx; v.ny = rest[i].ny; v.nz = rest[i].nz;
      }
   }
   if (!mParts.empty())
      FinishParts();
   else if (smoothAngle > 0.0f && mRig.vertices.empty()) // a rig poses the file's own corners
      MeshShading::SmoothByAngle(mMesh, smoothAngle);
   if (mParts.empty())
      Normalize();
   mLoadedSmooth = smoothAngle;
   mLoadedDetail = stepDetail;
   mLoadedKeep = keepParts;
   mPath = path;
   mMeshRevision = NextMeshRevision();
   mPoseKey.clear();
   mPosedTime = 0.0f;
   mAppliedPointSize = -1.0f; // ApplyPointSize writes the scales and moves the point revision

   const std::string name = AppPaths::FsPath(path).filename().u8string();
   if (mIsPoints)
      mStatus = name + " - " + std::to_string(mPoints.size()) + " points" + note;
   else
      mStatus = name + " - " + std::to_string(TriangleCount()) + " triangles" + note;
   return true;
}

void ModelSourceNode::FinishParts()
{
   // A file with more parts than this has its smallest joined into one. Kept well under Render3DNode::kMaxDraw on
   // purpose: every part is its own draw, and saved patches move and colour parts by name and number, so another
   // number here would change how they open.
   constexpr size_t kMost = 224;
   if (mParts.size() > kMost)
   {
      std::vector<size_t> order(mParts.size());
      for (size_t i = 0; i < order.size(); i++)
         order[i] = i;
      auto size = [&](size_t i)
      {
         float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
         for (const Vertex& v : mParts[i]->mesh.vertices)
         {
            const float q[3] = { v.px, v.py, v.pz };
            for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], q[k]); hi[k] = std::max(hi[k], q[k]); }
         }
         return std::max(hi[0] - lo[0], std::max(hi[1] - lo[1], hi[2] - lo[2]));
      };
      std::vector<float> sizes(order.size());
      for (size_t i = 0; i < order.size(); i++)
         sizes[i] = size(i);
      std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return sizes[a] > sizes[b]; });
      std::vector<char> keep(order.size(), 0);
      for (size_t i = 0; i < kMost - 1; i++)
         keep[order[i]] = 1;
      auto rest = std::make_unique<ModelParts::Part>();
      rest->owner = this;
      rest->name = "small parts";
      std::vector<std::unique_ptr<ModelParts::Part>> kept;
      for (size_t i = 0; i < mParts.size(); i++)
      {
         if (keep[i]) { kept.push_back(std::move(mParts[i])); continue; }
         const ModelParts::Part& p = *mParts[i];
         const unsigned int base = (unsigned int)rest->mesh.vertices.size();
         rest->mesh.vertices.insert(rest->mesh.vertices.end(), p.mesh.vertices.begin(), p.mesh.vertices.end());
         for (const unsigned int k : p.mesh.indices)
            rest->mesh.indices.push_back(base + k);
         const Material m = p.GetMaterialOfFile(GetMaterial());
         for (size_t v = 0; v < p.mesh.vertices.size(); v++)
            for (int k = 0; k < 3; k++)
               rest->mesh.vertexColor.push_back(p.mesh.HasVertexColor() ? p.mesh.vertexColor[v * 3 + k] : ColorSpace::SrgbToLinear(m.color[k]));
      }
      kept.push_back(std::move(rest));
      mParts = std::move(kept);
   }

   // The fit, over all the parts at once, so they stay lined up.
   float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
   mPartTriangles = 0;
   for (auto& p : mParts)
   {
      mPartTriangles += p->mesh.indices.size() / 3;
      for (const Vertex& v : p->mesh.vertices)
      {
         const float q[3] = { v.px, v.py, v.pz };
         for (int k = 0; k < 3; k++)
            if (std::isfinite(q[k])) { lo[k] = std::min(lo[k], q[k]); hi[k] = std::max(hi[k], q[k]); }
      }
   }
   const float extent = std::max(hi[0] - lo[0], std::max(hi[1] - lo[1], hi[2] - lo[2]));
   mFitScale = (normalizeScale && extent > 1e-6f) ? 1.0f / extent : 1.0f;
   for (int k = 0; k < 3; k++)
   {
      const float centre = extent >= 0.0f ? (lo[k] + hi[k]) * 0.5f : 0.0f;
      mFitCentre[k] = recenter ? centre : 0.0f;
      mPartsCentre[k] = (centre - mFitCentre[k]) * mFitScale;
   }

   mPartNames.clear();
   std::vector<std::array<float, 6>> box; // per name
   std::vector<size_t> which(mParts.size());
   for (size_t i = 0; i < mParts.size(); i++)
   {
      ModelParts::Part& p = *mParts[i];
      which[i] = std::find(mPartNames.begin(), mPartNames.end(), p.name) - mPartNames.begin();
      if (which[i] == mPartNames.size())
      {
         mPartNames.push_back(p.name);
         box.push_back({ 1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f });
      }
      std::array<float, 6>& b = box[which[i]];
      for (Vertex& v : p.mesh.vertices)
      {
         float* q[3] = { &v.px, &v.py, &v.pz };
         for (int k = 0; k < 3; k++)
         {
            *q[k] = (*q[k] - mFitCentre[k]) * mFitScale;
            if (std::isfinite(*q[k])) { b[k] = std::min(b[k], *q[k]); b[3 + k] = std::max(b[3 + k], *q[k]); }
         }
      }
      if (smoothAngle > 0.0f)
         MeshShading::SmoothByAngle(p.mesh, smoothAngle);
      p.revision = NextMeshRevision();
   }
   for (size_t i = 0; i < mParts.size(); i++)
      for (int k = 0; k < 3; k++)
         mParts[i]->centre[k] = box[which[i]][k] <= box[which[i]][3 + k] ? (box[which[i]][k] + box[which[i]][3 + k]) * 0.5f : 0.0f;

   mMesh = Mesh();
   mPartKey.clear();
   mPartKeyNames.clear();
   mPartsBaked = ~0ull;
}

void ModelSourceNode::SyncParts()
{
   if (mParts.empty())
      return;
   std::vector<float> key;
   key.reserve(2 + ModelParts::kSlots * 14);
   std::string names;
   key.push_back(explode);
   key.push_back((float)explodeAxis);
   for (const ModelParts::Slot& s : parts)
   {
      names += s.name;
      names += '\n';
      if (s.name.empty())
         continue;
      key.insert(key.end(), s.move, s.move + 3);
      key.insert(key.end(), s.turn, s.turn + 3);
      key.insert(key.end(), s.pivot, s.pivot + 3);
      key.push_back(s.dress ? 1.0f : 0.0f);
      key.insert(key.end(), s.color, s.color + 3); // the baked copy holds them
   }
   if (key == mPartKey && names == mPartKeyNames)
      return;
   mPartKey.swap(key);
   mPartKeyNames.swap(names);
   mPartsMoved++;

   const float d2r = 3.14159265f / 180.0f;
   for (auto& p : mParts)
   {
      p->slot = nullptr;
      for (const ModelParts::Slot& s : parts)
         if (!s.name.empty() && ModelParts::NameFits(s.name, p->name)) { p->slot = &s; break; }
      float go[3];
      for (int k = 0; k < 3; k++)
         go[k] = explodeAxis == 0 || explodeAxis == k + 1 ? (p->centre[k] - mPartsCentre[k]) * explode : 0.0f;
      p->pose = Mat4::Identity();
      if (const ModelParts::Slot* s = p->slot)
      {
         const float c[3] = { p->centre[0] + s->pivot[0], p->centre[1] + s->pivot[1], p->centre[2] + s->pivot[2] };
         if (s->turn[0] != 0.0f || s->turn[1] != 0.0f || s->turn[2] != 0.0f)
         {
            Mat4 m = Mat4::Translation(-c[0], -c[1], -c[2]);
            m = Mat4::Multiply(Mat4::RotationZ(s->turn[2] * d2r), m);
            m = Mat4::Multiply(Mat4::RotationY(s->turn[1] * d2r), m);
            m = Mat4::Multiply(Mat4::RotationX(s->turn[0] * d2r), m);
            p->pose = Mat4::Multiply(Mat4::Translation(c[0], c[1], c[2]), m);
         }
         for (int k = 0; k < 3; k++)
            go[k] += s->move[k];
      }
      p->pose = Mat4::Multiply(Mat4::Translation(go[0], go[1], go[2]), p->pose);
   }
}

void ModelSourceNode::BakeParts()
{
   if (mParts.empty())
      return;
   SyncParts();
   if (mPartsBaked == mPartsMoved)
      return;
   mPartsBaked = mPartsMoved;
   mMesh = Mesh();
   bool tint = false;
   for (auto& p : mParts)
      tint = tint || p->hasLook || p->mesh.HasVertexColor() || (p->slot != nullptr && p->slot->dress);
   for (auto& p : mParts)
   {
      const Mesh& m = p->GetMesh();
      const Material look = p->GetMaterial();
      const unsigned int base = (unsigned int)mMesh.vertices.size();
      const float* q = p->pose.m;
      for (size_t i = 0; i < m.vertices.size(); i++)
      {
         Vertex v = m.vertices[i];
         const float a[3] = { v.px, v.py, v.pz }, n[3] = { v.nx, v.ny, v.nz };
         v.px = q[0] * a[0] + q[4] * a[1] + q[8] * a[2] + q[12];
         v.py = q[1] * a[0] + q[5] * a[1] + q[9] * a[2] + q[13];
         v.pz = q[2] * a[0] + q[6] * a[1] + q[10] * a[2] + q[14];
         v.nx = q[0] * n[0] + q[4] * n[1] + q[8] * n[2]; // a pose only turns and moves
         v.ny = q[1] * n[0] + q[5] * n[1] + q[9] * n[2];
         v.nz = q[2] * n[0] + q[6] * n[1] + q[10] * n[2];
         mMesh.vertices.push_back(v);
         if (tint)
            for (int k = 0; k < 3; k++)
               mMesh.vertexColor.push_back(m.HasVertexColor() ? m.vertexColor[i * 3 + k] : ColorSpace::SrgbToLinear(look.color[k]));
      }
      for (const unsigned int k : m.indices)
         mMesh.indices.push_back(base + k);
   }
   mMeshRevision = NextMeshRevision();
}

void ModelSourceNode::Normalize()
{
   if (mMesh.vertices.empty() && mPoints.empty())
      return;

   float lo[3] = { 1e30f, 1e30f, 1e30f };
   float hi[3] = { -1e30f, -1e30f, -1e30f };
   auto grow = [&](float x, float y, float z)
   {
      const float p[3] = { x, y, z };
      for (int k = 0; k < 3; k++)
      {
         // A single NaN would poison the bounds and collapse the whole model,
         // so non-finite vertices are left out of the fit.
         if (!std::isfinite(p[k]))
            continue;
         lo[k] = std::min(lo[k], p[k]);
         hi[k] = std::max(hi[k], p[k]);
      }
   };
   if (mHasFileBounds)
   {
      grow(mFileLo[0], mFileLo[1], mFileLo[2]);
      grow(mFileHi[0], mFileHi[1], mFileHi[2]);
   }
   else
   {
      for (const Vertex& v : mMesh.vertices)
         grow(v.px, v.py, v.pz);
      for (const Particle& p : mPoints)
         grow(p.px, p.py, p.pz);
   }

   const float centre[3] = { (lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f };
   const float extent = std::max(hi[0] - lo[0], std::max(hi[1] - lo[1], hi[2] - lo[2]));
   // Matched to the primitives, which all sit inside a unit box, so an imported
   // model lands at a comparable size to a Cube rather than dwarfing it.
   const float scale = (normalizeScale && extent > 1e-6f) ? (1.0f / extent) : 1.0f;
   mFitScale = scale;
   for (int k = 0; k < 3; k++)
      mFitCentre[k] = recenter ? centre[k] : 0.0f;

   for (Vertex& v : mMesh.vertices)
   {
      if (recenter)
      {
         v.px -= centre[0];
         v.py -= centre[1];
         v.pz -= centre[2];
      }
      v.px *= scale;
      v.py *= scale;
      v.pz *= scale;
   }
   for (Particle& p : mPoints)
   {
      if (recenter)
      {
         p.px -= centre[0];
         p.py -= centre[1];
         p.pz -= centre[2];
      }
      p.px *= scale;
      p.py *= scale;
      p.pz *= scale;
   }
}

void ModelSourceNode::ApplyPointSize()
{
   const float size = std::max(0.0f, pointSize);
   if (size == mAppliedPointSize)
      return;
   mAppliedPointSize = size;
   for (Particle& p : mPoints)
      p.scale = size;
   mPointRevision = NextMeshRevision();
}

const std::vector<Particle>* ModelSourceNode::GetPointCloud()
{
   if (bypassed || !mIsPoints)
      return nullptr;
   ApplyPointSize();
   return &mPoints;
}

unsigned long long ModelSourceNode::PointCloudRevision()
{
   if (bypassed || !mIsPoints)
      return 0;
   ApplyPointSize();
   return mPointRevision;
}

const GpuPoints* ModelSourceNode::GetGpuPoints()
{
   if (bypassed || !mIsPoints || !GpuPointsGL::Enabled())
      return nullptr;
   ApplyPointSize();
   if (mGpuUploadedRevision != mPointRevision)
   {
      mGpuUploadedRevision = mPointRevision;
      mGpuValid = GpuPointsGL::Upload(mGpuTarget, mGpuPoints, mPoints, PointBaseSize(), "Model3D_GpuPoints");
      mGpuPoints.revision = mPointRevision;
   }
   return mGpuValid ? &mGpuPoints : nullptr;
}

Mat4 ModelSourceNode::GetModelMatrix() const
{
   const float spin = spinY * (float)Transport::Instance().Beats();
   Mat4 m = Mat4::Scale(uniformScale, uniformScale, uniformScale);
   m = Mat4::Multiply(Mat4::RotationZ(rotZ), m);
   m = Mat4::Multiply(Mat4::RotationY(rotY + spin), m);
   m = Mat4::Multiply(Mat4::RotationX(rotX), m);
   m = Mat4::Multiply(Mat4::Translation(posX, posY, posZ), m);
   return m;
}

Material ModelSourceNode::GetMaterial() const
{
   Material m;
   m.color[0] = color[0]; m.color[1] = color[1]; m.color[2] = color[2];
   m.metallic = metallic;
   m.roughness = roughness;
   m.opacity = opacity;
   m.shading = shading;
   m.emissionColor[0] = emissionColor[0];
   m.emissionColor[1] = emissionColor[1];
   m.emissionColor[2] = emissionColor[2];
   m.emission = emission;
   m.ior = ior;
   m.transmission = transmission;
   m.transmissionRoughness = transmissionRoughness;
   m.specular = specular;
   m.clearcoat = clearcoat;
   m.clearcoatRoughness = clearcoatRoughness;
   m.subsurface = subsurface;
   m.subsurfaceColor[0] = subsurfaceColor[0];
   m.subsurfaceColor[1] = subsurfaceColor[1];
   m.subsurfaceColor[2] = subsurfaceColor[2];
   m.subsurfaceRadius = subsurfaceRadius;
   return m;
}

unsigned long long ModelSourceNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int ModelSourceNode::GetSurfaceTexture()
{
   return mTextureInput.Texture();
}

unsigned int ModelSourceNode::GetOutputTexture()
{
   return GLUtil::FboTexture(mPreview);
}

void ModelSourceNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   if (mTextureInput.IsConnected())
      mTextureInput.Pull(frameId);
   const bool stale = part != mLoadedPart || smoothAngle != mLoadedSmooth || (mIsStep && stepDetail != mLoadedDetail) ||
                      (mIsGltf && keepParts != mLoadedKeep);
   if (stale && !mPath.empty())
   {
      const std::string p = mPath;
      Load(p);
   }

   UpdatePose();
}

std::vector<std::string> ModelSourceNode::ClipNames() const
{
   std::vector<std::string> names{ "rest pose" };
   for (const GltfImport::GltfClip& c : mRig.clips)
      names.push_back(c.name);
   return names;
}

void ModelSourceNode::ApplyFit(std::vector<Vertex>& out, const std::vector<Platform::ModelVertex>& src) const
{
   out.resize(src.size());
   for (size_t i = 0; i < src.size(); i++)
   {
      Vertex& v = out[i];
      v.px = (src[i].px - mFitCentre[0]) * mFitScale;
      v.py = (src[i].py - mFitCentre[1]) * mFitScale;
      v.pz = (src[i].pz - mFitCentre[2]) * mFitScale;
      v.nx = src[i].nx; v.ny = src[i].ny; v.nz = src[i].nz;
      v.u = src[i].u; v.v = src[i].v;
   }
}

void ModelSourceNode::UpdatePose()
{
   if (!HasRig() || mIsPoints)
      return;

   const int clipIndex = std::clamp(clip, 0, (int)mRig.clips.size()) - 1;
   float time = 0.0f;
   if (clipIndex >= 0)
   {
      const float duration = mRig.clips[clipIndex].duration;
      const Transport& tr = Transport::Instance();
      const double run = clipSync == 1
         ? tr.Beats() / std::max(0.01, (double)clipBeats) * duration
         : tr.Seconds();
      time = (float)std::fmod(run * clipSpeed, duration > 0.0f ? (double)duration : 1.0) + clipPhase * duration;
   }

   std::vector<float> weights(mRig.morphDeltas.size(), 0.0f);
   const int morphCount = std::min<int>(MorphCount(), (int)weights.size());
   for (int i = 0; i < morphCount; i++)
      weights[i] = morph[i];

   std::vector<float> key;
   key.reserve(2 + weights.size() + RigPose::kSlots * 4);
   key.push_back((float)clipIndex);
   key.push_back(time);
   key.insert(key.end(), weights.begin(), weights.end());
   const int jointCount = (int)mRig.joints.size();
   pose.AppendKey(key, jointCount);
   if (key == mPoseKey)
      return;
   mPoseKey = key;
   mPosedTime = time;

   std::vector<float> offsets;
   pose.ApplySlots(offsets, jointCount);
   // Target and pole come in fitted space; the solver works in the file's.
   Skinning::IkGoal goal;
   const bool ik = pose.Goal(jointCount, mFitCentre, mFitScale, goal);
   std::vector<Platform::ModelVertex> posed;
   Skinning::Evaluate(mRig, clipIndex, time, weights, posed, &mJointWorld, offsets.empty() ? nullptr : &offsets,
                      ik ? &goal : nullptr);
   ApplyFit(mMesh.vertices, posed);
   // The fit (move by -centre, then scale) goes onto the joints too.
   for (size_t j = 0; j < mJointWorld.size() / 16; j++)
   {
      float* m = &mJointWorld[j * 16];
      for (int c = 0; c < 3; c++)
         for (int r = 0; r < 3; r++)
            m[c * 4 + r] *= mFitScale;
      for (int r = 0; r < 3; r++)
         m[12 + r] = (m[12 + r] - mFitCentre[r]) * mFitScale;
   }
   mMeshRevision = NextMeshRevision();
}

bool ModelSourceNode::JointMatrix(int j, float out[16])
{
   UpdatePose();
   if (j < 0 || (size_t)(j + 1) * 16 > mJointWorld.size())
      return false;
   std::copy(&mJointWorld[j * 16], &mJointWorld[j * 16] + 16, out);
   return true;
}
