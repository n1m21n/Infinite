#include "ModelParts.h"

#include <cctype>

#include "ModelSourceNode.h"

namespace ModelParts
{
   bool NameFits(const std::string& ask, const std::string& name)
   {
      auto low = [](char c) { return (char)std::tolower((unsigned char)c); };
      size_t a = 0, n = 0, star = std::string::npos, from = 0;
      while (n < name.size())
      {
         if (a < ask.size() && ask[a] == '*') { star = a++; from = n; }
         else if (a < ask.size() && low(ask[a]) == low(name[n])) { a++; n++; }
         else if (star != std::string::npos) { a = star + 1; n = ++from; }
         else return false;
      }
      while (a < ask.size() && ask[a] == '*')
         a++;
      return a == ask.size();
   }

   const Mesh& Part::GetMesh()
   {
      static const Mesh kNone;
      if (owner->bypassed)
         return kNone;
      owner->SyncParts();
      if (slot == nullptr || !slot->dress || !mesh.HasVertexColor())
         return mesh;
      if (mPlainRevision == 0)
      {
         mPlain = mesh;
         mPlain.vertexColor.clear();
         mPlainRevision = NextMeshRevision();
      }
      return mPlain;
   }

   unsigned long long Part::MeshRevision()
   {
      if (owner->bypassed)
         return 0;
      return &GetMesh() == &mesh ? revision : mPlainRevision;
   }

   Mat4 Part::GetModelMatrix() const
   {
      owner->SyncParts();
      return Mat4::Multiply(owner->GetModelMatrix(), pose);
   }

   Material Part::GetMaterialOfFile(Material m) const
   {
      if (hasLook)
      {
         std::copy(color, color + 3, m.color);
         m.opacity *= opacity;
         if (metallic >= 0.0f) m.metallic = metallic;
         if (roughness >= 0.0f) m.roughness = roughness;
      }
      return m;
   }

   Material Part::GetMaterial() const
   {
      owner->SyncParts();
      Material m = GetMaterialOfFile(owner->GetMaterial());
      if (slot != nullptr && slot->dress)
      {
         std::copy(slot->color, slot->color + 3, m.color);
         m.metallic = slot->metallic;
         m.roughness = slot->roughness;
      }
      return m;
   }

   unsigned long long Part::MaterialRevision() const { return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash); }
   unsigned int Part::GetSurfaceTexture() { return owner->GetSurfaceTexture(); }
   unsigned long long Part::SurfaceTextureRevision() const { return owner->SurfaceTextureRevision(); }
}
