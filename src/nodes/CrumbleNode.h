#pragma once

// Crumble: says which part of a shape is solid, which is rough and which has fallen apart into grains.
// Geometry passes through untouched; Render 3D's path tracer finds this node on the chain and draws the
// grain surface (core/GrainSurface.h) instead of the triangles. Raster, the 3D View and every mesh node
// see the plain shape.

#include <algorithm>
#include <string>
#include <vector>

#include "Geometry3DNodes.h"
#include "GrainSurface.h"
#include "INode.h"
#include "Mesh.h"

class CrumbleNode : public INode, public IGeometrySource
{
public:
   static INode* Create() { return new CrumbleNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override { return input ? input->MeshRevision() : 0; }
   Mat4 GetModelMatrix() const override { return input ? input->GetModelMatrix() : Mat4::Identity(); }
   Material GetMaterial() const override { return input ? input->GetMaterial() : Material(); }
   unsigned long long MaterialRevision() const override
   {
      return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
   }
   MappingTransform GetMappingTransform() const override { return input ? input->GetMappingTransform() : MappingTransform(); }
   unsigned long long MappingRevision() const override
   {
      return ComputeContentRevision(GetMappingTransform(), mMappingRevision, mLastMappingHash);
   }
   unsigned int GetSurfaceTexture() override { return input ? input->GetSurfaceTexture() : 0; }
   unsigned int GetMaterialTexture(int map) override { return input ? input->GetMaterialTexture(map) : 0; }
   unsigned long long SurfaceTextureRevision() const override { return input ? input->SurfaceTextureRevision() : 0; }
   IGeometrySource* PassthroughSource() const override { return input; }
   const std::vector<Particle>* GetPointCloud() override { return input ? input->GetPointCloud() : nullptr; }
   unsigned long long PointCloudRevision() override { return input ? input->PointCloudRevision() : 0; }
   const Polyline* GetCurve() override { return input ? input->GetCurve() : nullptr; }
   unsigned long long CurveStamp() override { return input ? input->CurveStamp() : 0; }
   float PointBaseSize() const override { return input ? input->PointBaseSize() : 1.0f; }
   Mat4 GetInstanceGroupMatrix() const override { return input ? input->GetInstanceGroupMatrix() : Mat4::Identity(); }
   const std::vector<unsigned char>* InstanceSelection() const override { return input ? input->InstanceSelection() : nullptr; }
   unsigned long long InstanceSelectionRevision() const override { return input ? input->InstanceSelectionRevision() : 0; }
   const std::vector<Mat4>* InstanceTransformOverride() const override
   {
      return input ? input->InstanceTransformOverride() : nullptr;
   }
   const std::string& CookWarning() const override { return mCookWarning; }

   INode* BypassSource() override { return dynamic_cast<INode*>(input); }
   IGeometrySource* input = nullptr;
   IGeometrySource** GeometryInputSlot(int slot) override { return slot == 0 ? &input : nullptr; }
   const char* InputLabel(int) const override { return "geo"; }
   size_t TriangleCount() const;

   static const std::vector<std::string>& FromNames();

   // The settings with every value held to its range: a cable can push a member anywhere.
   Grain::Knobs Knobs() const;
   // Changes exactly when the traced picture of the grains would.
   unsigned long long GrainStamp() const;
   // The Crumble node on this source's passthrough chain, the nearest one, or nullptr.
   static CrumbleNode* Find(IGeometrySource* source);

   float grain = 0.018f;
   float crumble = 0.5f;
   int from = Grain::kTop;
   float edge = 0.45f;
   float scatter = 0.05f;
   float thin = 1.1f;
   float fall = 0.0f;
   float rough = 0.004f;
   float fine = 0.0f;
   float patchy = 0.25f;
   int seed = 1;
   float grainColor[3] = { 0.76f, 0.60f, 0.40f };
   float tint = 0.0f;       // how much the loose grains take grainColor
   float speckle = 0.25f;   // grain to grain brightness differences
   float grainRough = 0.8f; // roughness the loose grains take

   void VisitParams(ParamVisitor& v) override
   {
      v.Float("grain", grain); v.Float("crumble", crumble); v.Int("from", from);
      v.Float("edge", edge); v.Float("scatter", scatter); v.Float("thin", thin);
      v.Float("fall", fall); v.Float("rough", rough); v.Float("fine", fine);
      v.Float("patchy", patchy); v.Int("seed", seed);
      v.Color("grainColor", grainColor); v.Float("tint", tint);
      v.Float("speckle", speckle); v.Float("grainRough", grainRough);
   }

private:
   Mesh mEmpty;
   std::string mCookWarning;
   int mLastCookFrame = -1;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   mutable unsigned long long mMappingRevision = 0;
   mutable size_t mLastMappingHash = 0;
};
