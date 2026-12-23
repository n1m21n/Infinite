#pragma once

#include <memory>
#include <string>
#include <vector>

#include "Geometry3DNodes.h"
#include "Mesh.h"

class ModelSourceNode;

// Model 3D's named parts: a STEP file's products, or a glTF's objects with "keep parts" on. Each is its own source
// with a mesh that never changes after the load, so moving one only moves a matrix: Render 3D uploads nothing again
// and its ray tree for the part stays.
namespace ModelParts
{
   constexpr int kSlots = 12;

   // What one name does. An empty name is a free slot. The name may hold * for any letters ("screw*"); upper and
   // lower case are the same. The first slot that fits a part has it.
   struct Slot
   {
      std::string name;
      float move[3] = { 0, 0, 0 };     // in the model's units, along the model's axes
      float turn[3] = { 0, 0, 0 };     // degrees, about the pivot
      float pivot[3] = { 0, 0, 0 };    // from the middle of the part
      bool dress = false;              // use the four below in place of the file's own look
      float color[3] = { 0.82f, 0.83f, 0.86f };
      float metallic = 0.1f, roughness = 0.45f;
   };

   // Whether a part's name fits what a slot (or Material's "part") asks for.
   bool NameFits(const std::string& ask, const std::string& name);

   class Part : public IGeometrySource
   {
   public:
      ModelSourceNode* owner = nullptr;
      std::string name;
      Mesh mesh;                    // in the node's mesh space, after the fit
      float centre[3] = { 0, 0, 0 };   // of every piece with this name
      bool hasLook = false;         // the file gives a colour
      float color[3] = { 0.8f, 0.8f, 0.8f };
      float opacity = 1.0f, metallic = -1.0f, roughness = -1.0f; // below 0: the node's own
      unsigned long long revision = 0;

      Mat4 pose;                    // set by the node (ModelSourceNode::SyncParts)
      const Slot* slot = nullptr;

      const Mesh& GetMesh() override;
      unsigned long long MeshRevision() override;
      Mat4 GetModelMatrix() const override;
      Material GetMaterial() const override;
      // `m` with the file's own look over it, no slot.
      Material GetMaterialOfFile(Material m) const;
      unsigned long long MaterialRevision() const override;
      unsigned int GetSurfaceTexture() override;
      unsigned long long SurfaceTextureRevision() const override;
      const char* PartName() const override { return name.c_str(); }

   private:
      Mesh mPlain;                  // the mesh without the file's face colours, while a slot dresses it
      unsigned long long mPlainRevision = 0;
      mutable unsigned long long mMaterialRevision = 0;
      mutable size_t mLastMaterialHash = 0;
   };
}
