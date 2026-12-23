#include "TreeNode.h"

#include <algorithm>

const std::vector<std::string>& TreeNode::SpeciesNames()
{
   static const std::vector<std::string> kNames = { "oak", "pine", "birch" };
   return kNames;
}

Material TreePart::Bark(const float color[3], float roughness)
{
   Material m;
   for (int k = 0; k < 3; k++)
      m.color[k] = color[k];
   m.metallic = 0.0f;
   m.roughness = roughness;
   return m;
}

Material TreePart::Leaves(const float color[3], float through)
{
   Material m = Bark(color, 0.55f);   // leaves have a dull wax shine
   m.translucency = std::clamp(through, 0.0f, 1.0f);
   return m;
}

void TreeNode::Rebuild()
{
   Tree::Settings want;
   want.species = std::clamp(species, 0, (int)SpeciesNames().size() - 1);
   want.seed = seed;
   want.height = std::max(height, 1e-3f);
   want.spread = spread; want.density = density; want.gnarl = gnarl; want.bare = bare;
   want.leaves = leaves; want.leafSize = leafSize; want.sides = std::clamp(sides, 3, 64);
   if (mWood.mesh.vertices.empty() || !(want == mBuilt))
   {
      Tree::Grown grown;
      Tree::Build(want, grown);
      mWood.mesh = std::move(grown.wood);
      mLeaves.mesh = std::move(grown.foliage);
      mLeafCount = grown.leafCount;
      mWood.Changed();
      mLeaves.Changed();
      mBuilt = want;
   }
   mWood.material = TreePart::Bark(bark, roughness);
   mLeaves.material = TreePart::Leaves(leaf, through);
   mWood.place = mLeaves.place = Mat4::Multiply(Mat4::Translation(posX, posY, posZ), Mat4::RotationY(turn * 3.14159265f / 180.0f));
}

void TreeNode::CookIfNeeded(int) { Rebuild(); }

const Mesh& TreeNode::GetMesh()
{
   static const Mesh kEmpty;
   if (bypassed)
      return kEmpty; // nothing to pass through, so nothing comes out
   MeshRevision();
   return mBaked;
}

unsigned long long TreeNode::MeshRevision()
{
   if (bypassed)
      return 0;
   Rebuild();
   if (BakeGroupMesh(this, mSignature, mBaked) || mRevision == 0)
      mRevision = NextMeshRevision();
   return mRevision;
}
