// INFINITE_VISUALSTRESSTEST: every visual module in a real patch, its preview drawn by the normal
// frame loop: cook with a Noise input, bypass, odd input sizes, no input, extreme params and back.
// Each step is checked for GL errors, NaN/inf pixels and a picture that does not come back.
// 3D modules are not covered here. INFINITE_VISUALSTRESSTEST=<module name> runs one module.
#include "app/AppShared.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace app
{
namespace
{
   struct ParamSnapshot : ParamVisitor
   {
      std::vector<float> f;
      std::vector<int> i;
      std::vector<char> b;
      void Float(const char*, float& v) override { f.push_back(v); }
      void Int(const char*, int& v) override { i.push_back(v); }
      void Bool(const char*, bool& v) override { b.push_back(v); }
      void Text(const char*, std::string&) override {}
      void Color(const char*, float[3]) override {}
   };

   struct ParamWrite : ParamVisitor
   {
      const ParamSnapshot* from = nullptr; // null: write the extreme value
      float fx = 0.0f;
      int ix = 0;
      size_t fi = 0, ii = 0, bi = 0;
      void Float(const char*, float& v) override { v = from ? from->f[fi++] : fx; }
      void Int(const char*, int& v) override { v = from ? from->i[ii++] : ix; }
      void Bool(const char*, bool& v) override { v = from ? from->b[bi++] != 0 : ix > 0; }
      void Text(const char*, std::string&) override {}
      void Color(const char*, float[3]) override {}
   };

   struct Picture
   {
      bool has = false;   // a texture with a size
      bool read = false;  // read back (not done above 4096x4096)
      bool blank = true;  // every colour or every alpha value is zero
      size_t bad = 0;     // NaN/inf values
      int w = 0, h = 0;
   };
} // namespace

void RunVisualStressTest(int frameId, GLFWwindow* window)
{
   static std::vector<std::pair<std::string, std::string>> sItems; // name, category
   static size_t sNext = 0;
   static int sFrame = 0;   // frames the current module has been on screen
   static int sModule = -1; // graph index of the module under test
   static int sFeed = -1;   // graph index of the Noise feeding it
   static int sCookId = 3000000;
   static int sChecks = 0, sFailures = 0, sModules = 0, sNoPicture = 0;

   const char* only = getenv("INFINITE_VISUALSTRESSTEST");
   if (only == nullptr || frameId < 4)
      return;

   if (frameId == 4)
   {
      for (const char* category : { "Source", "Compositing", "Shader", "Effects", "Utility" })
         for (const std::string& name : NodeFactory::Instance().GetNodesInCategory(category))
            if (only[0] == '\0' || only[0] == '1' || name == only)
               sItems.push_back({ name, category });
      while (!gNodes.empty())
         RemoveNodeByIndex(gNodes.back().index);
      printf("VISUALSTRESS %zu module type(s)\n", sItems.size());
      return;
   }

   auto find = [](int index) -> GraphNode* {
      for (GraphNode& gn : gNodes)
         if (gn.index == index)
            return &gn;
      return nullptr;
   };

   if (sModule < 0)
   {
      if (sNext >= sItems.size())
      {
         if (sFailures == 0 && sModules > 0)
            printf("VISUAL STRESS OK  (0 of %d checks failed, %d modules, %d without a picture)\n", sChecks, sModules,
                   sNoPicture);
         else
            printf("VISUAL STRESS FAIL  (%d of %d checks failed, %d modules)\n", sFailures, sChecks, sModules);
         fflush(stdout);
         glfwSetWindowShouldClose(window, GLFW_TRUE);
         return;
      }
      const auto& [name, category] = sItems[sNext++];
      static const char* kSkip[] = { "Plugin", "Projection", "NDI Out", "Syphon Out", "OSC Send", "OSC Receive",
                                     "MIDI Out", "Audio Out", "Comment" };
      for (const char* s : kSkip)
         if (name == s)
         {
            printf("VISUALSTRESS %-20s skipped (leaves the machine or has no picture)\n", name.c_str());
            return;
         }
      {
         std::unique_ptr<INode> probe(NodeFactory::Instance().MakeNode(name));
         if (probe == nullptr || probe->IsHardwareDriven())
         {
            printf("VISUALSTRESS %-20s skipped (needs a device)\n", name.c_str());
            return;
         }
      }
      // Stderr first, so a crash names the module that caused it.
      fprintf(stderr, "[visualstress] %s / %s\n", category.c_str(), name.c_str());
      fflush(stderr);
      GraphNode* feed = SpawnNode("Noise", "Source", 20.0f, 20.0f);
      if (feed == nullptr)
         return;
      sFeed = feed->index;
      GraphNode* gn = SpawnNode(name, category, 420.0f, 20.0f); // may move gNodes: feed is stale now
      if (gn == nullptr)
      {
         printf("VISUALSTRESS %-20s spawn FAIL\n", name.c_str());
         sFailures++;
         RemoveNodeByIndex(sFeed);
         return;
      }
      sModule = gn->index;
      INode* source = find(sFeed)->node.get();
      for (int slot = 0; slot < InputCountFor(*gn); slot++)
         if (ImageCable* cable = CableFor(*gn, slot))
            cable->Connect(source);
      gn->node->SweepPrepare();
      sFrame = 0;
      return;
   }

   // Two frames on screen first, so the preview has drawn it.
   if (++sFrame < 3)
      return;

   GraphNode* gn = find(sModule);
   GraphNode* feed = find(sFeed);
   if (gn == nullptr || feed == nullptr)
   {
      sModule = -1;
      return;
   }
   INode* node = gn->node.get();
   const std::string name = gn->typeName;
   const bool stateful = name == "Feedback" || name == "Trails" || name == "Fluid" || name == "Reaction Diffusion" ||
                         name == "Optical Flow" || name == "Time Machine";

   auto check = [&](const char* what, bool ok, const char* detail) {
      sChecks++;
      if (!ok)
         sFailures++;
      printf("VISUALSTRESS %-20s %-18s %s  %s\n", name.c_str(), what, ok ? "OK" : "FAIL", detail);
   };
   auto cook = [&](int times) {
      for (int i = 0; i < times; i++)
      {
         const int id = sCookId++;
         feed->node->CookIfNeeded(id);
         node->CookIfNeeded(id);
      }
   };
   auto look = [&]() {
      Picture p;
      INode* shown = DisplayNode(node);
      const unsigned int tex = shown != nullptr ? shown->GetOutputTexture() : 0;
      if (tex == 0)
         return p;
      p.w = shown->GetOutputWidth();
      p.h = shown->GetOutputHeight();
      p.has = p.w > 0 && p.h > 0;
      if (!p.has || (long long)p.w * p.h > 4096LL * 4096LL)
         return p;
      unsigned int fbo = 0;
      std::vector<float> px;
      p.read = GLUtil::ReadTexturePixels(fbo, tex, p.w, p.h, px);
      if (fbo != 0)
         glDeleteFramebuffers(1, &fbo);
      bool colour = false, alpha = false;
      for (size_t i = 0; p.read && i < px.size(); i++)
      {
         if (!std::isfinite(px[i]))
            p.bad++;
         else if (px[i] != 0.0f)
            (i % 4 == 3 ? alpha : colour) = true;
      }
      p.blank = !(colour && alpha);
      return p;
   };
   // The picture must be finite and the cook must leave no GL error behind.
   auto healthy = [&](const char* what) {
      const unsigned int err = glGetError();
      const Picture p = look();
      char detail[120];
      snprintf(detail, sizeof(detail), "%dx%d%s gl 0x%x nan/inf %zu", p.w, p.h, p.blank ? " blank" : "", err, p.bad);
      check(what, err == GL_NO_ERROR && p.bad == 0 && (!p.has || (p.w <= 16384 && p.h <= 16384)), detail);
      return p;
   };
   auto done = [&]() {
      fflush(stdout);
      RemoveNodeByIndex(sModule);
      RemoveNodeByIndex(sFeed);
      sModule = sFeed = -1;
   };

   sModules++;
   while (glGetError() != GL_NO_ERROR) {} // errors left by the frame itself are not this module's
   cook(3);
   const Picture first = healthy("cook");
   if (!first.has)
   {
      printf("VISUALSTRESS %-20s no picture\n", name.c_str());
      sNoPicture++;
      done();
      return;
   }

   // Bypass hands the input on; un-bypass brings the picture back. A module with two or more
   // inputs never bypasses (CanBypass), so it has nothing to check here.
   ImageCable* in = InputCountFor(*gn) > 0 ? CableFor(*gn, 0) : nullptr;
   if (in != nullptr && CanBypass(*gn))
   {
      node->bypassed = true;
      cook(1);
      INode* shown = DisplayNode(node);
      check("bypass passthrough",
            shown != nullptr && shown->GetOutputTexture() == feed->node->GetOutputTexture(), "");
      node->bypassed = false;
      cook(3);
      const Picture back = healthy("after bypass");
      check("picture back", first.blank || stateful || !back.blank, back.blank ? "went blank" : "");
   }

   // Odd and tiny inputs.
   if (auto* noise = dynamic_cast<NoiseNode*>(feed->node.get()); noise != nullptr && in != nullptr)
   {
      const float w = noise->width, h = noise->height;
      const float sizes[][2] = { { 17.0f, 9.0f }, { 1.0f, 1.0f }, { 1920.0f, 2.0f } };
      for (const auto& s : sizes)
      {
         noise->width = s[0];
         noise->height = s[1];
         cook(2);
         healthy("odd input size");
      }
      noise->width = w;
      noise->height = h;
      cook(3);
   }

   // No input at all.
   for (int slot = 0; slot < InputCountFor(*gn); slot++)
      if (ImageCable* cable = CableFor(*gn, slot))
         cable->Disconnect();
   cook(2);
   healthy("no input");
   for (int slot = 0; slot < InputCountFor(*gn); slot++)
      if (ImageCable* cable = CableFor(*gn, slot))
         cable->Connect(feed->node.get());
   cook(3);

   // Extreme params (a saved patch can hold anything), then back.
   ParamSnapshot saved;
   node->VisitParams(saved);
   const struct { float f; int i; } extremes[] = { { -1.0e9f, -1000000000 }, { 1.0e9f, 1000000000 }, { 0.0f, 0 } };
   const char* labels[] = { "params very low", "params very high", "params zero" };
   for (int e = 0; e < 3; e++)
   {
      ParamWrite w;
      w.fx = extremes[e].f;
      w.ix = extremes[e].i;
      node->VisitParams(w);
      fprintf(stderr, "[visualstress] %s: %s\n", name.c_str(), labels[e]);
      fflush(stderr);
      cook(2);
      healthy(labels[e]);
   }
   ParamWrite restore;
   restore.from = &saved;
   node->VisitParams(restore);
   cook(8);
   const Picture after = healthy("after extremes");
   check("picture recovers", first.blank || stateful || !after.blank, after.blank ? "stayed blank" : "");
   done();
}
} // namespace app
