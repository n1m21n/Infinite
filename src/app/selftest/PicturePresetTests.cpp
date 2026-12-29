// INFINITE_PICTUREPRESETTEST: the factory presets of every node that draws a picture, rendered.
// Each preset goes on a fresh node (fed a colour noise, or a transparent-background shape for the
// nodes that work on the cut-out edge), cooks, and is read back:
//   CLEAN    no GL error, no NaN/inf, not an empty picture
//   CHANGES  a node with an input does not hand the input straight through
//   DISTINCT no two presets of a type make the same picture
// INFINITE_PICTUREPRESETTEST=<node type> runs one type. INFINITE_PICTUREPRESETSHEETS=<folder> also
// writes one contact sheet per type (a .ppm, presets left to right, top to bottom).
#include "app/AppShared.h"
#include "core/FactoryPresets.h"

#include <cmath>
#include <cstdio>

namespace app
{
namespace
{
   constexpr int kThumb = 128;   // the picture each preset is compared at
   constexpr int kColumns = 4;   // of a contact sheet

   struct Shot
   {
      bool has = false;
      size_t bad = 0;
      bool blank = true;
      std::vector<float> rgba; // kThumb x kThumb, box filtered
   };

   Shot Read(INode* node)
   {
      Shot s;
      INode* shown = DisplayNode(node);
      const unsigned int tex = shown != nullptr ? shown->GetOutputTexture() : 0;
      if (tex == 0)
         return s;
      const int w = shown->GetOutputWidth(), h = shown->GetOutputHeight();
      if (w <= 0 || h <= 0 || w > 4096 || h > 4096)
         return s;
      unsigned int fbo = 0;
      std::vector<float> px;
      const bool ok = GLUtil::ReadTexturePixels(fbo, tex, w, h, px);
      if (fbo != 0)
         glDeleteFramebuffers(1, &fbo);
      if (!ok)
         return s;
      s.has = true;
      s.rgba.assign((size_t)kThumb * kThumb * 4, 0.0f);
      std::vector<int> count((size_t)kThumb * kThumb, 0);
      for (int y = 0; y < h; y++)
         for (int x = 0; x < w; x++)
         {
            const size_t t = (size_t)(y * kThumb / h) * kThumb + (size_t)(x * kThumb / w);
            count[t]++;
            for (int c = 0; c < 4; c++)
            {
               const float v = px[((size_t)y * w + x) * 4 + c];
               if (!std::isfinite(v))
                  s.bad++;
               else
               {
                  s.rgba[t * 4 + c] += v;
                  if (v != 0.0f)
                     s.blank = false;
               }
            }
         }
      for (size_t t = 0; t < count.size(); t++)
         for (int c = 0; c < 4; c++)
            s.rgba[t * 4 + c] /= (float)std::max(1, count[t]);
      return s;
   }

   // Largest difference of any channel of any thumbnail pixel.
   float Difference(const std::vector<float>& a, const std::vector<float>& b)
   {
      if (a.size() != b.size())
         return 1.0f;
      float most = 0.0f;
      for (size_t i = 0; i < a.size(); i++)
         most = std::max(most, std::fabs(a[i] - b[i]));
      return most;
   }

   void WriteSheet(const std::string& folder, const std::string& type, const std::vector<std::vector<float>>& shots)
   {
      const int rows = ((int)shots.size() + kColumns - 1) / kColumns;
      const int w = kColumns * (kThumb + 4), h = rows * (kThumb + 4);
      std::vector<unsigned char> sheet((size_t)w * h * 3, 40);
      for (int i = 0; i < (int)shots.size(); i++)
      {
         if (shots[(size_t)i].empty())
            continue;
         const int ox = (i % kColumns) * (kThumb + 4), oy = (i / kColumns) * (kThumb + 4);
         for (int y = 0; y < kThumb; y++)
            for (int x = 0; x < kThumb; x++)
            {
               const float* p = &shots[(size_t)i][((size_t)(kThumb - 1 - y) * kThumb + x) * 4]; // GL reads bottom up
               const float alpha = std::clamp(p[3], 0.0f, 1.0f);
               const float behind = ((x / 8 + y / 8) % 2) != 0 ? 0.35f : 0.2f; // checkerboard under transparency
               for (int c = 0; c < 3; c++)
                  sheet[((size_t)(oy + y) * w + ox + x) * 3 + c] =
                     (unsigned char)(std::clamp(p[c] * alpha + behind * (1.0f - alpha), 0.0f, 1.0f) * 255.0f + 0.5f);
            }
      }
      std::string file = folder + "/" + type + ".ppm";
      std::replace(file.begin() + (long)folder.size() + 1, file.end(), ' ', '_');
      if (FILE* f = fopen(file.c_str(), "wb"))
      {
         fprintf(f, "P6\n%d %d\n255\n", w, h);
         fwrite(sheet.data(), 1, sheet.size(), f);
         fclose(f);
      }
   }
}

void RunPicturePresetTest(int frameId, GLFWwindow* window)
{
   static std::vector<std::string> sTypes;
   static size_t sNext = 0;
   static int sPreset = 0;
   static int sCookId = 4000000;
   static int sFailures = 0, sPictures = 0, sNodeTypes = 0;
   static std::vector<std::vector<float>> sShots;

   const char* only = getenv("INFINITE_PICTUREPRESETTEST");
   if (only == nullptr || frameId < 4)
      return;
   if (frameId == 4)
   {
      for (const std::string& type : FactoryPresets::Types())
      {
         std::unique_ptr<INode> probe(NodeFactory::Instance().MakeNode(type));
         if (probe == nullptr || dynamic_cast<IAudioSource*>(probe.get()) != nullptr ||
             dynamic_cast<INoteSource*>(probe.get()) != nullptr || dynamic_cast<IModulator*>(probe.get()) != nullptr)
            continue;
         const std::string category = NodeFactory::Instance().CategoryOf(type);
         if (category != "Source" && category != "Compositing" && category != "Effects")
            continue;
         if (only[0] == '\0' || std::string(only) == "1" || type == only)
            sTypes.push_back(type);
      }
      while (!gNodes.empty())
         RemoveNodeByIndex(gNodes.back().index);
      return;
   }

   if (sNext >= sTypes.size())
   {
      printf("PICTURE PRESET TEST (%d pictures, %d types): %s\n", sPictures, sNodeTypes,
             sFailures == 0 && sPictures > 0 ? "OK" : "FAIL");
      fflush(stdout);
      glfwSetWindowShouldClose(window, GLFW_TRUE);
      return;
   }

   // One preset a frame.
   const std::string type = sTypes[sNext];
   const std::vector<FactoryPresets::Preset>& list = *FactoryPresets::For(type);
   const FactoryPresets::Preset& preset = list[(size_t)sPreset];
   auto fail = [&](const std::string& what) {
      printf("  [FAIL] %s / %s: %s\n", type.c_str(), preset.name.c_str(), what.c_str());
      sFailures++;
   };

   const bool edges = type == "outerglow" || type == "dropshadow";
   // edge outline works on colour edges: flat coloured cells give it edges of every strength.
   const bool cells = type == "edge outline";
   const std::string feedName = edges ? "Shape" : cells ? "Texture" : "Noise";
   const int feedIndex = SpawnNode(feedName, "Source", 20.0f, 20.0f)->index;
   const int index = SpawnNode(type, NodeFactory::Instance().CategoryOf(type), 420.0f, 20.0f)->index; // may move gNodes
   GraphNode* gn = nullptr;
   INode* feed = nullptr;
   for (GraphNode& g : gNodes)
   {
      if (g.index == index)
         gn = &g;
      if (g.index == feedIndex)
         feed = g.node.get();
   }
   if (auto* noise = dynamic_cast<NoiseNode*>(feed))
   {
      noise->width = 512.0f;
      noise->height = 512.0f;
      noise->colorNoise = 1.0f;
      noise->contrast = 2.0f;
      noise->speed = 0.0f;
   }
   if (auto* texture = dynamic_cast<TextureNode*>(feed))
      texture->voronoiCellColor = 1.0f;
   if (auto* shape = dynamic_cast<ShapeNode*>(feed))
   {
      shape->shapeType = 6; // star
      shape->fillColor[0] = 0.2f;
      shape->fillColor[1] = 0.6f;
      shape->fillColor[2] = 0.9f;
   }
   bool hasInput = false;
   for (int slot = 0; slot < InputCountFor(*gn); slot++)
      if (ImageCable* cable = CableFor(*gn, slot))
      {
         cable->Connect(feed);
         hasInput = true;
      }
   FactoryPresets::Apply(gn->node.get(), type, sPreset);
   while (glGetError() != GL_NO_ERROR) {}
   const bool stateful = type == "Trails" || type == "Reaction Diffusion";
   for (int i = 0; i < (stateful ? 60 : 3); i++)
   {
      const int id = sCookId++;
      if (auto* noise = dynamic_cast<NoiseNode*>(feed); noise != nullptr && stateful)
         noise->seed = (float)(i / 6); // a picture that moves, so trail length shows
      feed->CookIfNeeded(id);
      gn->node->CookIfNeeded(id);
   }
   const unsigned int err = glGetError();
   const Shot shot = Read(gn->node.get());
   if (err != GL_NO_ERROR)
      fail("GL error " + std::to_string(err));
   if (!shot.has)
      fail("no picture");
   else
   {
      sPictures++;
      if (shot.bad > 0)
         fail("NaN or inf pixels");
      if (shot.blank)
         fail("empty picture");
      // Trails on a still input is compared between presets only: a short echo of it looks like it.
      if (hasInput && !stateful && Difference(shot.rgba, Read(feed).rgba) < 0.004f)
         fail("same as the input");
      for (int i = 0; i < (int)sShots.size(); i++)
         if (!sShots[(size_t)i].empty() && Difference(shot.rgba, sShots[(size_t)i]) < 0.004f)
         {
            fail("same picture as " + list[(size_t)i].name);
            break;
         }
   }
   sShots.push_back(shot.rgba);
   RemoveNodeByIndex(index);
   RemoveNodeByIndex(feedIndex);

   if (++sPreset < (int)list.size())
      return;
   if (const char* folder = getenv("INFINITE_PICTUREPRESETSHEETS"))
      WriteSheet(folder, type, sShots);
   sShots.clear();
   sPreset = 0;
   sNodeTypes++;
   sNext++;
   fflush(stdout);
}
} // namespace app
