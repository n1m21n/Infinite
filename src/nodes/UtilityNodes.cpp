#include "UtilityNodes.h"
#include "Group3DNode.h"
#include "ModelParts.h"
#include "FieldPixelNode.h"
#include "ShadeNodes.h"
#include "field/MaterialRegistry.h"
#include "field/FieldIR.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "Transport.h"

namespace
{
   const Mesh kEmptyMesh;
   const std::vector<std::string> kModeNames = { "Vertices", "Edges", "Faces" };
   const std::vector<std::string> kJoinModeNames = { "Merge", "Union", "Intersect", "Difference" };
}

// ===================================================================== Null 3D

const Mesh& Null3DNode::GetMesh()
{
   return input ? input->GetMesh() : mEmpty;
}

size_t Null3DNode::TriangleCount() const
{
   if (input == nullptr)
      return 0;
   return const_cast<IGeometrySource*>(input)->GetMesh().indices.size() / 3;
}

void Null3DNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(input))
      upstream->CookIfNeeded(frameId);
}

// ==================================================================== Material

const Mesh& MaterialNode::GetMesh()
{
   return input ? input->GetMesh() : mEmpty;
}

size_t MaterialNode::TriangleCount() const
{
   if (input == nullptr)
      return 0;
   return const_cast<IGeometrySource*>(input)->GetMesh().indices.size() / 3;
}

namespace
{
   // One part of a model under a Material: the part as it is, or in the material when the name fits.
   class DressedPart : public GroupPlacedChild
   {
   public:
      MaterialNode* look = nullptr; // nullptr: not this part
      const Mesh& GetMesh() override
      {
         const Mesh& m = src->GetMesh();
         if (look == nullptr || !m.HasVertexColor())
            return m;
         // Face colours from the file would show in place of the material's.
         if (const unsigned long long rev = src->MeshRevision(); rev != mPlainOf)
         {
            mPlainOf = rev;
            mPlain = m;
            mPlain.vertexColor.clear();
            mPlainRevision = NextMeshRevision();
         }
         return mPlain;
      }
      unsigned long long MeshRevision() override { return &GetMesh() == &mPlain ? mPlainRevision : src->MeshRevision(); }
      Material GetMaterial() const override { return Top()->GetMaterial(); }
      unsigned long long MaterialRevision() const override { return Top()->MaterialRevision(); }
      unsigned int GetSurfaceTexture() override { return Top()->GetSurfaceTexture(); }
      unsigned int GetMaterialTexture(int map) override { return Top()->GetMaterialTexture(map); }
      unsigned long long SurfaceTextureRevision() const override { return Top()->SurfaceTextureRevision(); }
      int MaterialWrap() const override { return Top()->MaterialWrap(); }

   private:
      IGeometrySource* Top() const { return look != nullptr ? static_cast<IGeometrySource*>(look) : src; }
      Mesh mPlain;
      unsigned long long mPlainOf = ~0ull, mPlainRevision = 0;
   };
}

IGeometrySource* MaterialNode::GroupChild(int index) const
{
   IGeometrySource* child = HasNamedParts() ? input->GroupChild(index) : nullptr;
   if (child == nullptr || bypassed)
      return child;
   if ((int)mDressedParts.size() <= index)
      mDressedParts.resize((size_t)index + 1);
   if (!mDressedParts[(size_t)index])
      mDressedParts[(size_t)index] = std::make_unique<DressedPart>();
   auto* p = static_cast<DressedPart*>(mDressedParts[(size_t)index].get());
   p->src = child;
   p->place = Mat4::Identity();
   const char* name = child->PartName();
   p->look = part.empty() || (name != nullptr && ModelParts::NameFits(part, name)) ? const_cast<MaterialNode*>(this) : nullptr;
   return p;
}

Material MaterialNode::GetMaterial() const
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
   m.coatIor = coatIor;
   std::memcpy(m.coatTint, coatTint, 12);
   std::memcpy(m.specularTint, specularTint, 12);
   m.diffuseRoughness = diffuseRoughness;
   m.holdout = holdout;
   m.shadowCatcher = shadowCatcher;
   m.subsurface = subsurface;
   m.subsurfaceColor[0] = subsurfaceColor[0];
   m.subsurfaceColor[1] = subsurfaceColor[1];
   m.subsurfaceColor[2] = subsurfaceColor[2];
   m.subsurfaceRadius = subsurfaceRadius;
   m.translucency = translucency;
   m.sheen = sheen;
   m.sheenColor[0] = sheenColor[0];
   m.sheenColor[1] = sheenColor[1];
   m.sheenColor[2] = sheenColor[2];
   m.sheenRoughness = sheenRoughness;
   m.sheenDirection = sheenDirection;
   m.iridescence = iridescence;
   m.iridescenceIor = iridescenceIor;
   m.iridescenceThickness = iridescenceThickness;
   m.anisotropy = anisotropy;
   m.anisotropyRotation = anisotropyRotation;
   m.dispersion = dispersion;
   m.alphaCutoff = alphaCutoff;
   m.textureAlpha = textureAlpha;
   m.opacityMapped = mMaps[kMapOpacity].Resolved() != nullptr;
   std::vector<ShadeOutput> outs;
   if (auto* fp = dynamic_cast<FieldPixelNode*>(mField.Resolved()))
   {
      m.fieldProgram = fp->MaterialProgramId();
      fp->MaterialParams(m.fieldParams);
      if (m.fieldProgram != 0 && Field::MaterialProgramSeeThrough(m.fieldProgram))
         m.opacityMapped = true;
   }
   else if (dynamic_cast<const MaterialNode*>(layer) != nullptr || ShadeOutputs(outs))
   {
      ComposeLayered(m);
   }
   m.normalStrength = normalStrength;
   m.detailScale = detailScale;
   m.detailStrength = detailStrength;
   m.normalBump = normalBump ? 1 : 0;
   m.hair = model == 1 ? 1 + std::clamp(hairColour, 0, 1) : 0;
   m.melanin = melanin;
   m.melaninRedness = melaninRedness;
   std::memcpy(m.hairTint, hairTint, sizeof(hairTint));
   m.radialRoughness = radialRoughness;
   m.hairShift = hairShift;
   m.microSurface = std::clamp(microSurface, 0, 5);
   m.microSize = microSize;
   m.microStrength = microStrength;
   m.edgeRadius = edgeRadius;
   return m;
}

// ---- Row 4.1: layers. One Material-domain program: this material's own Shade outputs, then each layer's surface
// (its knobs as live params, its pictures as img() slots, its Shade chains inline) blended in by its mask.
namespace
{
   std::string Num(float v)
   {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%.7g", (double)v);
      std::string r = buf;
      if (r.find_first_of(".eEn") == std::string::npos) r += ".0";
      return r;
   }
   float Lin(float c)
   {
      c = std::max(c, 0.0f);
      return c < 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
   }
}

struct MaterialNode::LayerSurf
{
   std::string base, rough, metal, em, nrm, op, h; // nrm, op, h empty: the plain default
};

struct MaterialNode::LayerBuild
{
   ShadeBuild b;
   std::string decl;
   std::vector<float> values;
   std::vector<std::pair<unsigned int, unsigned long long>> raw; // pictures after the Shade Image ones
   int n = 0;
   std::string Var(const std::string& prefix, const std::string& expr)
   {
      const std::string name = prefix + "_" + std::to_string(n++);
      b.body += name + " = " + expr + "\n";
      return name;
   }
   std::string Param(const std::string& name, float v, float lo, float hi)
   {
      v = std::clamp(v, lo, hi);
      // The default is the range's low end, never v: the source stays the same text as the knob moves (live, row 3.4).
      decl += "param float " + name + " = " + Num(lo) + " [" + Num(lo) + ", " + Num(hi) + "];\n";
      values.push_back(v);
      return name;
   }
   std::string Raw(const ImageCable& c)
   {
      const unsigned int t = c.Texture();
      size_t k = 0;
      while (k < raw.size() && raw[k].first != t) k++;
      if (k == raw.size()) raw.push_back({ t, c.Revision() });
      return "@R" + std::to_string(k) + "@";
   }
   // The heights the Shade Bumps emitted since `from` add up to, removed from the shared list.
   std::string TakeHeights(size_t from)
   {
      std::string sum;
      for (size_t i = from; i < b.heights.size(); i++) sum += (sum.empty() ? "" : " + ") + b.heights[i];
      b.heights.resize(std::min(from, b.heights.size()));
      return sum;
   }
};

std::string MaterialNode::EmitLayerMask(const MaterialNode& L, const std::string& p, LayerBuild& lb) const
{
   std::string m = "1.0";
   if (dynamic_cast<const ShadeNode*>(L.mLayerMask.Resolved()))
      m = lb.b.Input(L.mLayerMask, "vec3(1.0)") + ".x";
   else if (L.mLayerMask.Resolved() != nullptr)
      m = lb.Var(p + "mk", "img(" + lb.Raw(L.mLayerMask) + ", UV)") + ".x";
   const std::string mix = lb.Param(p + "mix", L.layerMix, 0.0f, 1.0f);
   return lb.Var(p + "m", "clamp(" + m + " * " + mix + ", 0.0, 1.0)");
}

MaterialNode::LayerSurf MaterialNode::EmitLayer(const MaterialNode& L, const std::string& p, int depth, LayerBuild& lb) const
{
   LayerSurf s;
   const size_t h0 = lb.b.heights.size();
   auto shade = [&](const ImageCable& c) { return dynamic_cast<const ShadeNode*>(c.Resolved()) != nullptr; };
   auto pic = [&](const ImageCable& c) { return c.Resolved() != nullptr && !shade(c); };
   s.base = lb.Var(p + "b", "vec3(" + lb.Param(p + "cr", Lin(L.color[0]), 0, 1) + ", " + lb.Param(p + "cg", Lin(L.color[1]), 0, 1) +
                                 ", " + lb.Param(p + "cb", Lin(L.color[2]), 0, 1) + ")");
   s.rough = lb.Param(p + "ro", L.roughness, 0, 1);
   s.metal = lb.Param(p + "me", L.metallic, 0, 1);
   s.em = lb.Var(p + "e", "vec3(" + lb.Param(p + "er", Lin(L.emissionColor[0]) * L.emission, 0, 1000) + ", " +
                             lb.Param(p + "eg", Lin(L.emissionColor[1]) * L.emission, 0, 1000) + ", " +
                             lb.Param(p + "eb", Lin(L.emissionColor[2]) * L.emission, 0, 1000) + ")");
   if (L.opacity < 1.0f) s.op = lb.Param(p + "op", L.opacity, 0, 1);
   const ImageCable& albedo = L.mMaps[kMapAlbedo];
   if (shade(L.mField)) s.base = lb.b.Input(L.mField, s.base);
   else if (shade(albedo)) s.base = lb.b.Input(albedo, s.base);
   else if (pic(albedo))
   {
      const std::string c = lb.Var(p + "ca", "imgc(" + lb.Raw(albedo) + ", UV)");
      s.base = lb.Var(p + "b", s.base + " * vec3(" + c + ".x, " + c + ".y, " + c + ".z)");
   }
   auto scalar = [&](int map, std::string& v, const std::string& own)
   {
      const ImageCable& c = L.mMaps[map];
      if (shade(c)) v = lb.b.Input(c, "vec3(0.0)") + ".x";
      else if (pic(c)) v = lb.Var(p + "s", own + " * img(" + lb.Raw(c) + ", UV).x");
   };
   scalar(kMapRoughness, s.rough, s.rough);
   scalar(kMapMetallic, s.metal, s.metal);
   scalar(kMapOpacity, s.op, s.op.empty() ? std::string("1.0") : s.op);
   const ImageCable& em = L.mMaps[kMapEmission];
   if (shade(em)) s.em = lb.b.Input(em, s.em);
   else if (pic(em))
   {
      const std::string c = lb.Var(p + "ce", "imgc(" + lb.Raw(em) + ", UV)");
      s.em = lb.Var(p + "e", s.em + " * vec3(" + c + ".x, " + c + ".y, " + c + ".z)");
   }
   const ImageCable& nm = L.mMaps[kMapNormal];
   if (shade(nm)) s.nrm = lb.b.Input(nm, "vec3(0.0, 0.0, 1.0)");
   else if (pic(nm) && !L.normalBump)
   {
      const std::string c = lb.Var(p + "cn", "img(" + lb.Raw(nm) + ", UV)"), k = lb.Param(p + "ns", L.normalStrength, 0, 8);
      s.nrm = lb.Var(p + "n", "normalize(vec3((" + c + ".x * 2.0 - 1.0) * " + k + ", (" + c + ".y * 2.0 - 1.0) * " + k + ", " +
                                 c + ".z * 2.0 - 1.0))");
   }
   const std::string hs = lb.TakeHeights(h0);
   if (!hs.empty()) s.h = lb.Var(p + "h", hs);
   const auto* LL = dynamic_cast<const MaterialNode*>(L.layer);
   if (LL && LL != &L && LL != this && depth < 3)
   {
      const LayerSurf u = EmitLayer(*LL, p + "l", depth + 1, lb);
      const std::string m = EmitLayerMask(L, p, lb);
      s = [&]
      {
         LayerSurf r;
         auto mix3 = [&](const std::string& a, const std::string& b) { return "mix(" + a + ", " + b + ", vec3(" + m + "))"; };
         auto mix1 = [&](const std::string& a, const std::string& b) { return "mix(" + a + ", " + b + ", " + m + ")"; };
         r.base = lb.Var(p + "b", mix3(s.base, u.base));
         r.rough = lb.Var(p + "r", mix1(s.rough, u.rough));
         r.metal = lb.Var(p + "t", mix1(s.metal, u.metal));
         r.em = lb.Var(p + "e", mix3(s.em, u.em));
         if (!s.nrm.empty() || !u.nrm.empty())
            r.nrm = lb.Var(p + "n", "normalize(" + mix3(s.nrm.empty() ? "vec3(0.0, 0.0, 1.0)" : s.nrm, u.nrm.empty() ? "vec3(0.0, 0.0, 1.0)" : u.nrm) + ")");
         if (!s.op.empty() || !u.op.empty())
            r.op = lb.Var(p + "o", mix1(s.op.empty() ? "1.0" : s.op, u.op.empty() ? "1.0" : u.op));
         if (!s.h.empty() || !u.h.empty())
            r.h = lb.Var(p + "h", mix1(s.h.empty() ? "0.0" : s.h, u.h.empty() ? "0.0" : u.h));
         return r;
      }();
   }
   return s;
}

bool MaterialNode::ComposeLayered(Material& m) const
{
   // Generated normalises by the object-space bounds of the mesh this material wraps.
   const unsigned long long rev = input ? input->MeshRevision() : 0;
   if (input && rev != mShadeBoundsRev)
   {
      mShadeBoundsRev = rev;
      const Mesh& mesh = input->GetMesh();
      if (!mesh.vertices.empty())
      {
         const Vertex& v0 = mesh.vertices[0];
         mShadeLo[0] = mShadeHi[0] = v0.px; mShadeLo[1] = mShadeHi[1] = v0.py; mShadeLo[2] = mShadeHi[2] = v0.pz;
         for (const Vertex& v : mesh.vertices)
         {
            mShadeLo[0] = std::min(mShadeLo[0], v.px); mShadeHi[0] = std::max(mShadeHi[0], v.px);
            mShadeLo[1] = std::min(mShadeLo[1], v.py); mShadeHi[1] = std::max(mShadeHi[1], v.py);
            mShadeLo[2] = std::min(mShadeLo[2], v.pz); mShadeHi[2] = std::max(mShadeHi[2], v.pz);
         }
      }
   }
   std::string err, src;
   std::vector<std::pair<unsigned int, unsigned long long>> pics;
   std::vector<float> values;
   const auto* L = dynamic_cast<const MaterialNode*>(layer);
   if (L == this) L = nullptr;
   std::vector<ShadeOutput> outs;
   ShadeOutputs(outs);
   if (!L)
   {
      std::vector<const ShadeNode*> images;
      src = ComposeShadeProgram(outs, mShadeLo, mShadeHi, err, &images);
      for (const ShadeNode* n : images) pics.push_back({ n->ShadeImageTexture(), n->ShadeImageRevision() });
   }
   else
   {
      LayerBuild lb;
      for (int i = 0; i < 3; i++) { lb.b.lo[i] = mShadeLo[i]; lb.b.hi[i] = mShadeHi[i]; }
      lb.b.depth = 1;
      // This material's own Shade outputs first, exactly as ComposeShadeProgram writes them.
      for (const ShadeOutput& o : outs)
      {
         if (!o.node) continue;
         auto it = lb.b.vars.find(o.node);
         std::string v = it != lb.b.vars.end() ? it->second : o.node->Emit(lb.b);
         lb.b.vars[o.node] = v;
         const std::string ch = o.channel;
         const bool sc = ch == "roughness" || ch == "metallic" || ch == "opacity";
         lb.b.body += ch + " = " + v + (sc ? ".x" : "") + "\n";
      }
      const std::string ownH = lb.TakeHeights(0);
      const LayerSurf u = EmitLayer(*L, "ly1", 1, lb);
      const std::string mk = EmitLayerMask(*this, "ly0", lb);
      std::string& out = lb.b.body;
      out += "base = mix(base, " + u.base + ", vec3(" + mk + "))\n";
      out += "roughness = mix(roughness, " + u.rough + ", " + mk + ")\n";
      out += "metallic = mix(metallic, " + u.metal + ", " + mk + ")\n";
      out += "emission = mix(emission, " + u.em + ", vec3(" + mk + "))\n";
      if (!u.nrm.empty()) out += "normal = normalize(mix(normal, " + u.nrm + ", vec3(" + mk + ")))\n";
      if (!u.op.empty() || mMaps[kMapOpacity].Resolved() || opacity < 1.0f)
         out += "opacity = mix(opacity, " + (u.op.empty() ? std::string("1.0") : u.op) + ", " + mk + ")\n";
      if (!u.h.empty() || !ownH.empty())
         out += "height = mix(" + (ownH.empty() ? std::string("0.0") : ownH) + ", " + (u.h.empty() ? std::string("0.0") : u.h) + ", " + mk + ")\n";
      err = lb.b.error;
      const size_t nShade = lb.b.images.size();
      if (err.empty() && nShade + lb.raw.size() > 4) err = "a material and its layers read at most four pictures";
      if (err.empty())
      {
         src = lb.decl + out;
         for (size_t k = 0; k < lb.raw.size(); k++)
         {
            const std::string tok = "@R" + std::to_string(k) + "@", slot = Num((float)(nShade + k));
            for (size_t at = src.find(tok); at != std::string::npos; at = src.find(tok, at)) src.replace(at, tok.size(), slot);
         }
         for (const ShadeNode* n : lb.b.images) pics.push_back({ n->ShadeImageTexture(), n->ShadeImageRevision() });
         for (const auto& r : lb.raw) pics.push_back(r);
         values = lb.values;
      }
   }
   for (size_t k = 0; k < pics.size() && k < 4; k++)
   {
      m.fieldImage[k] = pics[k].first;
      m.fieldImageRev[k] = (unsigned int)pics[k].second;
   }
   // Knobs past the 16 live ones are baked, so a change there is a new program (row 3.4).
   const bool tailMoved = values.size() > (size_t)Field::kMaterialLiveParams &&
                          (mShadeValues.size() != values.size() ||
                           !std::equal(values.begin() + Field::kMaterialLiveParams, values.end(), mShadeValues.begin() + Field::kMaterialLiveParams));
   if (src != mShadeSource || tailMoved)
   {
      mShadeSource = src;
      std::string rerr;
      mShadeProgram = src.empty() ? 0 : Field::RegisterMaterialProgram(src, values, rerr);
      if (!rerr.empty()) err = rerr;
   }
   mShadeValues = values;
   if (!err.empty())
      fprintf(stderr, "[Material] shading chain: %s\n", err.c_str());
   for (size_t i = 0; i < values.size() && i < (size_t)Field::kMaterialLiveParams; i++) m.fieldParams[i] = values[i];
   m.fieldProgram = mShadeProgram;
   if (m.fieldProgram != 0 && Field::MaterialProgramSeeThrough(m.fieldProgram))
      m.opacityMapped = true;
   return m.fieldProgram != 0;
}

unsigned long long MaterialNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int MaterialNode::GetSurfaceTexture()
{
   return GetMaterialTexture(kMapAlbedo);
}

bool MaterialNode::ShadeOutputs(std::vector<ShadeOutput>& outs) const
{
   outs.clear();
   const ShadeNode* base = dynamic_cast<const ShadeNode*>(mField.Resolved());
   if (!base) base = dynamic_cast<const ShadeNode*>(mMaps[kMapAlbedo].Resolved());
   if (base) outs.push_back({ "base", base });
   static const struct { int map; const char* channel; } kPins[] = {
      { kMapRoughness, "roughness" }, { kMapMetallic, "metallic" }, { kMapNormal, "normal" },
      { kMapEmission, "emission" },   { kMapOpacity, "opacity" },
   };
   for (const auto& p : kPins)
      if (auto* n = dynamic_cast<const ShadeNode*>(mMaps[p.map].Resolved())) outs.push_back({ p.channel, n });
   return !outs.empty();
}

unsigned int MaterialNode::GetMaterialTexture(int map)
{
   if (map < 0 || map >= kMapCount)
      return 0;
   // Its own map wins when one is patched in; otherwise whatever the upstream
   // shape already carried passes through untouched.
   // A map pin whose source is bypassed counts as unpatched.
   if (mMaps[map].Resolved() != nullptr)
      return mMaps[map].Texture();
   return input ? input->GetMaterialTexture(map) : 0;
}

unsigned long long MaterialNode::SurfaceTextureRevision() const
{
   if (mMaps[kMapAlbedo].Resolved() != nullptr)
      return mMaps[kMapAlbedo].Revision();
   return input ? input->SurfaceTextureRevision() : 0;
}

void MaterialNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(input))
      upstream->CookIfNeeded(frameId);
   for (int map = 0; map < kMapCount; map++)
      if (mMaps[map].IsConnected())
         mMaps[map].Pull(frameId);
   if (mField.IsConnected())
      mField.Pull(frameId);
   if (mLayerMask.IsConnected())
      mLayerMask.Pull(frameId);
   if (auto* l = dynamic_cast<INode*>(layer); l && l != this)
      l->CookIfNeeded(frameId);
}

// ==================================================================== Mapping

namespace
{
   const std::vector<std::string> kMapSpaceNames = { "UV", "Generated", "Object" };
}

const std::vector<std::string>& MappingNode::SpaceNames() { return kMapSpaceNames; }

const Mesh& MappingNode::GetMesh()
{
   return input ? input->GetMesh() : mEmpty;
}

size_t MappingNode::TriangleCount() const
{
   if (input == nullptr)
      return 0;
   return const_cast<IGeometrySource*>(input)->GetMesh().indices.size() / 3;
}

MappingTransform MappingNode::GetMappingTransform() const
{
   MappingTransform t;
   t.space = space;
   t.translate[0] = translateX; t.translate[1] = translateY; t.translate[2] = translateZ;
   const float d2r = 3.14159265f / 180.0f;
   t.rotate[0] = rotateX * d2r; t.rotate[1] = rotateY * d2r; t.rotate[2] = rotateZ * d2r;
   t.scale[0] = scaleX; t.scale[1] = scaleY; t.scale[2] = scaleZ;
   t.triplanarBlend = triplanarBlend;
   t.breakup = breakup;
   return t;
}

unsigned long long MappingNode::MappingRevision() const
{
   return ComputeContentRevision(GetMappingTransform(), mMappingRevision, mLastMappingHash);
}

void MappingNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(input))
      upstream->CookIfNeeded(frameId);
}

// =============================================================== Join Geometry

const std::vector<std::string>& JoinGeometryNode::ModeNames() { return kJoinModeNames; }

int JoinGeometryNode::ConnectedCount() const
{
   int count = 0;
   for (int i = 0; i < kSlots; i++)
      if (inputs[i] != nullptr)
         count++;
   return count;
}

void JoinGeometryNode::RebuildIfNeeded()
{
   // Inputs that are not surfaces contribute nothing; say so instead of
   // skipping them silently.
   mCookWarning.clear();
   for (int i = 0; i < kSlots && mCookWarning.empty(); i++)
      mCookWarning = DescribeGeometryMismatch(inputs[i], GeometryRequirement::kMeshSurface);
   if (mCookWarning.empty() && mBooleanOver)
      mCookWarning = "Boolean too complex for these inputs (thousands of crossing faces): kept the first input unchanged";

   auto sameMatrix = [](const Mat4& a, const Mat4& b)
   {
      for (int k = 0; k < 16; k++)
         if (a.m[k] != b.m[k])
            return false;
      return true;
   };

   // Fetched once per input and reused by the dirty check, the bake decision
   // and the build loop below. Joins nest, so an input's GetMaterial() can
   // walk a whole upstream chain of its own - asking three times per rebuild
   // multiplies that walk by three at every level.
   Material inputMaterials[kSlots];
   for (int i = 0; i < kSlots; i++)
      if (inputs[i] != nullptr)
         inputMaterials[i] = inputs[i]->GetMaterial();

   bool dirty = false;
   for (int i = 0; i < kSlots; i++)
   {
      const unsigned long long rev = inputs[i] ? inputs[i]->MeshRevision() : 0;
      const Mat4 matrix = inputs[i] ? inputs[i]->GetModelMatrix() : Mat4::Identity();
      InstanceOnPointsNode* instancer = inputs[i] ? FindInstancer(inputs[i]) : nullptr;
      const unsigned long long instRev = instancer ? instancer->InstanceRevision() : 0;
      const Mat4 groupMatrix = instancer ? inputs[i]->GetInstanceGroupMatrix() : Mat4::Identity();
      const std::vector<Mat4>* xformsPtr = instancer ? &ResolveInstanceTransforms(inputs[i], instancer) : nullptr;
      const size_t instCount = xformsPtr ? xformsPtr->size() : 0;
      const unsigned long long matRev = inputs[i] ? inputs[i]->MaterialRevision() : 0;
      const Material& inputMat = inputMaterials[i];

      if (mBuiltInputs[i] != (const void*)inputs[i] || mBuiltRevisions[i] != rev ||
          mBuiltInstancers[i] != (const void*)instancer || mBuiltInstRevisions[i] != instRev ||
          !(mBuiltGroupMatrices[i] == groupMatrix) || mBuiltInstanceCounts[i] != instCount ||
          !sameMatrix(mBuiltMatrices[i], matrix) || mBuiltMaterialRev[i] != matRev ||
          mBuiltAlbedos[i][0] != inputMat.color[0] || mBuiltAlbedos[i][1] != inputMat.color[1] ||
          mBuiltAlbedos[i][2] != inputMat.color[2])
         dirty = true;
   }
   if (mBuiltMode != mode)
      dirty = true;
   if (!dirty)
      return;

   mCache = Mesh();
   mBooleanOver = false;

   // Decide up front whether this merge needs per-vertex colour at all.
   //
   // Baking colour is not free: a mesh that carries vertexColor is one the
   // render shader multiplies into uBaseColor forever after
   // (`base = toLinear(uBaseColor) * vInstanceColor * vVertexColor`,
   // Geometry3DNodes.cpp), and there is no way for a later node to tell
   // colour someone authored apart from filler a previous merge invented. A
   // merge that unconditionally filled vertexColor from its inputs' default
   // material therefore froze every *downstream* Material node out: join ->
   // material(red) -> join rendered white, because the second join saw the
   // first join's manufactured white and treated it as authored colour.
   //
   // So only bake when the merge genuinely has more than one colour to carry:
   // some input already has real per-vertex colour, or the inputs' albedos
   // actually differ. Otherwise leave vertexColor empty and let the single
   // material speak for the whole mesh, exactly as it did before merge grew
   // per-input colour.
   bool anyAuthoredColour = false;
   bool albedosDiffer = false;
   bool haveFirstAlbedo = false;
   float firstAlbedo[3] = { 0.0f, 0.0f, 0.0f };
   for (int i = 0; i < kSlots; i++)
   {
      if (inputs[i] == nullptr)
         continue;
      const Mesh& probe = inputs[i]->GetMesh();
      if (probe.Empty())
         continue;

      if (probe.HasVertexColor())
         anyAuthoredColour = true;
      // RealizeInstances paints per-instance colour onto a colourless stamp,
      // so an instanced input contributes authored colour when its instance
      // colours say something - but InstanceOnPoints fills one triple per
      // instance even when nothing upstream had colour (white 1,1,1), so
      // "has a colour array" is not "was authored". Only a non-white triple
      // counts, or every instanced input would bake manufactured white.
      if (InstanceOnPointsNode* inst = FindInstancer(inputs[i]))
      {
         const std::vector<float>& ic = inst->InstanceColors();
         for (size_t k = 0; k + 2 < ic.size(); k += 3)
            if (ic[k] != 1.0f || ic[k + 1] != 1.0f || ic[k + 2] != 1.0f)
            {
               anyAuthoredColour = true;
               break;
            }
      }

      const Material& mat = inputMaterials[i];
      if (!haveFirstAlbedo)
      {
         firstAlbedo[0] = mat.color[0];
         firstAlbedo[1] = mat.color[1];
         firstAlbedo[2] = mat.color[2];
         haveFirstAlbedo = true;
      }
      else if (mat.color[0] != firstAlbedo[0] || mat.color[1] != firstAlbedo[1] ||
               mat.color[2] != firstAlbedo[2])
      {
         albedosDiffer = true;
      }
   }
   const bool bakePerInputColour =
      (mode == kMerge) && (anyAuthoredColour || albedosDiffer);

   bool haveFirst = false;
   for (int i = 0; i < kSlots; i++)
   {
      mBuiltInputs[i] = inputs[i];
      mBuiltRevisions[i] = inputs[i] ? inputs[i]->MeshRevision() : 0;
      mBuiltMaterialRev[i] = inputs[i] ? inputs[i]->MaterialRevision() : 0;
      mBuiltMatrices[i] = inputs[i] ? inputs[i]->GetModelMatrix() : Mat4::Identity();
      InstanceOnPointsNode* instancer = inputs[i] ? FindInstancer(inputs[i]) : nullptr;
      mBuiltInstancers[i] = instancer;
      mBuiltInstRevisions[i] = instancer ? instancer->InstanceRevision() : 0;
      mBuiltGroupMatrices[i] = instancer ? inputs[i]->GetInstanceGroupMatrix() : Mat4::Identity();
      const std::vector<Mat4>* xformsPtr = instancer ? &ResolveInstanceTransforms(inputs[i], instancer) : nullptr;
      mBuiltInstanceCounts[i] = xformsPtr ? xformsPtr->size() : 0;
      mBuiltAlbedos[i][0] = inputMaterials[i].color[0];
      mBuiltAlbedos[i][1] = inputMaterials[i].color[1];
      mBuiltAlbedos[i][2] = inputMaterials[i].color[2];

      if (inputs[i] == nullptr)
         continue;

      const Mesh& src = inputs[i]->GetMesh();
      if (src.Empty())
         continue;

      Mesh placed;
      if (instancer != nullptr && xformsPtr != nullptr && !xformsPtr->empty())
      {
         placed = MeshOps::RealizeInstances(src, *xformsPtr, mBuiltGroupMatrices[i], &instancer->InstanceColors(), 256);
      }
      else
      {
         placed = src;
      }
      if (inputs[i]->GetModelMatrix() != Mat4::Identity())
         placed = MeshOps::Transform(placed, inputs[i]->GetModelMatrix());

      if (mode == kMerge)
      {
         const unsigned int base = (unsigned int)mCache.vertices.size();
         mCache.vertices.insert(mCache.vertices.end(), placed.vertices.begin(), placed.vertices.end());
         for (unsigned int idx : placed.indices)
            mCache.indices.push_back(base + idx);

         if (bakePerInputColour)
         {
            // Always append exactly one colour triple per vertex of this
            // input, so mCache.vertexColor stays index-aligned with
            // mCache.vertices no matter which inputs did or didn't already
            // carry their own vertex colour - appending only when non-empty
            // (the original behaviour) let a colourless input's vertices
            // silently inherit whatever came from a different input at the
            // same offset, or dropped colour for the whole mesh once sizes no
            // longer lined up with Mesh::HasVertexColor().
            //
            // What is baked is each input's *absolute* rendered colour
            // (its own vertex colour times its own albedo), and GetMaterial()
            // reports a neutral albedo to match. Carrying the raw vertex
            // colour instead and letting materialFrom's albedo multiply it
            // would tint every other input by whichever material the dropdown
            // happens to point at, so a red input merged into a blue one came
            // out black.
            const Material& inputMat = inputMaterials[i];
            const bool hadColour = placed.HasVertexColor();
            mCache.vertexColor.reserve(mCache.vertexColor.size() + placed.vertices.size() * 3);
            for (size_t vIdx = 0; vIdx < placed.vertices.size(); vIdx++)
               for (int c = 0; c < 3; c++)
                  mCache.vertexColor.push_back(
                     hadColour ? placed.vertexColor[vIdx * 3 + c] * inputMat.color[c]
                               : inputMat.color[c]);
         }
      }
      else if (!haveFirst)
      {
         // The first input is the base; later ones are applied to it in turn,
         // so A minus B minus C means what it reads like.
         mCache = placed;
         haveFirst = true;
      }
      else
      {
         const int op = (mode == kUnion) ? MeshOps::kBooleanUnion
                      : (mode == kIntersect) ? MeshOps::kBooleanIntersect
                                             : MeshOps::kBooleanDifference;
         mCache = MeshOps::Boolean(mCache, placed, op, mBooleanSlow ? 100000 : 2000000);
         mBooleanOver = mBooleanOver || MeshOps::BooleanOverBudget();
      }
   }
   if (mBooleanOver)
      mBooleanSlow = true;
   mBuiltMode = mode;
   mBakedPerInputColour = bakePerInputColour;
   mMeshRevision = NextMeshRevision();
}

const Mesh& JoinGeometryNode::GetMesh()
{
   RebuildIfNeeded();
   return mCache;
}

unsigned long long JoinGeometryNode::MeshRevision()
{
   RebuildIfNeeded();
   return mMeshRevision;
}

Mat4 JoinGeometryNode::GetModelMatrix() const
{
   Mat4 m = Mat4::Scale(uniformScale, uniformScale, uniformScale);
   return Mat4::Multiply(Mat4::Translation(posX, posY, posZ), m);
}

Material JoinGeometryNode::GetMaterial() const
{
   // The merged vertices may carry each input's absolute colour, and only
   // RebuildIfNeeded knows whether they do. Render3D reads GetMaterial() when
   // it builds its draw signature, which can happen before it ever asks for
   // the mesh, so settle the cache here rather than reporting a stale albedo
   // for a frame. Same const_cast idiom TriangleCount() already uses above.
   const_cast<JoinGeometryNode*>(this)->RebuildIfNeeded();
   const bool neutralAlbedo = mBakedPerInputColour;

   if (inheritMaterial)
   {
      const int pick = std::max(0, std::min(materialFrom, kSlots - 1));
      IGeometrySource* from = inputs[pick];
      if (from == nullptr)
         for (int i = 0; i < kSlots && from == nullptr; i++)
            from = inputs[i];
      if (from != nullptr)
      {
         Material inherited = from->GetMaterial();
         // Colour is already in the vertices; leaving materialFrom's albedo in
         // uBaseColor as well would multiply it in twice and tint every other
         // part by it.
         if (neutralAlbedo)
            inherited.color[0] = inherited.color[1] = inherited.color[2] = 1.0f;
         return inherited;
      }
   }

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
   m.coatIor = coatIor;
   std::memcpy(m.coatTint, coatTint, 12);
   std::memcpy(m.specularTint, specularTint, 12);
   m.diffuseRoughness = diffuseRoughness;
   m.holdout = holdout;
   m.shadowCatcher = shadowCatcher;
   m.subsurface = subsurface;
   m.subsurfaceColor[0] = subsurfaceColor[0];
   m.subsurfaceColor[1] = subsurfaceColor[1];
   m.subsurfaceColor[2] = subsurfaceColor[2];
   m.subsurfaceRadius = subsurfaceRadius;
   return m;
}

unsigned long long JoinGeometryNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int JoinGeometryNode::GetSurfaceTexture()
{
   const int pick = std::max(0, std::min(materialFrom, kSlots - 1));
   if (inputs[pick] != nullptr)
      return inputs[pick]->GetSurfaceTexture();
   for (int i = 0; i < kSlots; i++)
      if (inputs[i] != nullptr)
         return inputs[i]->GetSurfaceTexture();
   return 0;
}

unsigned long long JoinGeometryNode::SurfaceTextureRevision() const
{
   const int pick = std::max(0, std::min(materialFrom, kSlots - 1));
   if (inputs[pick] != nullptr)
      return inputs[pick]->SurfaceTextureRevision();
   for (int i = 0; i < kSlots; i++)
      if (inputs[i] != nullptr)
         return inputs[i]->SurfaceTextureRevision();
   return 0;
}

MappingTransform JoinGeometryNode::GetMappingTransform() const
{
   // Same "which input wins" choice already exposed for material/texture,
   // rather than always identity - a merged mesh draws with one Mapping
   // setting, so it may as well be the one the user already picked.
   const int pick = std::max(0, std::min(materialFrom, kSlots - 1));
   if (inputs[pick] != nullptr)
      return inputs[pick]->GetMappingTransform();
   for (int i = 0; i < kSlots; i++)
      if (inputs[i] != nullptr)
         return inputs[i]->GetMappingTransform();
   return MappingTransform();
}

unsigned long long JoinGeometryNode::MappingRevision() const
{
   return ComputeContentRevision(GetMappingTransform(), mMappingRevision, mLastMappingHash);
}

void JoinGeometryNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   for (int i = 0; i < kSlots; i++)
      if (auto* upstream = dynamic_cast<INode*>(inputs[i]))
         upstream->CookIfNeeded(frameId);
   RebuildIfNeeded();
}

// =============================================================== Mesh to Points

const std::vector<std::string>& MeshToPointsNode::ModeNames() { return kModeNames; }

void MeshToPointsNode::RebuildIfNeeded()
{
   // Vertices mode only needs positions; edges/faces need real topology.
   mCookWarning = DescribeGeometryMismatch(
      input, mode == 0 ? GeometryRequirement::kMeshVertices : GeometryRequirement::kMeshSurface);
   if (input == nullptr)
   {
      if (!mPoints.empty())
      {
         mPoints.clear();
         mPointCount = 0;
         mMeshRevision = NextMeshRevision();
      }
      mBuiltInput = nullptr;
      return;
   }

   const unsigned long long upstream = input->MeshRevision();
   InstanceOnPointsNode* instancer = FindInstancer(input);
   const unsigned long long instRev = instancer ? instancer->InstanceRevision() : 0;
   const Mat4 groupMatrix = instancer ? input->GetInstanceGroupMatrix() : Mat4::Identity();
   const std::vector<Mat4>* xformsPtr = instancer ? &ResolveInstanceTransforms(input, instancer) : nullptr;
   const size_t instCount = xformsPtr ? xformsPtr->size() : 0;

   const bool sameColor = (mBuiltColor[0] == color[0] && mBuiltColor[1] == color[1] && mBuiltColor[2] == color[2]);
   const unsigned long long matRev = (inheritMaterial && input) ? input->MaterialRevision() : 0;
   if (mBuiltInput == input && mBuiltUpstream == upstream &&
       mBuiltInstancer == (const void*)instancer && mBuiltInstRevision == instRev &&
       mBuiltGroupMatrix == groupMatrix && mBuiltInstanceCount == instCount &&
       mBuiltMode == mode && mBuiltMax == maxPoints && mBuiltSize == pointSize &&
       mBuiltWeld == weld && mBuiltDissolve == dissolveAngleDegrees &&
       mBuiltInherit == inheritMaterial && sameColor && mBuiltMaterialRev == matRev)
      return;

   const Mesh& src = input->GetMesh();
   float tint[3];
   if (inheritMaterial && input != nullptr)
   {
      Material m = input->GetMaterial();
      tint[0] = m.color[0]; tint[1] = m.color[1]; tint[2] = m.color[2];
   }
   else
   {
      tint[0] = color[0]; tint[1] = color[1]; tint[2] = color[2];
   }

   mPoints.clear();
   std::vector<MeshPoint> allPoints;

   if (instancer != nullptr && xformsPtr != nullptr && !xformsPtr->empty())
   {
      const std::vector<Mat4>& xforms = *xformsPtr;
      const std::vector<float>& instColors = instancer->InstanceColors();
      const int n = std::min((int)xforms.size(), 256);
      const bool isGroupIdent = (groupMatrix == Mat4::Identity());

      // Sample stamp once
      const std::vector<MeshPoint> basePoints = MeshOps::ToPoints(src, mode, maxPoints, weld, dissolveAngleDegrees);

      for (int i = 0; i < n; i++)
      {
         const Mat4 m = isGroupIdent ? xforms[i] : Mat4::Multiply(groupMatrix, xforms[i]);
         float nMat[9];
         m.NormalMatrix(nMat);

         float instTint[3] = { tint[0], tint[1], tint[2] };
         if ((size_t)i * 3 + 2 < instColors.size())
         {
            instTint[0] *= instColors[(size_t)i * 3 + 0];
            instTint[1] *= instColors[(size_t)i * 3 + 1];
            instTint[2] *= instColors[(size_t)i * 3 + 2];
         }

         for (const MeshPoint& p : basePoints)
         {
            MeshPoint wp;
            wp.px = m.m[0]*p.px + m.m[4]*p.py + m.m[8]*p.pz + m.m[12];
            wp.py = m.m[1]*p.px + m.m[5]*p.py + m.m[9]*p.pz + m.m[13];
            wp.pz = m.m[2]*p.px + m.m[6]*p.py + m.m[10]*p.pz + m.m[14];

            float nx = nMat[0]*p.nx + nMat[3]*p.ny + nMat[6]*p.nz;
            float ny = nMat[1]*p.nx + nMat[4]*p.ny + nMat[7]*p.nz;
            float nz = nMat[2]*p.nx + nMat[5]*p.ny + nMat[8]*p.nz;
            const float len = std::sqrt(nx*nx + ny*ny + nz*nz);
            if (len > 1e-6f) { nx /= len; ny /= len; nz /= len; }
            wp.nx = nx; wp.ny = ny; wp.nz = nz;
            wp.scale = p.scale;
            wp.r = p.r; wp.g = p.g; wp.b = p.b;
            wp.hasColor = p.hasColor;
            allPoints.push_back(wp);

            Particle particle;
            particle.px = wp.px; particle.py = wp.py; particle.pz = wp.pz;
            particle.nx = wp.nx; particle.ny = wp.ny; particle.nz = wp.nz;
            particle.scale = pointSize * 0.5f * p.scale;
            particle.r = instTint[0] * p.r; particle.g = instTint[1] * p.g; particle.b = instTint[2] * p.b;
            particle.hasColor = p.hasColor;
            mPoints.push_back(particle);
         }
      }
      mPointCount = allPoints.size();
   }
   else
   {
      const std::vector<MeshPoint> points = MeshOps::ToPoints(src, mode, maxPoints, weld, dissolveAngleDegrees);
      mPointCount = points.size();

      mPoints.reserve(points.size());
      for (const MeshPoint& p : points)
      {
         Particle particle;
         particle.px = p.px; particle.py = p.py; particle.pz = p.pz;
         particle.nx = p.nx; particle.ny = p.ny; particle.nz = p.nz;
         particle.scale = pointSize * 0.5f * p.scale;
         particle.r = tint[0] * p.r; particle.g = tint[1] * p.g; particle.b = tint[2] * p.b;
         particle.hasColor = p.hasColor;
         mPoints.push_back(particle);
      }
   }

   mBuiltInput = input;
   mBuiltUpstream = upstream;
   mBuiltInstancer = instancer;
   mBuiltInstRevision = instRev;
   mBuiltGroupMatrix = groupMatrix;
   mBuiltInstanceCount = instCount;
   mBuiltMode = mode;
   mBuiltMax = maxPoints;
   mBuiltSize = pointSize;
   mBuiltWeld = weld;
   mBuiltDissolve = dissolveAngleDegrees;
   mBuiltInherit = inheritMaterial;
   mBuiltColor[0] = color[0]; mBuiltColor[1] = color[1]; mBuiltColor[2] = color[2];
   mBuiltMaterialRev = matRev;
   mMeshRevision = NextMeshRevision();
}

const Mesh& MeshToPointsNode::GetMesh()
{
   // D5 (geometry-domains audit, Phase 4): this node has no real mesh output,
   // only a point cloud (GetPoints()/GetPointCloud() below) - it used to fake
   // one here as a billboard-quad mesh so a mesh:any-consuming node (Join,
   // GeometryOp, ...) would silently see *something* rather than nothing.
   // That fabrication is exactly the mechanism of the Join Geometry vertex-
   // colour bug this audit was started to fix, just one hop upstream, so the
   // honest answer - empty - is correct here even though it means a mesh:any
   // pin fed straight from this node now gets nothing instead of garbage
   // quads. Render3D and NodeViewport (the mini/panel/projector viewports)
   // already fall back to GetPointCloud() whenever GetMesh() is empty, so the
   // on-screen preview is unaffected; only feeding this into a mesh-shaped
   // operator changes, from silently-wrong to correctly-empty.
   if (bypassed)
      return input ? input->GetMesh() : kEmptyMesh;
   RebuildIfNeeded();
   return kEmptyMesh;
}

unsigned long long MeshToPointsNode::MeshRevision()
{
   if (bypassed)
      return input ? input->MeshRevision() : 0;
   RebuildIfNeeded();
   return mMeshRevision;
}

const std::vector<Particle>& MeshToPointsNode::GetPoints()
{
   static const std::vector<Particle> kEmptyPoints;
   if (bypassed)
      return kEmptyPoints;
   RebuildIfNeeded();
   return mPoints;
}

unsigned long long MeshToPointsNode::PointRevision()
{
   if (bypassed)
      return 0;
   RebuildIfNeeded();
   return mMeshRevision;
}

MeshToPointsNode::~MeshToPointsNode()
{
   GpuPointsGL::DestroyTarget(mGpuTarget);
}

const GpuPoints* MeshToPointsNode::GetGpuPoints()
{
   if (bypassed || !GpuPointsGL::Enabled())
      return nullptr;
   RebuildIfNeeded();
   // Uploaded here rather than in RebuildIfNeeded: only a consumer drawing in
   // a GL context asks, and a frame nobody draws the points in skips it.
   if (mGpuUploadedRevision != mMeshRevision)
   {
      mGpuUploadedRevision = mMeshRevision;
      mGpuValid = GpuPointsGL::Upload(mGpuTarget, mGpuPoints, mPoints, PointBaseSize(), "MeshToPoints_GpuPoints");
      mGpuPoints.revision = mMeshRevision;
   }
   return mGpuValid ? &mGpuPoints : nullptr;
}

Material MeshToPointsNode::GetMaterial() const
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
   m.coatIor = coatIor;
   std::memcpy(m.coatTint, coatTint, 12);
   std::memcpy(m.specularTint, specularTint, 12);
   m.diffuseRoughness = diffuseRoughness;
   m.holdout = holdout;
   m.shadowCatcher = shadowCatcher;
   m.subsurface = subsurface;
   m.subsurfaceColor[0] = subsurfaceColor[0];
   m.subsurfaceColor[1] = subsurfaceColor[1];
   m.subsurfaceColor[2] = subsurfaceColor[2];
   m.subsurfaceRadius = subsurfaceRadius;
   return m;
}

unsigned long long MeshToPointsNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int MeshToPointsNode::GetSurfaceTexture()
{
   return input ? input->GetSurfaceTexture() : 0;
}

void MeshToPointsNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(input))
      upstream->CookIfNeeded(frameId);
   RebuildIfNeeded();
}

// =================================================================== Metaballs

void MetaBallNode::RebuildIfNeeded()
{
   // Marching cubes over a 40-cubed grid is far too expensive to redo for a
   // sub-pixel change, so the orbit is quantised and every parameter is checked.
   const double beat = Transport::Instance().Beats() * (double)spin;
   const double quantised = std::floor(beat * 60.0) / 60.0;
   const std::vector<Particle>* cloud = cloudSource ? cloudSource->GetPointCloud() : nullptr;
   const unsigned long long cloudRevision = cloudSource ? cloudSource->PointCloudRevision() : 0;

   mCookWarning = DescribeGeometryMismatch(cloudSource, GeometryRequirement::kCloud);

   if (mBuiltCount == ballCount && mBuiltRes == resolution &&
       mBuiltThreshold == threshold && mBuiltBounds == bounds &&
       mBuiltRadius == radius && mBuiltSpread == spread && mBuiltMax == maxFromCloud &&
       mBuiltBeat == quantised && mBuiltCloud == (const void*)cloudSource &&
       mBuiltCloudRevision == cloudRevision && !mCache.Empty())
      return;

   std::vector<Primitives::MetaBall> balls;
   if (cloud != nullptr)
   {
      // Surfacing a particle system. Capped, because the field cost is the ball
      // count times the whole grid - a thousand particles would be unusable.
      const int cap = std::max(1, std::min(maxFromCloud, 64));
      int taken = 0;
      for (const Particle& p : *cloud)
      {
         if (!p.alive)
            continue;
         if (taken >= cap)
            break;
         Primitives::MetaBall b;
         b.x = p.px; b.y = p.py; b.z = p.pz;
         b.strength = radius * radius * std::max(0.05f, p.scale);
         balls.push_back(b);
         taken++;
      }
   }
   else
   {
      const int count = std::max(1, std::min(ballCount, kMaxBalls));
      for (int i = 0; i < count; i++)
      {
         // Arranged on a ring at irrational angular offsets, so they drift in
         // and out of contact rather than pulsing in unison.
         const float t = (float)i / (float)count;
         const float angle = t * 6.28318530718f + (float)quantised * 6.28318530718f;
         Primitives::MetaBall b;
         b.x = std::cos(angle) * spread;
         b.y = std::sin(angle * 1.618f) * spread * 0.6f;
         b.z = std::sin(angle) * spread;
         b.strength = radius * radius;
         balls.push_back(b);
      }
   }

   mBallCount = balls.size();
   mCache = Primitives::MetaBalls(balls, resolution, threshold, bounds);

   mBuiltCount = ballCount;
   mBuiltRes = resolution;
   mBuiltThreshold = threshold;
   mBuiltBounds = bounds;
   mBuiltRadius = radius;
   mBuiltSpread = spread;
   mBuiltMax = maxFromCloud;
   mBuiltBeat = quantised;
   mBuiltCloud = cloudSource;
   mBuiltCloudRevision = cloudRevision;
   mMeshRevision = NextMeshRevision();
}

const Mesh& MetaBallNode::GetMesh()
{
   if (bypassed)
      return kEmptyMesh;
   RebuildIfNeeded();
   return mCache;
}

unsigned long long MetaBallNode::MeshRevision()
{
   if (bypassed)
      return 0;
   RebuildIfNeeded();
   return mMeshRevision;
}

Mat4 MetaBallNode::GetModelMatrix() const
{
   Mat4 m = Mat4::Scale(uniformScale, uniformScale, uniformScale);
   return Mat4::Multiply(Mat4::Translation(posX, posY, posZ), m);
}

Material MetaBallNode::GetMaterial() const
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
   m.coatIor = coatIor;
   std::memcpy(m.coatTint, coatTint, 12);
   std::memcpy(m.specularTint, specularTint, 12);
   m.diffuseRoughness = diffuseRoughness;
   m.holdout = holdout;
   m.shadowCatcher = shadowCatcher;
   m.subsurface = subsurface;
   m.subsurfaceColor[0] = subsurfaceColor[0];
   m.subsurfaceColor[1] = subsurfaceColor[1];
   m.subsurfaceColor[2] = subsurfaceColor[2];
   m.subsurfaceRadius = subsurfaceRadius;
   return m;
}

unsigned long long MetaBallNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

void MetaBallNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* c = dynamic_cast<INode*>(cloudSource))
      c->CookIfNeeded(frameId);
   RebuildIfNeeded();
}
