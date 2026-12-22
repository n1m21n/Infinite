// What a script or the tool server needs from the app: many calls folded into one undo step, and a node's picture.
#include "app/graph/ApiRegistry.h"

#include <algorithm>
#include <cstdint>

#include "app/AppCommon.h"
#include "app/AppShared.h"
#include "nodes/OutputNode.h"

namespace app::api
{
   namespace
   {
      constexpr int kChannels = 4;

      // Where `since` sits in the undo list, if every step from there on was an agent's. The owner may have worked by
      // hand between two calls; their steps are never folded away or taken back.
      bool StepsSince(const json& p, size_t& first, std::string& error)
      {
         const unsigned long long since = p["since"].get<unsigned long long>();
         if (since < gHistoryDropped || since - gHistoryDropped >= gUndoStack.size())
         {
            error = "those steps are no longer in the undo list";
            return false;
         }
         first = (size_t)(since - gHistoryDropped);
         if (!std::all_of(gUndoStack.begin() + (std::ptrdiff_t)first, gUndoStack.end(), [](const UndoEntry& e) { return e.agent; }))
         {
            error = "the patch was also edited by hand meanwhile";
            return false;
         }
         return true;
      }

      bool Mark(const json& p, json& out, std::string&)
      {
         const unsigned long long since = HistoryCurrentDepth();
         PushUndoCheckpoint(p.value("label", std::string("script")).c_str());
         out = { { "since", since } };
         return true;
      }

      bool Join(const json& p, json& out, std::string& error)
      {
         size_t first = 0;
         if (!StepsSince(p, first, error))
            return false;
         const size_t folded = gUndoStack.size() - first;
         gUndoStack.resize(first + 1);
         gUndoStack.back().label = p.value("label", std::string("script"));
         gRedoStack.clear();
         gHistoryRollback = HistoryRollback();
         out = { { "folded", folded } };
         return true;
      }

      bool Back(const json& p, json& out, std::string& error)
      {
         size_t first = 0;
         if (!StepsSince(p, first, error))
            return false;
         gUndoStack.resize(first + 1);
         gHistoryRollback = HistoryRollback();
         Undo();
         gRedoStack.clear();
         out = { { "ok", true } };
         return true;
      }

      std::string Base64(const std::vector<unsigned char>& in)
      {
         static const char* kSet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
         std::string out;
         out.reserve((in.size() + 2) / 3 * 4);
         for (size_t i = 0; i < in.size(); i += 3)
         {
            const size_t left = in.size() - i;
            const uint32_t v = (uint32_t)in[i] << 16 | (left > 1 ? (uint32_t)in[i + 1] << 8 : 0u) | (left > 2 ? (uint32_t)in[i + 2] : 0u);
            out += kSet[v >> 18 & 63];
            out += kSet[v >> 12 & 63];
            out += left > 1 ? kSet[v >> 6 & 63] : '=';
            out += left > 2 ? kSet[v & 63] : '=';
         }
         return out;
      }

      // Averages whole areas, so thin lines and grain stay readable when small.
      std::vector<unsigned char> Shrink(const std::vector<unsigned char>& px, int w, int h, int tw, int th)
      {
         std::vector<unsigned char> out((size_t)tw * th * kChannels);
         for (int y = 0; y < th; y++)
            for (int x = 0; x < tw; x++)
            {
               const int x0 = (int)((long long)x * w / tw), x1 = std::max(x0 + 1, (int)((long long)(x + 1) * w / tw));
               const int y0 = (int)((long long)y * h / th), y1 = std::max(y0 + 1, (int)((long long)(y + 1) * h / th));
               unsigned sum[kChannels] = {};
               for (int j = y0; j < y1; j++)
                  for (int i = x0; i < x1; i++)
                     for (int c = 0; c < kChannels; c++)
                        sum[c] += px[((size_t)j * w + i) * kChannels + c];
               const unsigned n = (unsigned)((x1 - x0) * (y1 - y0));
               for (int c = 0; c < kChannels; c++)
                  out[((size_t)y * tw + x) * kChannels + c] = (unsigned char)((sum[c] + n / 2) / n);
            }
         return out;
      }

      bool PictureGet(const json& p, json& out, std::string& error)
      {
         int index = -1;
         if (p.contains("node"))
            index = ResolveNode(p["node"], error);
         else
         {
            for (size_t i = 0; i < gNodes.size() && index < 0; i++)
               if (dynamic_cast<OutputNode*>(gNodes[i].node.get()) != nullptr)
                  index = gNodes[i].index;
            if (index < 0)
               error = "the patch has no Output node: say which node to look at";
         }
         if (index < 0)
            return false;
         const GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr || gn->node == nullptr)
         {
            error = "that node is gone";
            return false;
         }
         CookNow();
         int w = 0, h = 0;
         std::vector<unsigned char> px;
         if (!ReadNodeImageRgba8(gn->node.get(), p.value("output", 0), p.value("opaque", true), w, h, px) || w <= 0 || h <= 0)
         {
            error = NodeTitle(*gn) + " makes no picture: wire it into a Render 3D or look at a node after it; `why` says what is missing";
            return false;
         }
         const int size = p.value("size", 768), longest = std::max(w, h);
         out = { { "node", index }, { "title", NodeTitle(*gn) }, { "full_size", { w, h } } };
         if (longest > size)
         {
            const int tw = std::max(1, (int)((long long)w * size / longest)), th = std::max(1, (int)((long long)h * size / longest));
            px = Shrink(px, w, h, tw, th);
            w = tw, h = th;
         }
         std::vector<unsigned char> png;
         stbi_write_png_to_func([](void* to, void* data, int n)
         {
            const auto* b = static_cast<unsigned char*>(data);
            static_cast<std::vector<unsigned char>*>(to)->insert(static_cast<std::vector<unsigned char>*>(to)->end(), b, b + n);
         }, &png, w, h, kChannels, px.data(), w * kChannels);
         if (png.empty())
         {
            error = "could not pack the picture";
            return false;
         }
         out["size"] = { w, h };
         out["png"] = Base64(png);
         return true;
      }
   }

   void DeclareScript()
   {
      const auto add = [](const char* name, const char* area, const char* about, const char* args, const char* returns, const char* example, Cost cost, Run run)
      { Declare({ name, area, about, args, returns, example, false, cost, std::move(run), {} }); };
      add("undo.mark", "patch", "Start folding: everything from here to undo.join becomes one undo step", "label:text=script", "since", R"j({"label":"rows of cubes"})j", Cost::Instant, Mark);
      add("undo.join", "patch", "Fold every agent step made since undo.mark into one", "since:int! {what undo.mark gave} label:text=script", "folded", R"j({"since":0})j", Cost::Instant, Join);
      add("undo.back", "patch", "Put the patch back to how it was at undo.mark", "since:int! {what undo.mark gave}", "ok", R"j({"since":0})j", Cost::Instant, Back);
      add("picture.get", "render", "A node's picture as PNG in base64", "node:node {the patch's output unless said} size:int[16,4096]=768 {longest side} output:int=0 opaque:bool=true",
          "png, size, full_size", R"j({"node":"out","size":512})j", Cost::Cook, PictureGet);
   }
}
