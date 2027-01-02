#include "GeometryOpNodes.h"
#include "Group3DNode.h"

#include "gl3.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <functional>

#include "GLUtil.h"
#include "Transport.h"

namespace
{
   const std::vector<std::string> kOpNames = {
      "Transform", "Array", "Subdivide", "Solidify", "Extrude",
      "Wireframe", "Triangulate", "Normals", "Explode", "Twist",
      "Smooth", "Mirror", "Screw",
      // The last three are deprecated (GeometryOpNode::kOpCount comment) -
      // still named here so a saved index still has a label, just not spawned
      // or offered in the operation dropdown (GeometryOpNode::IsSpawnable).
      "Select", "Delete Selected", "Transform Selected", "Extrude Selected",
      "Delete", "Decimate", "Bevel", "Inset", "UV Project", "Fur"
   };
   const std::vector<std::string> kSourceNames = { "Vertices", "Edges", "Faces" };
   const std::vector<std::string> kWrapModeNames = { "Cylindrical", "Spherical", "Nearest Surface" };
   const Mesh kEmptyMesh;

   float Rand01(float seed, int index)
   {
      const float x = std::sin((seed + 1.0f) * (float)(index + 1) * 12.9898f) * 43758.5453f;
      return x - std::floor(x);
   }

   // FNV-1a over the raw pixel bytes, so DisplacementNode can tell a texture
   // that merely re-read the same as last frame (the common, static case) from
   // one that actually changed (an animated Noise/Voronoi) - see
   // DisplacementNode::CookIfNeeded.
   // Tells whether a read-back texture changed since last frame; the value never leaves memory. Four lanes of
   // eight bytes a step, as a byte at a time costs tens of ms on a 1080p float picture.
   unsigned long long HashFloats(const std::vector<float>& v)
   {
      const auto round = [](unsigned long long h, unsigned long long word) {
         h += word * 14029467366897019727ull;
         return ((h << 31) | (h >> 33)) * 11400714785074694791ull;
      };
      const unsigned char* bytes = reinterpret_cast<const unsigned char*>(v.data());
      const size_t n = v.size() * sizeof(float);
      unsigned long long lane[4] = { 1, 2, 3, 4 };
      size_t i = 0;
      for (; i + 32 <= n; i += 32)
      {
         unsigned long long word[4];
         std::memcpy(word, bytes + i, 32);
         for (int k = 0; k < 4; k++)
            lane[k] = round(lane[k], word[k]);
      }
      unsigned long long h = round(1469598103934665603ull, (unsigned long long)n);
      for (int k = 0; k < 4; k++)
         h = round(h, lane[k]);
      for (; i < n; i += sizeof(float))
      {
         unsigned int word;
         std::memcpy(&word, bytes + i, sizeof word);
         h = round(h, word);
      }
      return h;
   }

   // Same hash MeshOps::Select uses internally (Mesh.cpp's anonymous-namespace
   // SelectHash) - kept identical so kSelectRandom means the same threshold in
   // the instance domain as it does on faces.
   float InstanceSelectHash(float seed, size_t index)
   {
      const float x = std::sin((seed + 1.0f) * (float)(index + 1) * 12.9898f) * 43758.5453f;
      return x - std::floor(x);
   }
}

InstanceOnPointsNode* FindInstancer(IGeometrySource* s)
{
   for (; s != nullptr; s = s->PassthroughSource())
   {
      if (auto* instancer = dynamic_cast<InstanceOnPointsNode*>(s))
         return instancer;
   }
   return nullptr;
}

bool WrapsInstancer(IGeometrySource* s)
{
   return FindInstancer(s) != nullptr;
}

const std::vector<Mat4>& ResolveInstanceTransforms(IGeometrySource* source, InstanceOnPointsNode* instancer)
{
   for (IGeometrySource* s = source; s != nullptr; s = s->PassthroughSource())
   {
      if (const std::vector<Mat4>* override_ = s->InstanceTransformOverride())
         return *override_;
   }
   return instancer->InstanceTransforms();
}

const GpuPoints* ResolveGpuInstances(IGeometrySource* source, InstanceOnPointsNode* instancer)
{
   const GpuPoints* gp = instancer ? instancer->GpuInstancePoints() : nullptr;
   if (gp == nullptr || gp->count <= 0)
      return nullptr;
   for (IGeometrySource* s = source; s != nullptr; s = s->PassthroughSource())
   {
      if (s == static_cast<IGeometrySource*>(instancer))
         break;
      if (s->InstanceTransformOverride() != nullptr || s->InstanceSelection() != nullptr)
         return nullptr;
   }
   return gp;
}

const std::vector<unsigned char>* ResolveInstanceSelection(IGeometrySource* source)
{
   for (IGeometrySource* s = source; s != nullptr; s = s->PassthroughSource())
   {
      if (const std::vector<unsigned char>* mask = s->InstanceSelection())
         return mask;
   }
   return nullptr;
}

const std::vector<std::string>& GeometryOpNode::OpNames() { return kOpNames; }

bool GeometryOpNode::IsSpawnable(int op)
{
   return op != kDeleteSelected && op != kTransformSelected && op != kExtrudeSelected;
}

void GeometryOpNode::MigrateDeprecatedOp()
{
   switch (op)
   {
      case kDeleteSelected:    op = kDelete;    selectionOnly = true; break;
      case kTransformSelected: op = kTransform; selectionOnly = true; break;
      case kExtrudeSelected:   op = kExtrude;   selectionOnly = true; break;
      default: break;
   }
}

Mat4 GeometryOpNode::TransformMatrix() const
{
   const float spinPhase = spin * (float)Transport::Instance().Beats();
   const float d2r = 3.14159265f / 180.0f;
   Mat4 m = Mat4::Scale(scaleX, scaleY, scaleZ);
   m = Mat4::Multiply(Mat4::RotationZ(rotZ * d2r), m);
   m = Mat4::Multiply(Mat4::RotationY(rotY * d2r + spinPhase), m);
   m = Mat4::Multiply(Mat4::RotationX(rotX * d2r), m);
   // Rotate/scale about pivot instead of the mesh's own origin: shift into
   // pivot-local space before R*S, then shift back out, before the overall
   // move (offsetX/Y/Z) is applied. At pivot == (0,0,0) both translations are
   // identity and this is a no-op - same matrix as before pivot existed.
   m = Mat4::Multiply(m, Mat4::Translation(-pivotX, -pivotY, -pivotZ));
   m = Mat4::Multiply(Mat4::Translation(pivotX, pivotY, pivotZ), m);
   m = Mat4::Multiply(Mat4::Translation(offsetX, offsetY, offsetZ), m);
   return m;
}

Mat4 GeometryOpNode::GetInstanceGroupMatrix() const
{
   const Mat4 upstream = input ? input->GetInstanceGroupMatrix() : Mat4::Identity();
   // selectionOnly moves only the masked instances, published as a per-instance
   // InstanceTransformOverride() in GetMesh() instead - folding the same move
   // into the whole-group matrix here as well would apply it twice (once per
   // instance, once again to the group). Without selectionOnly there is no
   // per-instance override, so the whole-group matrix is the only place the
   // move happens, same as before this feature existed.
   if (op == kTransform && !bypassed && WrapsInstancer(input) && !selectionOnly)
      return Mat4::Multiply(TransformMatrix(), upstream);
   return upstream;
}

bool GeometryOpNode::ActsOnInstanceStamp() const
{
   return !bypassed && WrapsInstancer(input);
}

size_t GeometryOpNode::UpstreamInstanceCount() const
{
   InstanceOnPointsNode* instancer = FindInstancer(input);
   return instancer ? instancer->InstanceCount() : 0;
}

GeometryOpNode::Signature GeometryOpNode::CurrentSignature() const
{
   Signature s;
   s.op = op;
   s.count = count;
   s.levels = levels;
   s.axis = axis;
   s.explodeBy = explodeBy;
   s.a = amount;
   s.ox = offsetX; s.oy = offsetY; s.oz = offsetZ;
   s.rs = rotStep; s.ss = scaleStep; s.rad = radius;
   s.sm = smooth; s.th = thickness; s.ins = inset; s.sd = seed;
   s.rx = rotX; s.ry = rotY; s.rz = rotZ;
   s.sx = scaleX; s.sy = scaleY; s.sz = scaleZ;
   s.px = pivotX; s.py = pivotY; s.pz = pivotZ;
   // Forces a rebuild every cook while spinning, since the baked-in rotation
   // (TransformMatrix()) would otherwise freeze at whichever beat happened to
   // be live the first time this signature matched.
   s.spinBeats = (spin != 0.0f) ? (float)Transport::Instance().Beats() : 0.0f;
   s.radial = radial; s.keep = keepOriginal; s.flat = flatShade; s.flip = flipNormals;
   s.shadeAngle = shadeAngle;
   s.selectionOnly = selectionOnly;
   s.selectMode = selectMode;
   s.selectA = selectA; s.selectB = selectB; s.selectC = selectC;
   s.selectSeed = selectSeed; s.normalAmount = normalAmount;
   s.selectInvert = selectInvert; s.selectAppend = selectAppend;
   s.keepSelected = keepSelected; s.moveAlongNormals = moveAlongNormals;
   s.iter = iterations;
   s.screwSteps = screwSteps;
   s.mirrorOffset = mirrorOffset;
   s.turns = turns;
   s.rise = rise;
   s.radiusOffset = radiusOffset;
   s.weldSeam = weldSeam;
   s.decimateRatio = decimateRatio;
   s.lockBorder = lockBorder;
   s.bevelWidth = bevelWidth; s.bevelSegments = bevelSegments; s.bevelAngle = bevelAngle;
   s.insetWidth = insetWidth; s.insetDepth = insetDepth;
   s.uvMode = uvMode; s.uvAngle = uvAngle; s.uvMargin = uvMargin; s.uvScale = uvScale;
   if (op == kFur)
   {
      s.fur = FurParams();
      s.guide = guide;
      s.guideStamp = guide ? guide->CurveStamp() : 0;
   }
   s.upstream = input;
   // The upstream's own revision stamp, not its triangle count: Select and
   // other mask-only operators leave the vertex/index count unchanged, so a
   // count was blind to exactly the changes those nodes make.
   s.upstreamRevision = input ? input->MeshRevision() : 0;
   if (InstanceOnPointsNode* instancer = FindInstancer(input))
      s.upstreamInstanceRevision = instancer->InstanceRevision();
   return s;
}

MeshOps::FurParams GeometryOpNode::FurParams() const
{
   MeshOps::FurParams p;
   p.density = furDensity; p.maxStrands = std::clamp(furMaxStrands, 1, 400000);
   p.length = furLength; p.lengthJitter = furJitter; p.width = furWidth;
   p.segments = std::clamp(furSegments, 1, 32); p.gravity = furGravity; p.clump = furClump; p.curl = furCurl;
   for (int i = 0; i < 3; i++) p.comb[i] = furComb[i];
   p.seed = (int)seed; p.normals = furNormals;
   return p;
}

const Mesh& GeometryOpNode::GetMesh()
{
   if (input == nullptr)
      return kEmptyMesh;
   if (bypassed)
      return input->GetMesh();

   const Signature sig = CurrentSignature();
   if (mHasBuilt && sig == mBuilt)
      return mCache;

   const Mesh& rawSrc = input->GetMesh();
   // A source may hand over a broken mesh (bad indices, NaN, a mask that no longer matches);
   // drop what is unusable once, here, so no operator below has to defend itself.
   const bool wellFormed = MeshOps::IsWellFormed(rawSrc);
   Mesh sanitized;
   if (!wellFormed)
      sanitized = MeshOps::Sanitize(rawSrc);
   const Mesh& src = wellFormed ? rawSrc : sanitized;
   // Per-face-independent operators (Explode, Triangulate, Normals, Solidify,
   // Wireframe) get `selectionOnly` by running on the selected faces alone
   // and stitching the untouched rest back on - see MeshOps::SplitBySelection.
   // Delete/Transform/Extrude instead reuse the dedicated *Selected functions
   // (or, for Extrude, its own built-in FaceSelected filter) since those
   // already implement face-accurate restriction without a split/rejoin seam.
   auto restricted = [&](const std::function<Mesh(const Mesh&)>& fn) -> Mesh
   {
      if (!selectionOnly || src.faceMask.empty())
         return fn(src);
      MeshOps::SelectionSplit split = MeshOps::SplitBySelection(src);
      Mesh result = fn(split.selected);
      MeshOps::AppendMesh(result, split.unselected);
      return result;
   };
   switch (op)
   {
      case kTransform:
         // Downstream of an instancer, each "copy" is a stamp placed by its own
         // instance transform, not a mesh of its own - baking the move/rotate/
         // scale into the stamp's vertices here would apply it once per instance
         // in the stamp's *local* frame (inflating/smearing every copy) instead
         // of moving the whole scattered result as one rigid group. Leave the
         // stamp mesh untouched and let GetInstanceGroupMatrix() (whole group)
         // or the per-instance override below (selectionOnly) carry it.
         if (WrapsInstancer(input))
         {
            mCache = src;
            if (selectionOnly)
            {
               // Move only the masked instances - GetInstanceGroupMatrix() backs
               // off to the upstream-unchanged matrix in this case (see its
               // comment) so the move isn't applied a second time to everyone.
               InstanceOnPointsNode* instancer = FindInstancer(input);
               const std::vector<Mat4>* upstreamOverride = input->InstanceTransformOverride();
               const std::vector<Mat4>& base =
                  upstreamOverride ? *upstreamOverride : instancer->InstanceTransforms();
               const std::vector<unsigned char>* mask = input->InstanceSelection();
               const Mat4 xform = TransformMatrix();
               mInstanceTransformOverride = base;
               if (mask)
               {
                  for (size_t i = 0; i < mInstanceTransformOverride.size(); i++)
                     if (i < mask->size() && (*mask)[i])
                        mInstanceTransformOverride[i] = Mat4::Multiply(xform, mInstanceTransformOverride[i]);
               }
               mHasInstanceTransformOverride = true;
            }
            else
            {
               mHasInstanceTransformOverride = false;
            }
         }
         else if (selectionOnly)
            mCache = MeshOps::TransformSelected(src, TransformMatrix(), moveAlongNormals, normalAmount);
         else
            mCache = MeshOps::Transform(src, TransformMatrix());
         break;
      case kArray:
         mCache = MeshOps::Array(src, count, offsetX, offsetY, offsetZ,
                                 rotStep * 3.14159265f / 180.0f, scaleStep, radial, radius);
         break;
      case kSubdivide:
         // Connectivity-dependent - partially subdividing needs crease
         // handling at the selection boundary to avoid cracks. Out of scope
         // for this phase; selectionOnly is hidden for this op in the UI.
         mCache = MeshOps::Subdivide(src, levels, smooth);
         break;
      case kSolidify:
         mCache = restricted([&](const Mesh& m) { return MeshOps::Solidify(m, thickness, keepOriginal); });
         break;
      case kExtrude:
         // MeshOps::Extrude already filters on Mesh::FaceSelected internally
         // (region-merged, handles n-gons) - selectionOnly just decides
         // whether the incoming mask reaches it or gets cleared first.
         mCache = MeshOps::Extrude(selectionOnly ? src : MeshOps::ClearSelection(src), thickness, inset);
         break;
      case kWireframe:
         mCache = restricted([&](const Mesh& m) { return MeshOps::Wireframe(m, thickness); });
         break;
      case kTriangulate:
         mCache = restricted([&](const Mesh& m) { return MeshOps::Triangulate(m, amount * 0.05f); });
         break;
      case kNormals:
         mCache = restricted([&](const Mesh& m) { return !flatShade && shadeAngle > 0.0f ? MeshOps::SmoothByAngle(m, shadeAngle, flipNormals)
                                                                                      : MeshOps::RecalculateNormals(m, flatShade, flipNormals); });
         break;
      case kExplode:
         mCache = restricted([&](const Mesh& m) { return MeshOps::Explode(m, amount * 0.3f, seed, explodeBy != 0); });
         break;
      case kSmooth:
         // Connectivity-dependent - see kSubdivide. selectionOnly hidden.
         // Laplacian relaxation alone barely moves a low-poly primitive like a
         // Cube - it has no extra vertices between the corners to round out.
         // Subdividing first gives it geometry to actually smooth.
         mCache = MeshOps::Smooth(levels > 0 ? MeshOps::Subdivide(src, levels, 1.0f) : src,
                                  iterations, amount);
         break;
      case kMirror:
         // Duplicates the whole mesh - "only these faces" isn't meaningful.
         // selectionOnly hidden.
         mCache = MeshOps::Mirror(src, axis, mirrorOffset, weldSeam, keepOriginal);
         break;
      case kDecimate:
         // Connectivity-dependent - see kSubdivide. selectionOnly hidden.
         mCache = MeshOps::Decimate(src, decimateRatio, lockBorder);
         break;
      case kBevel:
         // Connectivity-dependent - see kSubdivide. selectionOnly hidden.
         mCache = MeshOps::BevelEdges(MeshOps::ClearSelection(src), bevelWidth, bevelSegments, bevelAngle);
         break;
      case kInset:
         // Like Extrude: the incoming mask is honoured only with selectionOnly.
         mCache = MeshOps::InsetFaces(selectionOnly ? src : MeshOps::ClearSelection(src),
                                      insetWidth, insetDepth, bevelAngle);
         break;
      case kUVProject:
      {
         // Whole-mesh: islands and packing need every face. selectionOnly hidden.
         // UVs stay on the surface, as in Blender: while only the points move
         // (a pose, a clip, a sculpt) the layout is kept and the new points
         // carried through, so a texture rides the mesh instead of swimming,
         // and an animated model is not re-projected every frame.
         const bool keep = mHasBuilt && mBuilt.op == kUVProject && mBuilt.upstream == sig.upstream &&
                           mBuilt.uvMode == sig.uvMode && mBuilt.uvAngle == sig.uvAngle &&
                           mBuilt.uvMargin == sig.uvMargin && mBuilt.uvScale == sig.uvScale &&
                           mUVFrom.size() == mCache.vertices.size() && src.vertices.size() == mUVInputVerts &&
                           src.indices == mUVInputIndices;
         if (keep)
         {
            const bool colour = src.HasVertexColor() && mCache.vertexColor.size() == mCache.vertices.size() * 3;
            for (size_t i = 0; i < mUVFrom.size(); i++)
            {
               Vertex& o = mCache.vertices[i];
               const Vertex& in = src.vertices[mUVFrom[i]];
               o.px = in.px; o.py = in.py; o.pz = in.pz;
               o.nx = in.nx; o.ny = in.ny; o.nz = in.nz;
               if (colour)
                  for (int k = 0; k < 3; k++)
                     mCache.vertexColor[i * 3 + k] = src.vertexColor[mUVFrom[i] * 3 + k];
            }
            mCache.faceMask = src.faceMask;
            mCache.selectionGroup = src.selectionGroup;
            break;
         }
         mCache = MeshOps::UVProject(src, uvMode, uvAngle, uvMargin, uvScale, &mUVFrom);
         mUVInputIndices = src.indices;
         mUVInputVerts = src.vertices.size();
         break;
      }
      case kFur:
      {
         // With selectionOnly, strands grow only on the selected faces.
         const Polyline* g = guide ? guide->GetCurve() : nullptr;
         mCache = MeshOps::Fur(selectionOnly ? src : MeshOps::ClearSelection(src), FurParams(), g);
         break;
      }
      case kScrew:
         // Connectivity-dependent - see kSubdivide. selectionOnly hidden.
         mCache = MeshOps::Screw(src, screwSteps, turns, rise, radiusOffset, axis);
         break;
      case kDelete:
         if (selectionOnly && WrapsInstancer(input))
         {
            // Instance-domain delete: drop (or, with keepSelected, keep only)
            // the masked instances from the transform list instead of touching
            // the shared stamp mesh - see InstanceTransformOverride().
            mCache = src;
            InstanceOnPointsNode* instancer = FindInstancer(input);
            const std::vector<Mat4>* upstreamOverride = input->InstanceTransformOverride();
            const std::vector<Mat4>& base =
               upstreamOverride ? *upstreamOverride : instancer->InstanceTransforms();
            const std::vector<unsigned char>* mask = input->InstanceSelection();
            mInstanceTransformOverride.clear();
            mInstanceTransformOverride.reserve(base.size());
            for (size_t i = 0; i < base.size(); i++)
            {
               const bool selected = mask && i < mask->size() && (*mask)[i];
               // Named for what is kept, not what is dropped - same convention
               // as MeshOps::DeleteSelected's keepSelected.
               if (selected == keepSelected)
                  mInstanceTransformOverride.push_back(base[i]);
            }
            mHasInstanceTransformOverride = true;
         }
         else
         {
            mCache = MeshOps::DeleteSelected(selectionOnly ? src : MeshOps::ClearSelection(src), keepSelected);
            mHasInstanceTransformOverride = false;
         }
         break;
      case kSelect:
         if (WrapsInstancer(input))
         {
            // Instance-domain select: leave the shared stamp mesh alone and
            // mask instances instead - see InstanceSelection(). Mirrors
            // MeshOps::Select's per-mode math (Mesh.cpp), substituting each
            // instance's translation/local-Y for a face's centre/normal.
            mCache = src;
            InstanceOnPointsNode* instancer = FindInstancer(input);
            const std::vector<Mat4>* upstreamOverride = input->InstanceTransformOverride();
            const std::vector<Mat4>& transforms =
               upstreamOverride ? *upstreamOverride : instancer->InstanceTransforms();
            const std::vector<unsigned char>* previous = input->InstanceSelection();
            const size_t n = transforms.size();
            const int k = std::max(0, std::min(axis, 2));
            mInstanceSelection.assign(n, 0);
            for (size_t i = 0; i < n; i++)
            {
               bool hit;
               switch (selectMode)
               {
                  case MeshOps::kSelectIndex:
                  {
                     const long long start = (long long)selectA;
                     const long long cnt = (long long)selectB;
                     const long long stride = std::max(1LL, (long long)selectC);
                     const long long rel = (long long)i - start;
                     hit = rel >= 0 && (cnt <= 0 || rel < cnt * stride) && (rel % stride) == 0;
                     break;
                  }
                  case MeshOps::kSelectAxis:
                     hit = transforms[i].m[12 + k] >= selectA && transforms[i].m[12 + k] <= selectB;
                     break;
                  case MeshOps::kSelectNormal:
                  {
                     // Local +Y axis (column 1) - the instance's surface normal
                     // when alignToNormal is on (the default). With it off every
                     // instance shares one orientation and this mode degenerates
                     // to all-or-nothing, same as the tooltip should say.
                     const float normal[3] = { transforms[i].m[4], transforms[i].m[5], transforms[i].m[6] };
                     const float sign = (selectC >= 0.0f) ? 1.0f : -1.0f;
                     hit = (normal[k] * sign) >= selectA;
                     break;
                  }
                  case MeshOps::kSelectRandom:
                     hit = InstanceSelectHash(selectSeed, i) < selectA;
                     break;
                  case MeshOps::kSelectRadius:
                  {
                     const float dx = transforms[i].m[12] - selectA;
                     const float dy = transforms[i].m[13] - selectB;
                     const float dz = transforms[i].m[14] - selectC;
                     hit = std::sqrt(dx * dx + dy * dy + dz * dz) <= selectSeed;
                     break;
                  }
                  case MeshOps::kSelectAll:
                  default:
                     hit = true;
                     break;
               }
               if (selectInvert)
                  hit = !hit;
               if (selectAppend && previous && i < previous->size() && (*previous)[i])
                  hit = true;
               mInstanceSelection[i] = hit ? 1 : 0;
            }
            mInstanceSelectionRevision = NextMeshRevision();
         }
         else
         {
            mCache = MeshOps::Select(src, selectMode, selectA, selectB, selectC, axis,
                                     selectSeed, selectInvert, selectAppend);
         }
         break;
      case kDeleteSelected:
         mCache = MeshOps::DeleteSelected(src, keepSelected);
         break;
      case kTransformSelected:
         mCache = MeshOps::TransformSelected(src, TransformMatrix(), moveAlongNormals, normalAmount);
         break;
      case kExtrudeSelected:
         mCache = MeshOps::ExtrudeSelected(src, thickness, inset);
         break;
      default:
      {
         // kTwist - per-vertex, so selectionOnly derives a vertex mask from
         // the incoming face selection (a vertex counts as selected if any
         // touching face does - MeshOps::VertexSelectionFromFaces), rather
         // than the split/rejoin restricted() uses for per-face operators.
         const std::vector<unsigned char> vertexMask = MeshOps::VertexSelectionFromFaces(src);
         mCache = MeshOps::Twist(src, TwistAngle(), axis,
                                 (selectionOnly && !src.faceMask.empty()) ? &vertexMask : nullptr);
         break;
      }
   }

   mBuilt = sig;
   mHasBuilt = true;
   mMeshRevision = NextMeshRevision();
   return mCache;
}

unsigned long long GeometryOpNode::MeshRevision()
{
   // Both early-outs in GetMesh() hand back somebody else's mesh, so they have
   // to hand back that mesh's stamp too rather than this node's.
   if (input == nullptr)
      return 0;
   if (bypassed)
      return input->MeshRevision();
   GetMesh();
   return mMeshRevision;
}

const std::vector<unsigned char>* GeometryOpNode::InstanceSelection() const
{
   if (op == kSelect && !bypassed && WrapsInstancer(input))
      return &mInstanceSelection;
   return input ? input->InstanceSelection() : nullptr;
}

unsigned long long GeometryOpNode::InstanceSelectionRevision() const
{
   if (op == kSelect && !bypassed && WrapsInstancer(input))
      return mInstanceSelectionRevision;
   return input ? input->InstanceSelectionRevision() : 0;
}

const std::vector<Mat4>* GeometryOpNode::InstanceTransformOverride() const
{
   if ((op == kDelete || op == kTransform) && !bypassed && selectionOnly &&
       WrapsInstancer(input) && mHasInstanceTransformOverride)
      return &mInstanceTransformOverride;
   return input ? input->InstanceTransformOverride() : nullptr;
}

Material GeometryOpNode::GetMaterial() const
{
   if (inheritMaterial && input != nullptr)
      return input->GetMaterial();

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

unsigned long long GeometryOpNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int GeometryOpNode::GetSurfaceTexture()
{
   return input ? input->GetSurfaceTexture() : 0;
}

const std::vector<Particle>* GeometryOpNode::GetPointCloud()
{
   if (input == nullptr)
      return nullptr;
   if (bypassed)
      return input->GetPointCloud();

   const std::vector<Particle>* src = input->GetPointCloud();
   if (src == nullptr)
      return nullptr;
   if (!ActsOnPoints())
      return src;

   const unsigned long long upstreamRev = input->PointCloudRevision();
   const Mat4 key = PointOpKey();
   StampPointCloudRevision(upstreamRev, key);
   if (mHasPointCloudCache && mPointCloudBuiltUpstream == input &&
       mPointCloudBuiltUpstreamRevision == upstreamRev && mPointCloudBuiltMatrix == key)
      return &mPointCloudCache;

   mPointCloudCache = *src;
   if (op == kTwist)
   {
      // MeshOps::Twist's maths per particle (and the GLSL in GetGpuPoints).
      // The normal turns by the same angle; a mesh recomputes its normals
      // from the faces instead, which a cloud does not have.
      const float angle = TwistAngle();
      auto turn = [&](float& x, float& y, float& z, float a)
      {
         const float s = std::sin(a), c = std::cos(a);
         if (axis == 1)
         {
            const float nx = x * c + z * s;
            const float nz = -x * s + z * c;
            x = nx; z = nz;
         }
         else if (axis == 0)
         {
            const float ny = y * c - z * s;
            const float nz = y * s + z * c;
            y = ny; z = nz;
         }
         else
         {
            const float nx = x * c - y * s;
            const float ny = x * s + y * c;
            x = nx; y = ny;
         }
      };
      for (Particle& p : mPointCloudCache)
      {
         const float a = angle * ((axis == 0) ? p.px : (axis == 1) ? p.py : p.pz);
         turn(p.px, p.py, p.pz, a);
         turn(p.nx, p.ny, p.nz, a);
      }
      mHasPointCloudCache = true;
      mPointCloudBuiltUpstream = input;
      mPointCloudBuiltUpstreamRevision = upstreamRev;
      mPointCloudBuiltMatrix = key;
      return &mPointCloudCache;
   }

   const Mat4& m = key;
   float normalMatrix[9];
   m.NormalMatrix(normalMatrix);
   for (Particle& p : mPointCloudCache)
   {
      const float px = m.m[0]*p.px + m.m[4]*p.py + m.m[8]*p.pz + m.m[12];
      const float py = m.m[1]*p.px + m.m[5]*p.py + m.m[9]*p.pz + m.m[13];
      const float pz = m.m[2]*p.px + m.m[6]*p.py + m.m[10]*p.pz + m.m[14];
      p.px = px; p.py = py; p.pz = pz;

      const float nx = normalMatrix[0]*p.nx + normalMatrix[3]*p.ny + normalMatrix[6]*p.nz;
      const float ny = normalMatrix[1]*p.nx + normalMatrix[4]*p.ny + normalMatrix[7]*p.nz;
      const float nz = normalMatrix[2]*p.nx + normalMatrix[5]*p.ny + normalMatrix[8]*p.nz;
      const float len = std::sqrt(nx*nx + ny*ny + nz*nz);
      if (len > 1e-6f) { p.nx = nx/len; p.ny = ny/len; p.nz = nz/len; }
   }

   mHasPointCloudCache = true;
   mPointCloudBuiltUpstream = input;
   mPointCloudBuiltUpstreamRevision = upstreamRev;
   mPointCloudBuiltMatrix = key;
   return &mPointCloudCache;
}

// A cloud without building the CPU copy of GPU points to find out.
static bool HasPoints(IGeometrySource* source)
{
   if (source->GetGpuPoints() != nullptr)
      return true;
   const std::vector<Particle>* cloud = source->GetPointCloud();
   return cloud != nullptr && !cloud->empty();
}

Mat4 GeometryOpNode::PointOpKey() const
{
   if (op == kTransform)
      return TransformMatrix();
   // Twist: angle and axis in a matrix whose m[15] is 0, which no transform
   // has, so switching between the two ops always moves the stamp.
   Mat4 k;
   for (float& v : k.m)
      v = 0.0f;
   k.m[0] = TwistAngle();
   k.m[1] = (float)axis;
   return k;
}

IGeometrySource* GeometryOpNode::GroupChild(int index) const
{
   IGeometrySource* child = HasNamedParts() ? input->GroupChild(index) : nullptr;
   if (child == nullptr || bypassed)
      return child;
   if ((int)mPlacedParts.size() <= index)
      mPlacedParts.resize((size_t)index + 1);
   if (!mPlacedParts[(size_t)index])
      mPlacedParts[(size_t)index] = std::make_unique<GroupPlacedChild>();
   auto* placed = static_cast<GroupPlacedChild*>(mPlacedParts[(size_t)index].get());
   placed->src = child;
   // The baked copy is model matrix * move * mesh, so the move goes in under the model's own matrix.
   const Mat4 model = input->GetModelMatrix();
   placed->place = Mat4::Multiply(Mat4::Multiply(model, TransformMatrix()), Mat4::Inverse(model));
   return placed;
}

GeometryOpNode::~GeometryOpNode()
{
   GpuPointsGL::DestroyTarget(mGpuTarget);
   if (mTwistProgram != 0)
      glDeleteProgram(mTwistProgram);
}

void GeometryOpNode::StampPointCloudRevision(unsigned long long upstreamRev, const Mat4& m)
{
   if (mHasPointCloudStamp && mPointCloudStampUpstream == input &&
       mPointCloudStampUpstreamRevision == upstreamRev && mPointCloudStampMatrix == m)
      return;
   mHasPointCloudStamp = true;
   mPointCloudStampUpstream = input;
   mPointCloudStampUpstreamRevision = upstreamRev;
   mPointCloudStampMatrix = m;
   mPointCloudRevision = NextMeshRevision();
}

const GpuPoints* GeometryOpNode::GetGpuPoints()
{
   if (input == nullptr)
      return nullptr;
   const GpuPoints* src = input->GetGpuPoints();
   if (src == nullptr || bypassed || !ActsOnPoints())
      return src;
   StampPointCloudRevision(input->PointCloudRevision(), PointOpKey());
   if (op == kTransform)
   {
      // Same matrix GetPointCloud() bakes into each position, and like it, the
      // sprite size is left alone (Render 3D sizes from the model matrix only).
      mGpuPoints = *src;
      mGpuPoints.pointMatrix = Mat4::Multiply(TransformMatrix(), src->pointMatrix);
      mGpuPoints.revision = mPointCloudRevision;
      return &mGpuPoints;
   }

   // kTwist.
   if (mTwistProgram == 0 && !mTwistShaderTried)
   {
      mTwistShaderTried = true;
      const std::string fs = std::string(GpuPointsGL::kPointPassHeader) +
         "uniform float uAngle;\n"
         "uniform int uAxis;\n"
         "vec2 Turn(vec2 v, float a) { float s = sin(a), c = cos(a); return vec2(v.x * c - v.y * s, v.x * s + v.y * c); }\n"
         "void main() {\n"
         "   LoadPoint();\n"
         "   if (uAxis == 1) P.xz = Turn(P.xz, -uAngle * P.y);\n"
         "   else if (uAxis == 0) P.yz = Turn(P.yz, uAngle * P.x);\n"
         "   else P.xy = Turn(P.xy, uAngle * P.z);\n"
         "   outPos = vec4(P, W);\n"
         "   outColor = vec4(Cd, Life);\n"
         "}\n";
      mTwistProgram = GLUtil::CompileProgram(fs.c_str());
   }
   if (mTwistProgram == 0)
      return nullptr; // consumers fall back to the CPU cloud, which twists
   if (!mGpuBuiltValid || mGpuBuiltRevision != mPointCloudRevision)
   {
      const float angle = TwistAngle();
      const int ax = axis;
      mGpuBuiltRevision = mPointCloudRevision;
      mGpuBuiltValid = GpuPointsGL::RunPointPass(mGpuTarget, mGpuPoints, *src, mTwistProgram, [&]()
      {
         glUniform1f(GLUtil::UniformLoc(mTwistProgram, "uAngle"), angle);
         glUniform1i(GLUtil::UniformLoc(mTwistProgram, "uAxis"), ax);
      }, "Twist_GpuPoints");
      if (!mGpuBuiltValid)
         return nullptr;

      // Bounds without a readback: the twist turns each point about the axis
      // through the origin, so the extent along the axis is kept and the two
      // others fit inside the largest radius of the source box's corners.
      mGpuPoints.hasBounds = src->hasBounds;
      if (src->hasBounds)
      {
         const int a0 = (ax == 0) ? 1 : 0;
         const int a1 = (ax == 2) ? 1 : 2;
         float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
         float r2 = 0.0f;
         const Mat4& pm = src->pointMatrix;
         for (int c = 0; c < 8; c++)
         {
            const float x = (c & 1) ? src->hi[0] : src->lo[0];
            const float y = (c & 2) ? src->hi[1] : src->lo[1];
            const float z = (c & 4) ? src->hi[2] : src->lo[2];
            float w[3];
            for (int k = 0; k < 3; k++)
               w[k] = pm.m[k] * x + pm.m[4 + k] * y + pm.m[8 + k] * z + pm.m[12 + k];
            for (int k = 0; k < 3; k++)
            {
               lo[k] = std::min(lo[k], w[k]);
               hi[k] = std::max(hi[k], w[k]);
            }
            r2 = std::max(r2, w[a0] * w[a0] + w[a1] * w[a1]);
         }
         const float r = std::sqrt(r2);
         mGpuPoints.lo[ax] = lo[ax];
         mGpuPoints.hi[ax] = hi[ax];
         mGpuPoints.lo[a0] = mGpuPoints.lo[a1] = -r;
         mGpuPoints.hi[a0] = mGpuPoints.hi[a1] = r;
      }
   }
   // Carried every call: a producer's occlusion count lands a cook later
   // without moving its revision.
   mGpuPoints.liveCount = src->liveCount;
   mGpuPoints.maxHalfSize = src->maxHalfSize;
   mGpuPoints.count = src->count;
   mGpuPoints.revision = mPointCloudRevision;
   return &mGpuPoints;
}

const Polyline* GeometryOpNode::GetCurve()
{
   if (input == nullptr)
      return nullptr;
   if (bypassed)
      return input->GetCurve();

   const Polyline* src = input->GetCurve();
   if (src == nullptr)
      return nullptr;
   if (op != kTransform)
      return src;

   const unsigned long long upstreamStamp = input->CurveStamp();
   const Mat4 m = TransformMatrix();
   if (mHasCurveCache && mCurveBuiltUpstream == input &&
       mCurveBuiltUpstreamStamp == upstreamStamp && mCurveBuiltMatrix == m)
      return &mCurveCache;

   mCurveCache = *src;
   for (size_t i = 0; i + 2 < mCurveCache.points.size(); i += 3)
   {
      const float px = mCurveCache.points[i], py = mCurveCache.points[i + 1], pz = mCurveCache.points[i + 2];
      mCurveCache.points[i]     = m.m[0]*px + m.m[4]*py + m.m[8]*pz  + m.m[12];
      mCurveCache.points[i + 1] = m.m[1]*px + m.m[5]*py + m.m[9]*pz  + m.m[13];
      mCurveCache.points[i + 2] = m.m[2]*px + m.m[6]*py + m.m[10]*pz + m.m[14];
   }

   mHasCurveCache = true;
   mCurveBuiltUpstream = input;
   mCurveBuiltUpstreamStamp = upstreamStamp;
   mCurveBuiltMatrix = m;
   mCurveRevision = NextMeshRevision();
   return &mCurveCache;
}

unsigned long long GeometryOpNode::CurveStamp()
{
   if (input == nullptr)
      return 0;
   if (bypassed || op != kTransform)
      return input->CurveStamp();
   GetCurve();
   return mCurveRevision;
}

unsigned long long GeometryOpNode::PointCloudRevision()
{
   if (input == nullptr)
      return 0;
   if (bypassed)
      return input->PointCloudRevision();
   if (!ActsOnPoints())
      return input->PointCloudRevision();
   // Stamped from (upstream, revision, op key) without building the CPU copy:
   // asking whether the cloud changed must not cost the copy itself.
   StampPointCloudRevision(input->PointCloudRevision(), PointOpKey());
   return mPointCloudRevision;
}

void GeometryOpNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(input))
      upstream->CookIfNeeded(frameId);
   // Transform moves a mesh, cloud or curve and Twist twists a mesh or a
   // cloud; every other op reshapes a mesh and would otherwise hand a cloud or
   // curve through unchanged without saying so.
   if (bypassed || op == kTransform)
      mCookWarning.clear();
   else if (op == kTwist && input != nullptr && input->GetMesh().vertices.empty() && HasPoints(input))
      mCookWarning.clear();
   else
      mCookWarning = DescribeGeometryMismatch(input, GeometryRequirement::kMeshVertices);
}

// ======================================================== Displacement

DisplacementNode::~DisplacementNode()
{
   if (mReadFbo != 0)
      glDeleteFramebuffers(1, &mReadFbo);
   GpuPointsGL::DestroyTarget(mGpuTarget);
   if (mGpuProgram != 0)
      glDeleteProgram(mGpuProgram);
}

const std::vector<std::string>& DisplacementNode::NoiseTypeNames()
{
   static const std::vector<std::string> k = { "Smooth", "Fractal", "Curl (flow)", "Ridged", "Cells" };
   return k;
}

const std::vector<std::string>& DisplacementNode::AffectsNames()
{
   static const std::vector<std::string> k = { "Position", "Colour (points)", "Size (points)" };
   return k;
}

DisplacementNode::NoiseKey DisplacementNode::CurrentNoiseKey() const
{
   NoiseKey k;
   if (source != kNoise)
      return k;
   k.source = source;
   k.type = noiseType;
   k.octaves = octaves;
   k.affects = affects;
   k.seed = seed;
   k.frequency = frequency;
   k.w = mNoiseW;
   k.roughness = noiseRoughness;
   return k;
}

DisplaceNoise::Params DisplacementNode::NoiseParams() const
{
   DisplaceNoise::Params p;
   p.type = noiseType;
   p.frequency = frequency;
   p.w = mNoiseW;
   p.octaves = octaves;
   p.roughness = noiseRoughness;
   p.seed = (unsigned int)seed;
   return p;
}

DisplacementNode::Signature DisplacementNode::CurrentSignature() const
{
   Signature s;
   s.mode = mode;
   s.strength = strength;
   s.midlevel = midlevel;
   s.flat = flatShade;
   s.flip = flipNormals;
   s.selectionOnly = selectionOnly;
   s.upstream = input;
   s.upstreamRevision = input ? input->MeshRevision() : 0;
   s.texGeneration = source == kNoise ? 0 : mTexGeneration;
   s.noise = CurrentNoiseKey();
   return s;
}

const Mesh& DisplacementNode::GetMesh()
{
   if (input == nullptr)
   {
      mCookWarning.clear();
      return kEmptyMesh;
   }
   // A cloud is displaced too (GetPointCloud / GetGpuPoints), so it is not
   // a mismatch; asked first so GPU points are not read back to find out.
   if (input->GetMesh().vertices.empty() && HasPoints(input))
      mCookWarning.clear();
   else
      mCookWarning = DescribeGeometryMismatch(input, GeometryRequirement::kMeshSurface);
   if (mCookWarning.empty() && source == kNoise && affects != DisplaceNoise::kPosition &&
       !input->GetMesh().vertices.empty())
      mCookWarning = "Colour and Size act on points; a mesh is passed through unchanged";

   const Signature sig = CurrentSignature();
   if (mHasBuilt && sig == mBuilt)
      return mCache;

   const Mesh& src = input->GetMesh();
   const std::vector<unsigned char> vertexMask = MeshOps::VertexSelectionFromFaces(src);
   const std::vector<unsigned char>* mask = (selectionOnly && !src.faceMask.empty()) ? &vertexMask : nullptr;
   if (source == kNoise)
      mCache = DisplaceNoise::DisplaceMesh(src, NoiseParams(), mode,
                                           affects == DisplaceNoise::kPosition ? strength : 0.0f,
                                           flatShade, flipNormals, mask);
   else
      mCache = MeshOps::Displace(src, mTexPixels, mTexW, mTexH, mode, strength, midlevel,
                                 flatShade, flipNormals, mask);

   mBuilt = sig;
   mHasBuilt = true;
   mMeshRevision = NextMeshRevision();
   return mCache;
}

unsigned long long DisplacementNode::MeshRevision()
{
   if (input == nullptr)
      return 0;
   GetMesh();
   return mMeshRevision;
}

Material DisplacementNode::GetMaterial() const
{
   if (inheritMaterial && input != nullptr)
      return input->GetMaterial();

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

unsigned long long DisplacementNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int DisplacementNode::GetSurfaceTexture()
{
   return input ? input->GetSurfaceTexture() : 0;
}

bool DisplacementNode::TakesGpuPoints()
{
   return input != nullptr && GpuPointsGL::Enabled() && input->GetMesh().vertices.empty() &&
          input->GetGpuPoints() != nullptr;
}

void DisplacementNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(input))
      upstream->CookIfNeeded(frameId);

   // Noise reads the transport clock, so it pauses and scrubs with it; the
   // texture pin is not pulled at all while Source is Noise.
   mNoiseW = source == kNoise ? (float)(Transport::Instance().Seconds() * (double)speed) : 0.0f;
   if (source == kNoise)
      return;

   if (mTextureInput.IsConnected())
   {
      const unsigned int tex = mTextureInput.Pull(frameId);
      const int w = mTextureInput.Width();
      const int h = mTextureInput.Height();
      const unsigned long long rev = mTextureInput.Revision();
      if (rev == 0 || rev != mTexTexRev || tex != mTexTex || w != mTexTexW || h != mTexTexH)
         mTexKey++;
      mTexTex = tex;
      mTexTexW = w;
      mTexTexH = h;
      mTexTexRev = rev;
      // GPU points sample the texture where it is; the readback waits until
      // a CPU consumer asks for the cloud (GetPointCloud).
      if (TakesGpuPoints())
      {
         mTexPixelsStale = true;
         return;
      }
      ReadTexture();
   }
   else if (mTexW != 0 || mTexH != 0 || mTexTex != 0)
   {
      mTexPixels.clear();
      mTexW = mTexH = 0;
      mTexGeneration++;
      mHasTexHash = false;
      mTexReadRev = 0;
      mTexReadTex = 0;
      mTexTex = 0;
      mTexTexW = mTexTexH = 0;
      mTexTexRev = 0;
      mTexPixelsStale = false;
      mTexKey++;
   }
}

void DisplacementNode::ReadTexture()
{
   mTexPixelsStale = false;
   const unsigned int tex = mTexTex;
   const int w = mTexTexW;
   const int h = mTexTexH;
   // The readback is a full GPU->CPU copy of the input (tens of ms at
   // 1080p), so it is skipped while the input still carries the revision
   // it was read at. A source that stamps a fresh revision on every pull
   // never matches and keeps reading, with the hash below as its guard.
   const unsigned long long rev = mTexTexRev;
   if (rev != 0 && rev == mTexReadRev && tex == mTexReadTex && w == mTexW && h == mTexH &&
       !mTexPixels.empty())
      return;
   if (tex != 0 && w > 0 && h > 0 &&
       GLUtil::ReadTexturePixels(mReadFbo, tex, w, h, mTexPixels))
   {
      mTexW = w; mTexH = h;
      mTexReadRev = rev;
      mTexReadTex = tex;
   }
   else
   {
      mTexPixels.clear();
      mTexW = mTexH = 0;
      mTexReadRev = 0;
      mTexReadTex = 0;
   }
   // Bumped only when the pixels actually differ from last frame - there is
   // no per-texture revision stamp to compare against instead, so content
   // is hashed directly. A static texture (Clouds with no animated seed,
   // the common case) now leaves the signature alone instead of forcing a
   // mesh rebuild - and resetting any simulation downstream, like Cloth -
   // every single frame. An animated source (Noise with time, Voronoi with
   // a modulated seed) still drives the mesh every frame its pixels change.
   const unsigned long long hash = HashFloats(mTexPixels);
   if (!mHasTexHash || hash != mTexHash)
   {
      mTexGeneration++;
      mTexHash = hash;
      mHasTexHash = true;
   }
}

unsigned long long DisplacementNode::PointCloudRevision()
{
   if (input == nullptr)
      return 0;
   if (bypassed)
      return input->PointCloudRevision();
   PointSignature sig;
   sig.upstream = input;
   sig.upstreamRevision = input->PointCloudRevision();
   sig.mode = mode;
   sig.strength = strength;
   sig.midlevel = midlevel;
   sig.texKey = source == kNoise ? 0 : mTexKey;
   sig.noise = CurrentNoiseKey();
   if (!mHasPointStamp || !(sig == mPointStamp))
   {
      mPointStamp = sig;
      mHasPointStamp = true;
      mPointRevision = NextMeshRevision();
   }
   return mPointRevision;
}

const std::vector<Particle>* DisplacementNode::GetPointCloud()
{
   if (input == nullptr)
      return nullptr;
   const std::vector<Particle>* src = input->GetPointCloud();
   if (src == nullptr || bypassed)
      return src;
   const unsigned long long rev = PointCloudRevision();
   if (mPointCacheRevision == rev)
      return &mPointCache;
   mPointCache = *src;
   if (source == kNoise)
      DisplaceNoise::DisplacePoints(mPointCache, NoiseParams(), mode, strength, affects);
   else
   {
      if (mTexPixelsStale)
         ReadTexture();
      MeshOps::DisplacePoints(mPointCache, mTexPixels, mTexW, mTexH, mode, strength, midlevel);
   }
   mPointCacheRevision = rev;
   return &mPointCache;
}

const GpuPoints* DisplacementNode::GetGpuPoints()
{
   if (input == nullptr)
      return nullptr;
   const GpuPoints* src = input->GetGpuPoints();
   if (src == nullptr || bypassed)
      return src;
   if (mGpuProgram == 0 && !mGpuShaderTried)
   {
      mGpuShaderTried = true;
      // MeshOps::DisplacePoints, with its wrapped bilinear sample done by
      // hand on texelFetch so it reads the texels the CPU readback holds.
      const std::string fs = std::string(GpuPointsGL::kPointPassHeader) + DisplaceNoise::kGlsl +
         "uniform int uSource;\n"
         "uniform sampler2D uTex;\n"
         "uniform ivec2 uTexSize;\n"
         "uniform int uHasTex;\n"
         "uniform int uMode;\n"
         "uniform float uStrength;\n"
         "uniform float uMidlevel;\n"
         "vec4 Fetch(int x, int y) {\n"
         "   if (x < 0) x += uTexSize.x; if (x >= uTexSize.x) x -= uTexSize.x;\n"
         "   if (y < 0) y += uTexSize.y; if (y >= uTexSize.y) y -= uTexSize.y;\n"
         "   return texelFetch(uTex, ivec2(x, y), 0);\n"
         "}\n"
         "void main() {\n"
         "   LoadPoint();\n"
         "   if (uSource == 1) DnApply(P, Cd, W);\n"
         "   else if (uHasTex == 1) {\n"
         "      vec2 uv = P.xy * 0.5 + 0.5;\n"
         "      uv = uv - floor(uv);\n"
         "      vec2 f = uv * vec2(uTexSize) - 0.5;\n"
         "      ivec2 i0 = ivec2(floor(f));\n"
         "      vec2 t = f - vec2(i0);\n"
         "      vec4 a = Fetch(i0.x, i0.y) * (1.0 - t.x) + Fetch(i0.x + 1, i0.y) * t.x;\n"
         "      vec4 b = Fetch(i0.x, i0.y + 1) * (1.0 - t.x) + Fetch(i0.x + 1, i0.y + 1) * t.x;\n"
         "      vec4 s = a * (1.0 - t.y) + b * t.y;\n"
         "      if (uMode == 1) P += (s.rgb - 0.5) * 2.0 * uStrength;\n"
         "      else P.z += (0.299 * s.r + 0.587 * s.g + 0.114 * s.b - uMidlevel) * uStrength;\n"
         "   }\n"
         "   outPos = vec4(P, W);\n"
         "   outColor = vec4(Cd, Life);\n"
         "}\n";
      mGpuProgram = GLUtil::CompileProgram(fs.c_str());
   }
   if (mGpuProgram == 0)
      return nullptr; // consumers fall back to the CPU cloud, which displaces
   const unsigned long long rev = PointCloudRevision();
   if (!mGpuBuiltValid || mGpuBuiltRevision != rev)
   {
      mGpuBuiltRevision = rev;
      const bool hasTex = mTexTex != 0 && mTexTexW > 0 && mTexTexH > 0;
      mGpuBuiltValid = GpuPointsGL::RunPointPass(mGpuTarget, mGpuPoints, *src, mGpuProgram, [&]()
      {
         glActiveTexture(GL_TEXTURE2);
         glBindTexture(GL_TEXTURE_2D, hasTex ? mTexTex : 0);
         glUniform1i(GLUtil::UniformLoc(mGpuProgram, "uTex"), 2);
         glUniform2i(GLUtil::UniformLoc(mGpuProgram, "uTexSize"), mTexTexW, mTexTexH);
         glUniform1i(GLUtil::UniformLoc(mGpuProgram, "uHasTex"), hasTex ? 1 : 0);
         glUniform1i(GLUtil::UniformLoc(mGpuProgram, "uMode"), mode);
         glUniform1f(GLUtil::UniformLoc(mGpuProgram, "uStrength"), strength);
         glUniform1f(GLUtil::UniformLoc(mGpuProgram, "uMidlevel"), midlevel);
         glUniform1i(GLUtil::UniformLoc(mGpuProgram, "uSource"), source == kNoise ? 1 : 0);
         glUniform1i(GLUtil::UniformLoc(mGpuProgram, "uDnType"), noiseType);
         glUniform1f(GLUtil::UniformLoc(mGpuProgram, "uDnFreq"), frequency);
         glUniform1f(GLUtil::UniformLoc(mGpuProgram, "uDnW"), mNoiseW);
         glUniform1i(GLUtil::UniformLoc(mGpuProgram, "uDnOctaves"), octaves);
         glUniform1f(GLUtil::UniformLoc(mGpuProgram, "uDnRough"), noiseRoughness);
         glUniform1ui(GLUtil::UniformLoc(mGpuProgram, "uDnSeed"), (unsigned int)seed);
         glUniform1i(GLUtil::UniformLoc(mGpuProgram, "uDnMode"), mode);
         glUniform1f(GLUtil::UniformLoc(mGpuProgram, "uDnStrength"), strength);
         glUniform1i(GLUtil::UniformLoc(mGpuProgram, "uDnAffects"), affects);
      }, "Displacement_GpuPoints");
      glActiveTexture(GL_TEXTURE2);
      glBindTexture(GL_TEXTURE_2D, 0);
      glActiveTexture(GL_TEXTURE0);
      if (!mGpuBuiltValid)
         return nullptr;

      // Bounds without a readback: the source box after its matrix, grown by
      // the most a 0..1 texel can move a point (a float texture past 1 can
      // move it further; the bounds only frame the view, they never cull).
      mGpuPoints.hasBounds = src->hasBounds;
      if (src->hasBounds)
      {
         float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
         const Mat4& pm = src->pointMatrix;
         for (int c = 0; c < 8; c++)
         {
            const float x = (c & 1) ? src->hi[0] : src->lo[0];
            const float y = (c & 2) ? src->hi[1] : src->lo[1];
            const float z = (c & 4) ? src->hi[2] : src->lo[2];
            for (int k = 0; k < 3; k++)
            {
               const float w = pm.m[k] * x + pm.m[4 + k] * y + pm.m[8 + k] * z + pm.m[12 + k];
               lo[k] = std::min(lo[k], w);
               hi[k] = std::max(hi[k], w);
            }
         }
         if (source == kNoise)
         {
            // The noise stays within about -1..1 (curl a little past it).
            if (affects == DisplaceNoise::kPosition)
               for (int k = 0; k < 3; k++)
               {
                  lo[k] -= 2.0f * std::fabs(strength);
                  hi[k] += 2.0f * std::fabs(strength);
               }
         }
         else if (hasTex)
         {
            const float s = std::fabs(strength);
            if (mode == kVector)
            {
               for (int k = 0; k < 3; k++)
               {
                  lo[k] -= s;
                  hi[k] += s;
               }
            }
            else
            {
               const float a = (0.0f - midlevel) * strength, b = (1.0f - midlevel) * strength;
               lo[2] += std::min(a, b);
               hi[2] += std::max(a, b);
            }
         }
         for (int k = 0; k < 3; k++)
         {
            mGpuPoints.lo[k] = lo[k];
            mGpuPoints.hi[k] = hi[k];
         }
      }
   }
   mGpuPoints.liveCount = src->liveCount;
   mGpuPoints.maxHalfSize = src->maxHalfSize;
   if (source == kNoise && affects == DisplaceNoise::kSize)
      mGpuPoints.maxHalfSize *= 1.0f + 2.0f * std::fabs(strength);
   mGpuPoints.count = src->count;
   mGpuPoints.revision = rev;
   return &mGpuPoints;
}

// ===================================================== Instance on Points

const std::vector<std::string>& InstanceOnPointsNode::SourceNames() { return kSourceNames; }

const Mesh& InstanceOnPointsNode::GetMesh()
{
   // The shape drawn per instance; the transforms come from InstanceTransforms.
   return instanceShape ? instanceShape->GetMesh() : mEmpty;
}

unsigned long long InstanceOnPointsNode::MeshRevision()
{
   // The uploaded mesh is the shape's, so the stamp has to be the shape's too.
   return instanceShape ? instanceShape->MeshRevision() : 0;
}

size_t InstanceOnPointsNode::TriangleCount() const
{
   if (instanceShape == nullptr)
      return 0;
   return (const_cast<IGeometrySource*>(instanceShape)->GetMesh().indices.size() / 3) * InstanceCount();
}

size_t InstanceOnPointsNode::InstanceCount() const
{
   if (mCloudStale)
   {
      if (const GpuPoints* gp = GpuInstancePoints())
         return (size_t)(gp->liveCount >= 0 ? gp->liveCount : gp->count);
   }
   return InstanceTransforms().size();
}

const GpuPoints* InstanceOnPointsNode::GpuInstancePoints() const
{
   if (!mGpuCloud || cloudSource == nullptr || !GpuPointsGL::Enabled())
      return nullptr;
   return cloudSource->GetGpuPoints();
}

float InstanceOnPointsNode::GpuInstanceSizeScale() const
{
   const float base = cloudSource ? cloudSource->PointBaseSize() : 1.0f;
   return base > 0.0f ? instanceScale / base : 0.0f;
}

void InstanceOnPointsNode::BuildCloudTransforms() const
{
   mCloudStale = false;
   mTransforms.clear();
   mColors.clear();
   mPoses.clear();
   mScaleJitter.clear();
   mPosesValid = false;
   const std::vector<Particle>* cloud = cloudSource ? cloudSource->GetPointCloud() : nullptr;
   if (cloud == nullptr)
      return;
   // A scatter's cloud is in its surface's local space (Distribute Points on
   // Faces reports the plane's model matrix), so it is placed like the mesh
   // path places sampled points: through the source's model matrix.
   const Mat4 cm = cloudSource->GetModelMatrix();
   const bool ident = (cm == Mat4::Identity());
   float nm[9] = {};
   if (!ident)
      cm.NormalMatrix(nm);
   const bool cachePoses = !mGpuCloud;
   const bool shapeIdent = (mBuiltShapeModel == Mat4::Identity());
   if (cachePoses)
   {
      mPoses.reserve(cloud->size());
      mScaleJitter.reserve(cloud->size());
      mPoseShapeModel = mBuiltShapeModel;
   }
   else
   {
      mTransforms.reserve(cloud->size());
   }
   mColors.reserve(cloud->size() * 3);
   int i = 0;
   for (const Particle& p : *cloud)
   {
      if (!p.alive)
         continue;
      float wp[3] = { p.px, p.py, p.pz };
      float wn[3] = { p.nx, p.ny, p.nz };
      if (!ident)
      {
         wp[0] = cm.m[0]*p.px + cm.m[4]*p.py + cm.m[8]*p.pz + cm.m[12];
         wp[1] = cm.m[1]*p.px + cm.m[5]*p.py + cm.m[9]*p.pz + cm.m[13];
         wp[2] = cm.m[2]*p.px + cm.m[6]*p.py + cm.m[10]*p.pz + cm.m[14];
         wn[0] = nm[0]*p.nx + nm[3]*p.ny + nm[6]*p.nz;
         wn[1] = nm[1]*p.nx + nm[4]*p.ny + nm[7]*p.nz;
         wn[2] = nm[2]*p.nx + nm[5]*p.ny + nm[8]*p.nz;
      }
      const float jitter = p.scale * (1.0f + (Rand01(seed, i * 3) - 0.5f) * 2.0f * scaleRandom);
      const Mat4 pose = PointPose(wp, wn, i);
      if (cachePoses)
      {
         mPoses.push_back(pose);
         mScaleJitter.push_back(jitter);
      }
      else
      {
         const float s = instanceScale * jitter;
         Mat4 scaled = pose;
         scaled.m[0] *= s; scaled.m[1] *= s; scaled.m[2] *= s;
         scaled.m[4] *= s; scaled.m[5] *= s; scaled.m[6] *= s;
         scaled.m[8] *= s; scaled.m[9] *= s; scaled.m[10] *= s;
         mTransforms.push_back(shapeIdent ? scaled : Mat4::Multiply(scaled, mBuiltShapeModel));
      }
      mColors.push_back(p.r);
      mColors.push_back(p.g);
      mColors.push_back(p.b);
      i++;
   }
   if (cachePoses)
   {
      mPosesValid = true;
      ApplyScale();
   }
}

Mat4 InstanceOnPointsNode::PointPose(const float pt[3], const float nIn[3], int i) const
{
   Mat4 m;
   // Closed-form 3x3 rotation R = RotationX(ax) * RotationY(ay) (column-major).
   float r00 = 1.0f, r10 = 0.0f, r20 = 0.0f;
   float r01 = 0.0f, r11 = 1.0f, r21 = 0.0f;
   float r02 = 0.0f, r12 = 0.0f, r22 = 1.0f;
   const bool hasRot = rotationRandom > 0.0f;
   if (hasRot)
   {
      const float scaleRad = 6.28318530f * rotationRandom;
      const float ay = Rand01(seed, i * 3 + 1) * scaleRad;
      const float ax = Rand01(seed, i * 3 + 2) * scaleRad;
      const float sy = std::sin(ay), cy = std::cos(ay);
      const float sx = std::sin(ax), cx = std::cos(ax);
      r00 = cy;   r10 = sx * sy;  r20 = -cx * sy;
      r01 = 0.0f; r11 = cx;       r21 = sx;
      r02 = sy;   r12 = -sx * cy; r22 = cx * cy;
   }

   float n[3] = { nIn[0], nIn[1], nIn[2] };
   float len = 0.0f;
   if (alignToNormal || normalOffset != 0.0f)
   {
      len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      if (len > 1e-6f)
      {
         const float invLen = 1.0f / len;
         n[0] *= invLen; n[1] *= invLen; n[2] *= invLen;
      }
   }

   if (alignToNormal && len > 1e-6f)
   {
      // Build right-handed basis (t, n, b) whose Y axis is the point normal,
      // then multiply basis * R directly in 3x3 (eliminates 4x4 Mat4::Multiply).
      float tx, ty, tz;
      if (std::fabs(n[1]) > 0.99f)
      {
         // up = (1, 0, 0) -> up x n = (0, -n[2], n[1])
         tx = 0.0f; ty = -n[2]; tz = n[1];
      }
      else
      {
         // up = (0, 1, 0) -> up x n = (n[2], 0, -n[0])
         tx = n[2]; ty = 0.0f; tz = -n[0];
      }
      const float tl = std::sqrt(tx * tx + ty * ty + tz * tz);
      if (tl > 1e-6f)
      {
         const float invTl = 1.0f / tl;
         tx *= invTl; ty *= invTl; tz *= invTl;
      }
      // b = t x n
      const float bx = ty * n[2] - tz * n[1];
      const float by = tz * n[0] - tx * n[2];
      const float bz = tx * n[1] - ty * n[0];

      if (hasRot)
      {
         m.m[0]  = tx * r00 + n[0] * r10 + bx * r20;
         m.m[1]  = ty * r00 + n[1] * r10 + by * r20;
         m.m[2]  = tz * r00 + n[2] * r10 + bz * r20;
         m.m[4]  = tx * r01 + n[0] * r11 + bx * r21;
         m.m[5]  = ty * r01 + n[1] * r11 + by * r21;
         m.m[6]  = tz * r01 + n[2] * r11 + bz * r21;
         m.m[8]  = tx * r02 + n[0] * r12 + bx * r22;
         m.m[9]  = ty * r02 + n[1] * r12 + by * r22;
         m.m[10] = tz * r02 + n[2] * r12 + bz * r22;
      }
      else
      {
         m.m[0] = tx; m.m[1] = ty; m.m[2] = tz;
         m.m[4] = n[0]; m.m[5] = n[1]; m.m[6] = n[2];
         m.m[8] = bx; m.m[9] = by; m.m[10] = bz;
      }
   }
   else if (hasRot)
   {
      m.m[0] = r00; m.m[1] = r10; m.m[2] = r20;
      m.m[4] = r01; m.m[5] = r11; m.m[6] = r21;
      m.m[8] = r02; m.m[9] = r12; m.m[10] = r22;
   }

   // Translation(t) * R writes the 4th column directly.
   m.m[12] = pt[0] + n[0] * normalOffset;
   m.m[13] = pt[1] + n[1] * normalOffset;
   m.m[14] = pt[2] + n[2] * normalOffset;
   return m;
}

Material InstanceOnPointsNode::GetMaterial() const
{
   if (inheritMaterial && instanceShape != nullptr)
      return instanceShape->GetMaterial();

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

unsigned long long InstanceOnPointsNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int InstanceOnPointsNode::GetSurfaceTexture()
{
   return instanceShape ? instanceShape->GetSurfaceTexture() : 0;
}

void InstanceOnPointsNode::Rebuild()
{
   mTransforms.clear();
   mColors.clear();
   mPoses.clear();
   mScaleJitter.clear();
   mPosesValid = false;
   mColorRevision = NextMeshRevision();

   // A scatter (Distribute Points, a Transform of one) wired into `points` is used as it is: its cloud stands in
   // for vertices, so no Points to Vertices is needed in between.
   const bool pointsAreCloud = cloudSource == nullptr && pointSource != nullptr && !pointSource->GetMesh().HasGeometry() &&
                               pointSource->GetPointCloud() != nullptr;
   mCookWarning = DescribeGeometryMismatch(cloudSource, GeometryRequirement::kCloud);
   if (mCookWarning.empty() && cloudSource == nullptr && !pointsAreCloud)
      mCookWarning = DescribeGeometryMismatch(
         pointSource, pointMode == 0 ? GeometryRequirement::kMeshVertices : GeometryRequirement::kMeshSurface);

   // The stamp's own transform is baked into every instance as a baseline -
   // move/scale/rotate the shape source and all copies follow, same as
   // dragging its object-level sliders would in a single-instance graph.
   const Mat4 shapeModel = instanceShape ? instanceShape->GetModelMatrix() : Mat4::Identity();

   // A patched point cloud replaces mesh sampling: the positions already exist,
   // so there is nothing to sample.
   // On the GPU the copies are built by Render 3D's vertex shader; the CPU
   // list waits until something asks (BuildCloudTransforms).
   mGpuCloud = cloudSource != nullptr && GpuPointsGL::Enabled() && cloudSource->GetGpuPoints() != nullptr;
   mCloudStale = false;
   if (cloudSource != nullptr && (mGpuCloud || cloudSource->GetPointCloud() != nullptr))
   {
      mBuiltShapeModel = shapeModel; // read by BuildCloudTransforms, stamped again by the cook
      if (mGpuCloud)
         mCloudStale = true;
      else
         BuildCloudTransforms();
      return;
   }

   if (pointSource == nullptr)
      return;

   const Mesh& srcLocal = pointSource->GetMesh();
   // Points are sampled from the source's own space, so its object-level
   // transform (move/rotate/scale the Helix, say) has to be applied before
   // sampling or it never reaches the instances scattered on it.
   const Mat4 pointModel = pointSource->GetModelMatrix();
   const bool pointIdent = (pointModel == Mat4::Identity());
   if (pointsAreCloud)
   {
      // Every live particle is a point, whatever pointMode says: a cloud has no edges or faces to sample.
      const std::vector<Particle>& cloud = *pointSource->GetPointCloud();
      const size_t cap = (maxPoints > 0) ? std::min(cloud.size(), (size_t)maxPoints) : cloud.size();
      mPoses.reserve(cap);
      mScaleJitter.reserve(cap);
      mColors.reserve(cap * 3);
      float nm[9] = {};
      if (!pointIdent)
         pointModel.NormalMatrix(nm);
      const Mat4& pm = pointModel;
      int i = 0;
      for (const Particle& q : cloud)
      {
         if (!q.alive)
            continue;
         if (maxPoints > 0 && i >= maxPoints)
            break;
         float wp[3] = { q.px, q.py, q.pz };
         float wn[3] = { q.nx, q.ny, q.nz };
         if (!pointIdent)
         {
            wp[0] = pm.m[0] * q.px + pm.m[4] * q.py + pm.m[8] * q.pz + pm.m[12];
            wp[1] = pm.m[1] * q.px + pm.m[5] * q.py + pm.m[9] * q.pz + pm.m[13];
            wp[2] = pm.m[2] * q.px + pm.m[6] * q.py + pm.m[10] * q.pz + pm.m[14];
            wn[0] = nm[0] * q.nx + nm[3] * q.ny + nm[6] * q.nz;
            wn[1] = nm[1] * q.nx + nm[4] * q.ny + nm[7] * q.nz;
            wn[2] = nm[2] * q.nx + nm[5] * q.ny + nm[8] * q.nz;
         }
         const float r0 = Rand01(seed, i * 3 + 0);
         mScaleJitter.push_back(1.0f + (r0 - 0.5f) * 2.0f * scaleRandom);
         mPoses.push_back(PointPose(wp, wn, i));
         mColors.push_back(q.r);
         mColors.push_back(q.g);
         mColors.push_back(q.b);
         i++;
      }
      mPoseShapeModel = shapeModel;
      mPosesValid = true;
      ApplyScale();
      return;
   }

   // HasGeometry(), not Empty(): a vertices-only mesh (Points to Vertices'
   // output) has no faces/edges to sample in modes 1/2, but pointMode 0
   // (vertices) works directly off vertex positions and doesn't touch
   // indices at all - see MeshOps::ToPoints.
   if (!srcLocal.HasGeometry())
      return;
   std::vector<MeshPoint> points;
   if (pointIdent)
      points = MeshOps::ToPoints(srcLocal, pointMode, maxPoints);
   else
   {
      const Mesh src = MeshOps::Transform(srcLocal, pointModel);
      points = MeshOps::ToPoints(src, pointMode, maxPoints);
   }
   mPoses.reserve(points.size());
   mScaleJitter.reserve(points.size());
   mColors.reserve(points.size() * 3);

   for (size_t i = 0; i < points.size(); i++)
   {
      const MeshPoint& p = points[i];
      const float r0 = Rand01(seed, (int)i * 3 + 0);
      mScaleJitter.push_back(1.0f + (r0 - 0.5f) * 2.0f * scaleRandom);
      const float pt[3] = { p.px, p.py, p.pz };
      const float nn[3] = { p.nx, p.ny, p.nz };
      const Mat4 m = PointPose(pt, nn, (int)i);
      mPoses.push_back(m);
      mColors.push_back(p.r);
      mColors.push_back(p.g);
      mColors.push_back(p.b);
   }
   mPoseShapeModel = shapeModel;
   mPosesValid = true;
   ApplyScale();
}

void InstanceOnPointsNode::ApplyScale() const
{
   const size_t n = mPoses.size();
   mTransforms.resize(n);
   const bool shapeIdent = (mPoseShapeModel == Mat4::Identity());
   if (shapeIdent)
   {
      for (size_t i = 0; i < n; i++)
      {
         const float s = instanceScale * mScaleJitter[i];
         Mat4 scaled = mPoses[i];
         scaled.m[0] *= s; scaled.m[1] *= s; scaled.m[2] *= s;
         scaled.m[4] *= s; scaled.m[5] *= s; scaled.m[6] *= s;
         scaled.m[8] *= s; scaled.m[9] *= s; scaled.m[10] *= s;
         mTransforms[i] = scaled;
      }
      return;
   }
   const float* b = mPoseShapeModel.m;
   const bool shapeAffine = (b[3] == 0.0f && b[7] == 0.0f && b[11] == 0.0f && b[15] == 1.0f);
   if (shapeAffine)
   {
      for (size_t i = 0; i < n; i++)
      {
         const float s = instanceScale * mScaleJitter[i];
         const float* a = mPoses[i].m;
         Mat4 r;
         const float a00 = a[0] * s, a10 = a[1] * s, a20 = a[2] * s;
         const float a01 = a[4] * s, a11 = a[5] * s, a21 = a[6] * s;
         const float a02 = a[8] * s, a12 = a[9] * s, a22 = a[10] * s;
         r.m[0]  = a00 * b[0]  + a01 * b[1]  + a02 * b[2];
         r.m[1]  = a10 * b[0]  + a11 * b[1]  + a12 * b[2];
         r.m[2]  = a20 * b[0]  + a21 * b[1]  + a22 * b[2];
         r.m[3]  = 0.0f;
         r.m[4]  = a00 * b[4]  + a01 * b[5]  + a02 * b[6];
         r.m[5]  = a10 * b[4]  + a11 * b[5]  + a12 * b[6];
         r.m[6]  = a20 * b[4]  + a21 * b[5]  + a22 * b[6];
         r.m[7]  = 0.0f;
         r.m[8]  = a00 * b[8]  + a01 * b[9]  + a02 * b[10];
         r.m[9]  = a10 * b[8]  + a11 * b[9]  + a12 * b[10];
         r.m[10] = a20 * b[8]  + a21 * b[9]  + a22 * b[10];
         r.m[11] = 0.0f;
         r.m[12] = a00 * b[12] + a01 * b[13] + a02 * b[14] + a[12];
         r.m[13] = a10 * b[12] + a11 * b[13] + a12 * b[14] + a[13];
         r.m[14] = a20 * b[12] + a21 * b[13] + a22 * b[14] + a[14];
         r.m[15] = 1.0f;
         mTransforms[i] = r;
      }
      return;
   }
   for (size_t i = 0; i < n; i++)
   {
      const float s = instanceScale * mScaleJitter[i];
      Mat4 scaled = mPoses[i];
      scaled.m[0] *= s; scaled.m[1] *= s; scaled.m[2] *= s;
      scaled.m[4] *= s; scaled.m[5] *= s; scaled.m[6] *= s;
      scaled.m[8] *= s; scaled.m[9] *= s; scaled.m[10] *= s;
      mTransforms[i] = Mat4::Multiply(scaled, mPoseShapeModel);
   }
}

void InstanceOnPointsNode::SetCopies(std::vector<Mat4> transforms, std::vector<float> colors)
{
   mPlacedByOwner = true;
   mTransforms = std::move(transforms);
   mColors = std::move(colors);
   mInstanceRevision = NextMeshRevision();
   mColorRevision = mInstanceRevision;
}

void InstanceOnPointsNode::CookIfNeeded(int frameId)
{
   if (mPlacedByOwner)
      return;
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   if (auto* p = dynamic_cast<INode*>(pointSource))
      p->CookIfNeeded(frameId);
   if (auto* s = dynamic_cast<INode*>(instanceShape))
      s->CookIfNeeded(frameId);
   if (auto* c = dynamic_cast<INode*>(cloudSource))
      c->CookIfNeeded(frameId);

   // A simulated cloud changes every frame while it is running, so its own
   // revision stamp is what decides dirtiness rather than any parameter here.
   // pointSource and instanceShape get the same treatment for the same
   // reason a triangle count was tried and dropped in GeometryOpNode: a
   // Select or Transform Selected upstream can change which vertices move,
   // or where they end up, without changing how many there are.
   const unsigned long long cloudRevision = cloudSource ? cloudSource->PointCloudRevision() : 0;
   // A cloud wired into `points` moves with no mesh revision (a Transform upstream), so its own stamp counts too.
   const unsigned long long pointRevision =
      pointSource ? pointSource->MeshRevision() ^ (pointSource->PointCloudRevision() * 0x9E3779B97F4A7C15ull) : 0;
   const unsigned long long shapeRevision = instanceShape ? instanceShape->MeshRevision() : 0;
   // Neither source bumps a revision for a pure transform edit (GetModelMatrix
   // is evaluated live, including per-frame animation like spin/beat), so the
   // matrices baked into Rebuild() have to be compared directly to catch that.
   const Mat4 pointModel = pointSource ? pointSource->GetModelMatrix() : Mat4::Identity();
   const Mat4 shapeModel = instanceShape ? instanceShape->GetModelMatrix() : Mat4::Identity();
   const Mat4 cloudModel = cloudSource ? cloudSource->GetModelMatrix() : Mat4::Identity();
   // Whether the cloud is on the GPU can change with no revision (its first
   // cook, INFINITE_GPU_POINTS), and decides which list Rebuild() keeps.
   const bool gpuCloud = cloudSource != nullptr && GpuPointsGL::Enabled() && cloudSource->GetGpuPoints() != nullptr;
   const bool poseDirty = gpuCloud != mGpuCloud ||
      mBuiltPointSource != pointSource || mBuiltShape != instanceShape ||
      mBuiltCloud != (const void*)cloudSource || mBuiltCloudRevision != cloudRevision ||
      mBuiltPointRevision != pointRevision || mBuiltShapeRevision != shapeRevision ||
      !(mBuiltPointModel == pointModel) || !(mBuiltShapeModel == shapeModel) ||
      !(mBuiltCloudModel == cloudModel) || mBuiltMode != pointMode || mBuiltMax != maxPoints ||
      mBuiltScaleRand != scaleRandom ||
      mBuiltRotRand != rotationRandom || mBuiltSeed != seed ||
      mBuiltOffset != normalOffset || mBuiltAlign != alignToNormal;

   const bool scaleDirty = mBuiltScale != instanceScale;
   if (!poseDirty && !scaleDirty)
      return;

   if (!poseDirty && mGpuCloud)
   {
      // GPU vertex shader reads GpuInstanceSizeScale() live every frame;
      // defer the CPU list until a CPU consumer asks.
      mCloudStale = true;
   }
   else if (!poseDirty && mPosesValid)
      ApplyScale();
   else
      Rebuild();
   mInstanceRevision = NextMeshRevision();

   mBuiltPointSource = pointSource;
   mBuiltShape = instanceShape;
   mBuiltCloud = cloudSource;
   mBuiltCloudRevision = cloudRevision;
   mBuiltPointRevision = pointRevision;
   mBuiltShapeRevision = shapeRevision;
   mBuiltPointModel = pointModel;
   mBuiltShapeModel = shapeModel;
   mBuiltCloudModel = cloudModel;
   mBuiltMode = pointMode;
   mBuiltMax = maxPoints;
   mBuiltScale = instanceScale;
   mBuiltScaleRand = scaleRandom;
   mBuiltRotRand = rotationRandom;
   mBuiltSeed = seed;
   mBuiltOffset = normalOffset;
   mBuiltAlign = alignToNormal;
}

// ============================================================== Wrap

const std::vector<std::string>& WrapNode::ModeNames() { return kWrapModeNames; }

WrapNode::Signature WrapNode::CurrentSignature() const
{
   Signature s;
   s.mode = mode;
   s.axis = axis;
   s.radiusOverride = radiusOverride;
   s.radiusScale = radiusScale;
   s.fitAround = fitAround;
   s.offset = offset;
   s.blend = blend;
   s.flat = flatShade;
   s.flip = flipNormals;
   s.source = sourceInput;
   s.target = targetInput;
   s.sourceRevision = sourceInput ? sourceInput->MeshRevision() : 0;
   s.targetRevision = targetInput ? targetInput->MeshRevision() : 0;
   if (InstanceOnPointsNode* targetInstancer = targetInput ? FindInstancer(targetInput) : nullptr)
      s.targetRevision += targetInstancer->InstanceRevision() + (unsigned long long)targetInstancer->InstanceCount();
   s.sourceModel = sourceInput ? sourceInput->GetModelMatrix() : Mat4::Identity();
   s.targetModel = targetInput ? targetInput->GetModelMatrix() : Mat4::Identity();
   s.targetGroup = targetInput ? targetInput->GetInstanceGroupMatrix() : Mat4::Identity();
   return s;
}

float WrapNode::ResolvedRadius() const
{
   if (targetInput == nullptr)
      return radiusOverride;
   Mesh tgt;
   if (InstanceOnPointsNode* targetInstancer = FindInstancer(targetInput))
   {
      tgt = MeshOps::RealizeInstances(targetInput->GetMesh(), ResolveInstanceTransforms(targetInput, targetInstancer), targetInput->GetInstanceGroupMatrix(), &targetInstancer->InstanceColors(), 256);
   }
   else
   {
      tgt = targetInput->GetMesh();
   }
   return MeshOps::WrapRadius(tgt, targetInput->GetModelMatrix(), axis) * radiusScale;
}

const Mesh& WrapNode::GetMesh()
{
   if (sourceInput == nullptr)
   {
      mCookWarning.clear();
      return kEmptyMesh;
   }

   mCookWarning = DescribeGeometryMismatch(sourceInput, GeometryRequirement::kMeshSurface);
   if (mCookWarning.empty())
      mCookWarning = DescribeGeometryMismatch(targetInput, GeometryRequirement::kMeshSurface);

   const Signature sig = CurrentSignature();
   if (mHasBuilt && sig == mBuilt)
      return mCache;

   const Mesh& src = sourceInput->GetMesh();
   const Mat4 srcModel = sourceInput->GetModelMatrix();
   // The target is optional in the bend modes - a radius override alone is
   // enough to bend around nothing - so an empty target is passed straight
   // through to Wrap, which decides whether it can proceed.
   Mesh tgt;
   if (targetInput != nullptr)
   {
      if (InstanceOnPointsNode* targetInstancer = FindInstancer(targetInput))
      {
         tgt = MeshOps::RealizeInstances(targetInput->GetMesh(), ResolveInstanceTransforms(targetInput, targetInstancer), targetInput->GetInstanceGroupMatrix(), &targetInstancer->InstanceColors(), 256);
      }
      else
      {
         tgt = targetInput->GetMesh();
      }
   }
   const Mat4 tgtModel = targetInput ? targetInput->GetModelMatrix() : Mat4::Identity();
   mCache = MeshOps::Wrap(src, srcModel, tgt, tgtModel, mode, offset, blend,
                          radiusOverride, radiusScale, axis, fitAround, flatShade, flipNormals);

   mBuilt = sig;
   mHasBuilt = true;
   mMeshRevision = NextMeshRevision();
   return mCache;
}

unsigned long long WrapNode::MeshRevision()
{
   if (sourceInput == nullptr)
      return 0;
   GetMesh();
   return mMeshRevision;
}

Material WrapNode::GetMaterial() const
{
   if (inheritMaterial && sourceInput != nullptr)
      return sourceInput->GetMaterial();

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

unsigned long long WrapNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int WrapNode::GetSurfaceTexture()
{
   return sourceInput ? sourceInput->GetSurfaceTexture() : 0;
}

void WrapNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(sourceInput))
      upstream->CookIfNeeded(frameId);
   if (auto* upstream = dynamic_cast<INode*>(targetInput))
      upstream->CookIfNeeded(frameId);
}

// ======================================================== Set Color

int PaletteSwatchIndex(size_t index, int offset, int count)
{
   // In 64 bits: index + INT_MAX overflowed int (B-K-037).
   long long swatch = ((long long)(index % (size_t)count) + offset) % count;
   if (swatch < 0)
      swatch += count;
   return (int)swatch;
}

namespace
{
   const std::vector<std::string> kSetColorSourceNames = {
      "Flat", "Position", "Normal", "Index", "Random", "Palette", "Texture"
   };

   // Hashes the swatches a palette source currently offers, so SetColorNode
   // can tell "the palette actually changed" from "nothing changed" the same
   // way DisplacementNode hashes texture pixels - IPaletteSource has no
   // revision stamp of its own to compare against instead.
   unsigned long long HashPalette(IPaletteSource* palette)
   {
      if (palette == nullptr)
         return 0;
      unsigned long long h = 1469598103934665603ull;
      const int count = palette->SwatchCount();
      for (int i = 0; i < count; i++)
      {
         float rgb[3];
         palette->GetSwatch(i, rgb);
         const unsigned char* bytes = reinterpret_cast<const unsigned char*>(rgb);
         for (size_t b = 0; b < sizeof(rgb); b++)
         {
            h ^= bytes[b];
            h *= 1099511628211ull;
         }
      }
      return h;
   }

   void SetColorElement(int source, size_t index, size_t count,
                        const float pos[3], const float normal[3], float u, float v, bool hasUV,
                        const float bboxMin[3], const float bboxMax[3],
                        const float flatColor[3], const float rampA[3], const float rampB[3],
                        float seed, IPaletteSource* palette, int paletteOffset,
                        const std::vector<float>& texPixels, int texW, int texH,
                        float outRgb[3])
   {
      switch (source)
      {
      case SetColorNode::kPosition:
         for (int c = 0; c < 3; c++)
         {
            const float span = bboxMax[c] - bboxMin[c];
            outRgb[c] = (span > 1e-8f) ? (pos[c] - bboxMin[c]) / span : 0.5f;
         }
         break;
      case SetColorNode::kNormal:
         outRgb[0] = normal[0] * 0.5f + 0.5f;
         outRgb[1] = normal[1] * 0.5f + 0.5f;
         outRgb[2] = normal[2] * 0.5f + 0.5f;
         break;
      case SetColorNode::kIndex:
      {
         const float t = (count > 1) ? (float)index / (float)(count - 1) : 0.0f;
         for (int c = 0; c < 3; c++)
            outRgb[c] = rampA[c] + (rampB[c] - rampA[c]) * t;
         break;
      }
      case SetColorNode::kRandom:
         outRgb[0] = Rand01(seed, (int)index * 3 + 0);
         outRgb[1] = Rand01(seed, (int)index * 3 + 1);
         outRgb[2] = Rand01(seed, (int)index * 3 + 2);
         break;
      case SetColorNode::kPalette:
      {
         const int swatchCount = palette ? palette->SwatchCount() : 0;
         if (swatchCount <= 0)
         {
            outRgb[0] = flatColor[0]; outRgb[1] = flatColor[1]; outRgb[2] = flatColor[2];
         }
         else
         {
            palette->GetSwatch(PaletteSwatchIndex(index, paletteOffset, swatchCount), outRgb);
         }
         break;
      }
      case SetColorNode::kTexture:
         if (hasUV && texW > 0 && texH > 0 && (size_t)texW * texH * 4 <= texPixels.size())
         {
            int ix = (int)(u * (float)texW);
            int iy = (int)(v * (float)texH); // row 0 = bottom, matches Displace's texRGBA
            ix = std::max(0, std::min(ix, texW - 1));
            iy = std::max(0, std::min(iy, texH - 1));
            const size_t idx = ((size_t)iy * texW + ix) * 4;
            outRgb[0] = texPixels[idx + 0]; outRgb[1] = texPixels[idx + 1]; outRgb[2] = texPixels[idx + 2];
         }
         else
         {
            outRgb[0] = flatColor[0]; outRgb[1] = flatColor[1]; outRgb[2] = flatColor[2];
         }
         break;
      case SetColorNode::kFlat:
      default:
         outRgb[0] = flatColor[0]; outRgb[1] = flatColor[1]; outRgb[2] = flatColor[2];
         break;
      }
   }
}

const std::vector<std::string>& SetColorNode::SourceNames() { return kSetColorSourceNames; }

SetColorNode::~SetColorNode()
{
   if (mReadFbo != 0)
      glDeleteFramebuffers(1, &mReadFbo);
}

SetColorNode::Signature SetColorNode::CurrentSignature() const
{
   Signature s;
   s.source = source;
   s.flatColor[0] = flatColor[0]; s.flatColor[1] = flatColor[1]; s.flatColor[2] = flatColor[2];
   s.rampA[0] = rampA[0]; s.rampA[1] = rampA[1]; s.rampA[2] = rampA[2];
   s.rampB[0] = rampB[0]; s.rampB[1] = rampB[1]; s.rampB[2] = rampB[2];
   s.seed = seed;
   s.paletteOffset = paletteOffset;
   s.upstream = input;
   s.upstreamMeshRevision = input ? input->MeshRevision() : 0;
   s.upstreamCloudRevision = input ? input->PointCloudRevision() : 0;
   s.texGeneration = mTexGeneration;
   s.paletteHash = (source == kPalette) ? HashPalette(paletteInput) : 0;
   return s;
}

void SetColorNode::Rebuild()
{
   mCache = input ? input->GetMesh() : Mesh();
   const std::vector<Particle>* cloud = input ? input->GetPointCloud() : nullptr;
   mHasPointCache = cloud != nullptr;
   mPointCache = mHasPointCache ? *cloud : std::vector<Particle>();

   if (!mCache.vertices.empty())
   {
      float bboxMin[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
      float bboxMax[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
      if (source == kPosition)
      {
         for (const Vertex& vert : mCache.vertices)
         {
            bboxMin[0] = std::min(bboxMin[0], vert.px); bboxMax[0] = std::max(bboxMax[0], vert.px);
            bboxMin[1] = std::min(bboxMin[1], vert.py); bboxMax[1] = std::max(bboxMax[1], vert.py);
            bboxMin[2] = std::min(bboxMin[2], vert.pz); bboxMax[2] = std::max(bboxMax[2], vert.pz);
         }
      }
      mCache.vertexColor.assign(mCache.vertices.size() * 3, 1.0f);
      const size_t n = mCache.vertices.size();
      for (size_t i = 0; i < n; i++)
      {
         const Vertex& vert = mCache.vertices[i];
         const float pos[3] = { vert.px, vert.py, vert.pz };
         const float normal[3] = { vert.nx, vert.ny, vert.nz };
         float rgb[3];
         SetColorElement(source, i, n, pos, normal, vert.u, vert.v, true, bboxMin, bboxMax,
                         flatColor, rampA, rampB, seed, paletteInput, paletteOffset,
                         mTexPixels, mTexW, mTexH, rgb);
         mCache.vertexColor[i * 3 + 0] = rgb[0];
         mCache.vertexColor[i * 3 + 1] = rgb[1];
         mCache.vertexColor[i * 3 + 2] = rgb[2];
      }
   }
   else
   {
      mCache.vertexColor.clear();
   }

   if (mHasPointCache && !mPointCache.empty())
   {
      float bboxMin[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
      float bboxMax[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
      if (source == kPosition)
      {
         for (const Particle& p : mPointCache)
         {
            bboxMin[0] = std::min(bboxMin[0], p.px); bboxMax[0] = std::max(bboxMax[0], p.px);
            bboxMin[1] = std::min(bboxMin[1], p.py); bboxMax[1] = std::max(bboxMax[1], p.py);
            bboxMin[2] = std::min(bboxMin[2], p.pz); bboxMax[2] = std::max(bboxMax[2], p.pz);
         }
      }
      const size_t n = mPointCache.size();
      for (size_t i = 0; i < n; i++)
      {
         Particle& p = mPointCache[i];
         const float pos[3] = { p.px, p.py, p.pz };
         const float normal[3] = { p.nx, p.ny, p.nz };
         float rgb[3];
         // Particles carry no UV, so Texture has nothing to sample and falls
         // back to the flat colour - the hasUV=false branch in SetColorElement.
         SetColorElement(source, i, n, pos, normal, 0.0f, 0.0f, false, bboxMin, bboxMax,
                         flatColor, rampA, rampB, seed, paletteInput, paletteOffset,
                         mTexPixels, mTexW, mTexH, rgb);
         p.r = rgb[0]; p.g = rgb[1]; p.b = rgb[2];
         p.hasColor = true;
      }
   }
}

const Mesh& SetColorNode::GetMesh()
{
   static const Mesh kEmptySetColorMesh;
   if (input == nullptr)
      return kEmptySetColorMesh;

   const Signature sig = CurrentSignature();
   if (mHasBuilt && sig == mBuilt)
      return mCache;

   Rebuild();
   mBuilt = sig;
   mHasBuilt = true;
   mMeshRevision = NextMeshRevision();
   mCloudRevision = NextMeshRevision();
   return mCache;
}

unsigned long long SetColorNode::MeshRevision()
{
   if (input == nullptr)
      return 0;
   GetMesh();
   return mMeshRevision;
}

const std::vector<Particle>* SetColorNode::GetPointCloud()
{
   if (input == nullptr)
      return nullptr;
   GetMesh(); // shared rebuild path keeps mesh and point cache in sync
   return mHasPointCache ? &mPointCache : nullptr;
}

unsigned long long SetColorNode::PointCloudRevision()
{
   if (input == nullptr)
      return 0;
   GetMesh();
   return mHasPointCache ? mCloudRevision : 0;
}

void SetColorNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(input))
      upstream->CookIfNeeded(frameId);

   if (source == kTexture && mTextureInput.IsConnected())
   {
      const unsigned int tex = mTextureInput.Pull(frameId);
      const int w = mTextureInput.Width();
      const int h = mTextureInput.Height();
      // The readback is a full GPU->CPU copy of the input (tens of ms at
      // 1080p), so it is skipped while the input still carries the revision
      // it was read at. A source that stamps a fresh revision on every pull
      // never matches and keeps reading, with the hash below as its guard.
      const unsigned long long rev = mTextureInput.Revision();
      if (rev != 0 && rev == mTexReadRev && tex == mTexReadTex && w == mTexW && h == mTexH &&
          !mTexPixels.empty())
         return;
      if (tex != 0 && w > 0 && h > 0 &&
          GLUtil::ReadTexturePixels(mReadFbo, tex, w, h, mTexPixels))
      {
         mTexW = w; mTexH = h;
         mTexReadRev = rev;
         mTexReadTex = tex;
      }
      else
      {
         mTexPixels.clear();
         mTexW = mTexH = 0;
         mTexReadRev = 0;
         mTexReadTex = 0;
      }
      const unsigned long long hash = HashFloats(mTexPixels);
      if (!mHasTexHash || hash != mTexHash)
      {
         mTexGeneration++;
         mTexHash = hash;
         mHasTexHash = true;
      }
   }
   else if (mTexW != 0 || mTexH != 0)
   {
      mTexPixels.clear();
      mTexW = mTexH = 0;
      mTexGeneration++;
      mHasTexHash = false;
      mTexReadRev = 0;
      mTexReadTex = 0;
   }
}


// ========================================================= Group 3D bake

namespace
{
   constexpr int kGroupBakeMaxDepth = 8;      // matches Render3DNode's FlattenGeometry
   constexpr size_t kGroupBakeMaxLeaves = 64;
   constexpr size_t kGroupBakeMaxVertices = 600000;
   constexpr int kGroupBakeMaxInstances = 256;

   // Depth-first expansion of nested groups into the sources they hold, bounded
   // twice over so a group patched into itself cannot spin.
   void FlattenGroupLeaves(IGeometrySource* source, int depth, std::vector<IGeometrySource*>& out)
   {
      if (source == nullptr || out.size() >= kGroupBakeMaxLeaves)
         return;
      const int children = source->GroupChildCount();
      if (children > 0)
      {
         // A group past the depth cap (a group patched into itself) is dropped, not kept as a leaf: its
         // GetMesh() is a bake of its own, so keeping it would recurse.
         if (depth < kGroupBakeMaxDepth)
            for (int i = 0; i < children; i++)
               FlattenGroupLeaves(source->GroupChild(i), depth + 1, out);
         return;
      }
      out.push_back(source);
   }

   void HashBytes(unsigned long long& h, const void* data, size_t size)
   {
      const unsigned char* bytes = static_cast<const unsigned char*>(data);
      for (size_t i = 0; i < size; i++)
      {
         h ^= bytes[i];
         h *= 1099511628211ull;
      }
   }
}

bool BakeGroupMesh(IGeometrySource* group, unsigned long long& signature, Mesh& out)
{
   std::vector<IGeometrySource*> leaves;
   FlattenGroupLeaves(group, 0, leaves);
   leaves.erase(std::remove(leaves.begin(), leaves.end(), group), leaves.end()); // an empty group is its own leaf

   // Nothing in a leaf's mesh revision covers its model matrix, its colour or
   // its instancer, so the rebuild gate hashes all of them.
   unsigned long long next = 1469598103934665603ull;
   for (IGeometrySource* leaf : leaves)
   {
      const unsigned long long revision = leaf->MeshRevision();
      const Mat4 model = leaf->GetModelMatrix();
      const Material material = leaf->GetMaterial();
      HashBytes(next, &leaf, sizeof(leaf));
      HashBytes(next, &revision, sizeof(revision));
      HashBytes(next, model.m, sizeof(model.m));
      HashBytes(next, material.color, sizeof(material.color));
      InstanceOnPointsNode* instancer = FindInstancer(leaf);
      if (instancer != nullptr)
      {
         const unsigned long long instanceRevision = instancer->InstanceRevision();
         const Mat4 groupMatrix = leaf->GetInstanceGroupMatrix();
         HashBytes(next, &instanceRevision, sizeof(instanceRevision));
         HashBytes(next, groupMatrix.m, sizeof(groupMatrix.m));
      }
   }
   if (next == signature)
      return false;

   Mesh combined;
   for (IGeometrySource* leaf : leaves)
   {
      if (combined.vertices.size() >= kGroupBakeMaxVertices)
         break;
      const Mesh& mesh = leaf->GetMesh();
      if (mesh.vertices.empty())
         continue;

      Mesh placed;
      InstanceOnPointsNode* instancer = FindInstancer(leaf);
      if (instancer != nullptr && instancer->InstanceCount() > 0)
         placed = MeshOps::RealizeInstances(mesh, ResolveInstanceTransforms(leaf, instancer),
                                            leaf->GetInstanceGroupMatrix(), nullptr,
                                            kGroupBakeMaxInstances);
      else
         placed = MeshOps::Transform(mesh, leaf->GetModelMatrix());

      // Only bake a colour where there is one to carry: a white, colourless
      // child stays colourless, so a group of plain meshes does not grow a
      // vertex-colour array that the thumbnail then has to upload.
      const Material material = leaf->GetMaterial();
      const bool tinted = material.color[0] != 1.0f || material.color[1] != 1.0f ||
                          material.color[2] != 1.0f;
      if (tinted)
      {
         if (placed.vertexColor.empty())
            placed.vertexColor.assign(placed.vertices.size() * 3, 1.0f);
         for (size_t v = 0; v < placed.vertices.size(); v++)
            for (int c = 0; c < 3; c++)
               placed.vertexColor[v * 3 + c] *= material.color[c];
      }
      MeshOps::AppendMesh(combined, placed);
   }

   out = std::move(combined);
   signature = next;
   return true;
}

