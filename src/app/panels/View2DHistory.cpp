// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/panels/View2DInternal.h"

namespace app
{

OutputNode* View2DEnsureOutput() { return EnsureOutputImpl(); }

// ---- History across the patch's undo stack -----------------------------------------------------------------------
namespace
{
   std::map<uint64_t, Scene2DNode::Session> sKeptSessions;

   Scene2DNode* DocByUid(uint64_t uid)
   {
      for (GraphNode& gn : gNodes)
         if (gn.uid == uid)
            return dynamic_cast<Scene2DNode*>(gn.node.get());
      return nullptr;
   }
}

void KeepDocSession(GraphNode& gn)
{
   if (auto* doc = dynamic_cast<Scene2DNode*>(gn.node.get()))
      sKeptSessions[gn.uid] = doc->TakeSession();
}

void ForgetDocSessions() { sKeptSessions.clear(); }

void KeepDocSessions()
{
   for (GraphNode& gn : gNodes)
      if (auto* doc = dynamic_cast<Scene2DNode*>(gn.node.get()))
         sKeptSessions[gn.uid] = doc->TakeSession();
}

void RestoreDocSessions()
{
   // A document that is not here now was deleted; its session waits for the undo that brings it back.
   for (auto it = sKeptSessions.begin(); it != sKeptSessions.end();)
   {
      Scene2DNode* doc = DocByUid(it->first);
      if (doc != nullptr)
         doc->PutSession(it->second);
      it = doc != nullptr ? sKeptSessions.erase(it) : std::next(it);
   }
   if (gHistoryOptions.visibilityUndoable)
   {
      sUnrecordedVis.clear();
      return;
   }
   for (auto& [uid, eyes] : sUnrecordedVis)
      if (Scene2DNode* doc = DocByUid(uid))
      {
         bool changed = false;
         for (auto& [id, on] : eyes)
            if (Layer* l = doc->FindLayer(id))
               if (l->visible != on)
               {
                  l->visible = on;
                  changed = true;
               }
         if (changed)
            doc->Commit();
      }
}

void HistoryDiscardedStates(unsigned long long fromDepth)
{
   for (GraphNode& gn : gNodes)
      if (auto* doc = dynamic_cast<Scene2DNode*>(gn.node.get()))
         if (doc->HistorySource() == Scene2DNode::kSourceState && (unsigned long long)doc->HistorySourceDepth() >= fromDepth)
         {
            if (fromDepth == 0)
               doc->SetHistorySource(-1);   // Purge or Clear: every state went, the brush paints from the current one
            else
               doc->DropHistorySource();    // Photoshop: the source state was deleted, the History Brush has none
         }
}

void SnapshotDocsOnSave()
{
   if (!gHistoryOptions.snapshotOnSave)
      return;
   const std::time_t t = std::time(nullptr);
   char name[16] = {};
   std::strftime(name, sizeof(name), "%H:%M:%S", std::localtime(&t));
   for (GraphNode& gn : gNodes)
      if (auto* doc = dynamic_cast<Scene2DNode*>(gn.node.get()))
         doc->SnapshotOnSave(name);
}

namespace
{
   // The 2D document text a History row holds for the document `uid`; empty when the row has none of it.
   std::string StateDocText(int undos, int redos, uint64_t uid)
   {
      if (undos == 0 && redos == 0)
         if (Scene2DNode* doc = DocByUid(uid))
         {
            doc->Layers();
            doc->Commit();
            return doc->DocText();
         }
      Patch::Data data;
      if (!HistoryStatePatch(undos, redos, data))
         return std::string();
      for (const Patch::NodeRecord& rec : data.nodes)
         if (rec.uid == uid)
            for (const auto& [key, value] : rec.params)
               if (key == "s doc")
                  return Patch::UnescapeText(value);
      return std::string();
   }
}

bool View2DHasDocument() { return FindDoc() != nullptr; }

bool SetHistorySourceFromState(int undos, int redos)
{
   Scene2DNode* doc = FindDoc();
   if (doc == nullptr)
      return false;
   const std::string text = StateDocText(undos, redos, UidOf(doc));
   const long long depth = (long long)HistoryCurrentDepth() - undos + redos;
   return depth >= 0 && doc->SetHistorySourceText(text, depth);
}

bool HistorySourceIsState(int undos, int redos)
{
   Scene2DNode* doc = FindDoc();
   return doc != nullptr && doc->HistorySource() == Scene2DNode::kSourceState &&
          doc->HistorySourceDepth() == (long long)HistoryCurrentDepth() - undos + redos;
}

bool NewDocumentFromState(int undos, int redos, const std::string& name)
{
   Scene2DNode* doc = FindDoc();
   if (doc == nullptr)
      return false;
   const std::string text = StateDocText(undos, redos, UidOf(doc));
   if (text.empty())
      return false;
   GraphNode* from = DocGraphNode();
   const ImVec2 at = from != nullptr ? NodePos(*from) : ImVec2(0.0f, 0.0f);
   Scene2DNode* made = MakeDoc(at.x + tok::view2d_ensure_doc_span, at.y, text);   // SpawnNode checkpoints the undo
   if (made == nullptr)
      return false;
   made->MarkFirstSnapshotDone();
   if (gHistoryOptions.firstSnapshot)
      made->AddSnapshot(name.empty() ? UndoLabelAt((size_t)std::max(0, undos)) : name);
   Touch();
   return true;
}

bool View2DImportSvg(const std::string& path)
{
   return ImportSvgInto(FindDoc(), path);
}

bool ImportSvgInto(Scene2DNode* doc, const std::string& path)
{
   if (doc == nullptr)
      return false;
   std::ifstream f(AppPaths::FsPath(path), std::ios::binary);
   if (!f)
      return false;
   const std::string svg((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
   PushUndoCheckpoint("Import SVG");
   doc->Layers();
   const int id = PlaceNew(doc, doc->AddVectorLayer(NewAbove(doc))).id;
   if (!doc->ImportSvg(id, svg))
   {
      doc->RemoveLayer(id);
      return false;
   }
   if (Layer* l = doc->FindLayer(id))
      l->name = std::filesystem::path(path).stem().string();
   doc->Commit();
   SelectOnly(id);
   return true;
}

// Anything with a picture except a document; bare geometry comes in as a solo
// render. Uses the viewport panel's pixel gate, not the output size: a node
// that has not cooked yet reports 0x0.
bool View2DCanAdd(const GraphNode& gn)
{
   INode* n = gn.node.get();
   return n != nullptr && dynamic_cast<Scene2DNode*>(n) == nullptr &&
          (dynamic_cast<IGeometrySource*>(n) != nullptr || CanShowInViewportPanel(gn));
}

bool Is3DNode(INode* n);
// ---- H5: the 2D View for agents (RPC "view2d", CLI `infinite view2d`) ------------------------------------------
// Every write is one batch through a shape gate: each call is checked first (layer ids, field names, kinds, ranges)
// and a bad call fails the whole batch with typed errors and the closest names, the document untouched. A batch that
// passes lands as one undo step "Agent: <label>".
namespace
{
   using nlohmann::json;
   const char* kV2KindNames[Scene2DNode::kKindCount] = { "node", "fill", "group", "paint", "vector", "text", "adjust" };

   std::string V2Key(const std::string& s)
   {
      std::string k;
      for (char c : s)
         if (std::isalnum((unsigned char)c))
            k += (char)std::tolower((unsigned char)c);
      return k;
   }

   int V2Edit(const std::string& a, const std::string& b)
   {
      std::vector<int> row(b.size() + 1);
      for (size_t j = 0; j <= b.size(); j++)
         row[j] = (int)j;
      for (size_t i = 1; i <= a.size(); i++)
      {
         int diag = row[0];
         row[0] = (int)i;
         for (size_t j = 1; j <= b.size(); j++)
         {
            const int up = row[j];
            row[j] = std::min({ row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] == b[j - 1] ? 0 : 1) });
            diag = up;
         }
      }
      return row[b.size()];
   }

   json V2Near(const std::string& want, const std::vector<std::string>& names)
   {
      std::vector<std::pair<int, std::string>> d;
      for (const std::string& n : names)
         d.push_back({ V2Edit(V2Key(want), V2Key(n)), n });
      std::stable_sort(d.begin(), d.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
      json out = json::array();
      for (size_t i = 0; i < d.size() && i < 4; i++)
         out.push_back(d[i].second);
      return out;
   }

   const std::vector<std::string> kV2Extra = { "name", "visible", "blend", "text", "color", "colorB", "is3d", "depthScale", "output", "below" };

   std::vector<std::string> V2FieldNames()
   {
      std::vector<std::string> out;
      for (int f = 0; f < Scene2DNode::kLfCount; f++)
         out.push_back(Scene2DNode::LayerFieldName(f));
      out.insert(out.end(), kV2Extra.begin(), kV2Extra.end());
      return out;
   }

   int V2Field(const std::string& name)
   {
      const std::string k = V2Key(name);
      for (int f = 0; f < Scene2DNode::kLfCount; f++)
         if (V2Key(Scene2DNode::LayerFieldName(f)) == k)
            return f;
      return -1;
   }

   int V2Blend(const json& v)
   {
      const auto& names = BlendModes::Names();
      if (v.is_number_integer())
         return v.get<int>() >= 0 && v.get<int>() < (int)names.size() ? v.get<int>() : -1;
      if (v.is_string())
         for (size_t i = 0; i < names.size(); i++)
            if (V2Key(names[i]) == V2Key(v.get<std::string>()))
               return (int)i;
      return -1;
   }

   bool V2Color(const json& v, float out[4])
   {
      // "#rrggbb" or "#rrggbbaa", as the agent docs and SVG write colours.
      if (v.is_string())
      {
         const std::string h = v.get<std::string>();
         const size_t n = h.size();
         if ((n != 7 && n != 9) || h[0] != '#' || h.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
            return false;
         for (size_t i = 0; i < 4; i++)
            out[i] = 1 + i * 2 < n ? (float)std::stoul(h.substr(1 + i * 2, 2), nullptr, 16) / 255.0f : 1.0f;
         return true;
      }
      if (!v.is_array() || v.size() < tok::view2d_v2_color_limit || v.size() > tok::view2d_v2_color_limit_lg)
         return false;
      for (size_t i = 0; i < v.size(); i++)
      {
         if (!v[i].is_number())
            return false;
         out[i] = std::clamp(v[i].get<float>(), 0.0f, 1.0f);
      }
      if (v.size() == 3)
         out[3] = 1.0f;
      return true;
   }

   json V2Layer(Scene2DNode* doc, const Layer& l)
   {
      json fields = json::object();
      Layer copy = l;
      for (int f = 0; f < Scene2DNode::kLfCount; f++)
         if (Scene2DNode::LayerFieldApplies(l, f))
            if (const float* v = Scene2DNode::LayerFieldPtr(copy, f))
               fields[Scene2DNode::LayerFieldName(f)] = *v;
      json out = { { "id", l.id }, { "kind", kV2KindNames[(int)l.kind] }, { "name", LayerName(l) }, { "parent", l.parent },
                   { "visible", l.visible }, { "blend", BlendModes::Names()[std::clamp(l.blend, 0, (int)BlendModes::Names().size() - 1)] },
                   { "is3d", l.is3d }, { "fields", fields } };
      if (l.kind == Kind::Node)
         if (GraphNode* gn = FindNodeByUid(l.uid))
            out["node"] = gn->index;
      if (l.kind == Kind::Text)
         out["text"] = l.text;
      (void)doc;
      return out;
   }

   struct V2Err
   {
      json list = json::array();
      void Add(size_t call, const char* code, const std::string& msg, json near = nullptr)
      {
         json e = { { "code", code }, { "call", (int)call }, { "message", msg } };
         if (!near.is_null())
            e["near"] = near;
         list.push_back(e);
      }
   };

   // ---- Block 3 (ai-tools.md 3.1-3.6): look, brush, gradient, path / svg, more selections, masks, the Look stack
   // (effects, styles, an adjustment layer's own settings) and the gate's limits.
   constexpr size_t kV2CallsMax = Scene2DNode::kAgentCalls;     // calls in one batch
   constexpr size_t kV2PointsMax = Scene2DNode::kAgentPoints;   // stroke points (x, y pairs) in one batch
   constexpr size_t kV2AddsMax = Scene2DNode::kAgentAdds;       // layers one batch may make
   constexpr size_t kV2TextMax = Scene2DNode::kAgentText;       // svg / path data, bytes
   constexpr int kV2LookMin = Scene2DNode::kAgentLookMin, kV2LookDefault = Scene2DNode::kAgentLookDefault,
                 kV2LookMax = Scene2DNode::kAgentLookMax;
   constexpr size_t kV2RectN = tok::view2d_v2_color_limit_lg;   // a rect's numbers: x0, y0, x1, y1

   // The agent's brush: the last `brush` op's settings, kept between batches as a painter's brush is.
   BrushEngine::Brush& V2Brush()
   {
      static BrushEngine::Brush b = [] {
         BrushEngine::Brush x;
         x.hardness = 1.0f;
         x.size = tok::view2d_v2_apply;   // the size strokes had before the brush op
         return x;
      }();
      return b;
   }

   struct V2Named
   {
      const char* name;
      int value;
   };
   const V2Named kV2Tools[] = { { "brush", BrushEngine::kNormal }, { "eraser", BrushEngine::kErase }, { "behind", BrushEngine::kBehind },
                                { "multiply", BrushEngine::kMultiply }, { "screen", BrushEngine::kScreen }, { "blur", BrushEngine::kBlur },
                                { "sharpen", BrushEngine::kSharpen }, { "dodge", BrushEngine::kDodge }, { "burn", BrushEngine::kBurn },
                                { "clone", BrushEngine::kClone }, { "heal", BrushEngine::kHeal }, { "smudge", BrushEngine::kSmudge },
                                { "sponge", BrushEngine::kSpongeMode }, { "median", BrushEngine::kMedian }, { "push", BrushEngine::kPush },
                                { "twirl", BrushEngine::kTwirl }, { "bloat", BrushEngine::kBloat }, { "pinch", BrushEngine::kPinch } };
   const V2Named kV2Gradients[] = { { "linear", 1 }, { "radial", 2 }, { "angle", 3 }, { "reflected", 4 }, { "diamond", 5 } };
   const V2Named kV2Extends[] = { { "hold", 0 }, { "repeat", 1 }, { "reflect", 2 } };
   const V2Named kV2Targets[] = { { "layer", 0 }, { "mask", 1 }, { "filterMask", 3 } };
   const V2Named kV2StrokePos[] = { { "outside", 0 }, { "inside", 1 }, { "centre", 2 }, { "center", 2 } };

   template <size_t N>
   int V2Pick(const V2Named (&list)[N], const std::string& s)
   {
      for (const V2Named& n : list)
         if (V2Key(n.name) == V2Key(s))
            return n.value;
      return -1;
   }

   template <size_t N>
   std::vector<std::string> V2NamesOf(const V2Named (&list)[N])
   {
      std::vector<std::string> out;
      for (const V2Named& n : list)
         out.push_back(n.name);
      return out;
   }

   int V2Index(const std::vector<std::string>& names, const std::string& s)
   {
      for (size_t i = 0; i < names.size(); i++)
         if (V2Key(names[i]) == V2Key(s))
            return (int)i;
      return -1;
   }

   std::vector<std::string> V2PresetNames()
   {
      std::vector<std::string> out;
      for (const auto& p : BrushEngine::Presets())
         out.push_back(p.name);
      return out;
   }

   std::vector<std::string> V2AdjNames()
   {
      std::vector<std::string> out;
      for (int a = 0; a < Scene2DNode::kAdjCount; a++)
         out.push_back(Scene2DNode::AdjName(a));
      return out;
   }

   std::vector<std::string> V2FxNames()
   {
      std::vector<std::string> out;
      for (int f = 0; f < Scene2DNode::kFxCount; f++)
         out.push_back(Scene2DNode::FxName(f));
      return out;
   }

   std::vector<std::string> V2EffBlendNames()
   {
      return std::vector<std::string>(std::begin(Scene2DNode::kEffBlendNames), std::end(Scene2DNode::kEffBlendNames));
   }

   bool V2Pt(const json& v)
   {
      return v.is_array() && v.size() == 2 && v[0].is_number() && v[1].is_number() && std::isfinite(v[0].get<float>()) &&
             std::isfinite(v[1].get<float>());
   }

   bool V2Nums(const json& v, size_t minN, size_t period)
   {
      if (!v.is_array() || v.size() < minN || (period > 1 && v.size() % period != 0))
         return false;
      for (const json& x : v)
         if (!x.is_number() || !std::isfinite(x.get<float>()))
            return false;
      return true;
   }

   // Brush keys a `brush` op or a stroke may carry.
   const std::vector<std::string> kV2BrushKeys = { "preset", "tool", "tip", "size", "hardness", "opacity", "flow", "spacing", "angle",
                                                   "roundness", "smoothing", "jitter", "wet", "pressureSize", "pressureOpacity", "color",
                                                   "taperIn", "taperOut" };

   void V2BrushCheck(size_t i, const json& c, V2Err& err, bool strict)
   {
      for (auto it = c.begin(); it != c.end(); ++it)
      {
         const std::string& k = it.key();
         const json& v = it.value();
         if (k == "op")
            continue;
         if (k == "preset")
         {
            if (!v.is_string() || V2Index(V2PresetNames(), v.get<std::string>()) < 0)
               err.Add(i, "E_ENUM", "not a brush preset", V2Near(v.is_string() ? v.get<std::string>() : "", V2PresetNames()));
         }
         else if (k == "tool")
         {
            if (!v.is_string() || V2Pick(kV2Tools, v.get<std::string>()) < 0)
               err.Add(i, "E_ENUM", "not a brush tool", V2Near(v.is_string() ? v.get<std::string>() : "", V2NamesOf(kV2Tools)));
         }
         else if (k == "tip")
         {
            if (!v.is_string() || V2Index(BrushEngine::TipNames(), v.get<std::string>()) < 0)
               err.Add(i, "E_ENUM", "not a brush tip", V2Near(v.is_string() ? v.get<std::string>() : "", BrushEngine::TipNames()));
         }
         else if (k == "pressureSize" || k == "pressureOpacity")
         {
            if (!v.is_boolean())
               err.Add(i, "E_VALUE", "'" + k + "' wants true or false");
         }
         else if (k == "color")
         {
            float tmp[4];
            if (!V2Color(v, tmp))
               err.Add(i, "E_VALUE", "'color' wants [r, g, b], 0..1");
         }
         else if (std::find(kV2BrushKeys.begin(), kV2BrushKeys.end(), k) != kV2BrushKeys.end())
         {
            if (!v.is_number() || !std::isfinite(v.get<float>()))
               err.Add(i, "E_VALUE", "'" + k + "' wants a number");
         }
         else if (strict)
            err.Add(i, "E_FIELD", "no brush setting '" + k + "'", V2Near(k, kV2BrushKeys));
      }
   }

   void V2BrushFrom(const json& c, BrushEngine::Brush& b)
   {
      if (c.contains("preset"))
      {
         const int p = V2Index(V2PresetNames(), c["preset"].get<std::string>());
         if (p >= 0)
         {
            float keep[3];
            std::copy(b.color, b.color + 3, keep);
            b = BrushEngine::Presets()[(size_t)p].brush;
            std::copy(keep, keep + 3, b.color);   // a preset is a tip, not a colour
         }
      }
      auto num = [&](const char* k, float& dst, float lo, float hi) {
         if (c.contains(k) && c[k].is_number())
            dst = std::clamp(c[k].get<float>(), lo, hi);
      };
      num("size", b.size, 1.0f, 5000.0f);
      num("hardness", b.hardness, 0.0f, 1.0f);
      num("opacity", b.opacity, 0.0f, 1.0f);
      num("flow", b.flow, 0.01f, 1.0f);
      num("spacing", b.spacing, 0.01f, 10.0f);
      num("angle", b.angle, -360.0f, 360.0f);
      num("roundness", b.roundness, 0.05f, 1.0f);
      num("smoothing", b.smoothing, 0.0f, 1.0f);
      num("jitter", b.jitter, 0.0f, 4.0f);
      num("wet", b.wet, 0.0f, 1.0f);
      num("taperIn", b.taperIn, 0.0f, 5000.0f);
      num("taperOut", b.taperOut, 0.0f, 5000.0f);
      if (c.contains("tool"))
         b.mode = std::max(0, V2Pick(kV2Tools, c["tool"].get<std::string>()));
      if (c.contains("tip"))
         b.tip = std::max(0, V2Index(BrushEngine::TipNames(), c["tip"].get<std::string>()));
      if (c.contains("pressureSize"))
         b.pressureSize = c["pressureSize"].get<bool>();
      if (c.contains("pressureOpacity"))
         b.pressureOpacity = c["pressureOpacity"].get<bool>();
      if (c.contains("color"))
      {
         float rgba[4];
         V2Color(c["color"], rgba);
         std::copy(rgba, rgba + 3, b.color);
      }
   }

   // `look`: the picture (or one layer, or a region) as a PNG no bigger than `max` a side, and what changed since the
   // last look at the same thing. Rows top first.
   struct V2LookMemo
   {
      std::vector<uint8_t> px;
      int w = 0, h = 0;
   };
   std::map<std::string, V2LookMemo>& V2LookMemos()
   {
      static std::map<std::string, V2LookMemo> m;
      return m;
   }

   bool V2Look(Scene2DNode* doc, const json& p, json& out, std::string& error)
   {
      static int sLookFrame = 1 << 27;
      auto fail = [&](const char* code, const std::string& msg) {
         out = { { "ok", false }, { "errors", json::array({ { { "code", code }, { "message", msg } } }) } };
         return true;
      };
      if (doc == nullptr)
         return fail("E_LAYER", "no 2D document is open");
      const int W = doc->Doc().w, H = doc->Doc().h;
      const int layer = p.value("layer", 0);
      if (layer != 0 && doc->FindLayer(layer) == nullptr)
         return fail("E_LAYER", "no layer " + std::to_string(layer));
      int x0 = 0, y0 = 0, x1 = W, y1 = H;
      if (p.contains("rect"))
      {
         const json& r = p["rect"];
         if (!(V2Nums(r, kV2RectN, kV2RectN) && r.size() == kV2RectN))
            return fail("E_SHAPE", "'rect' wants [x0, y0, x1, y1] in document px");
         x0 = (int)std::floor(std::min(r[0].get<float>(), r[2].get<float>()));
         x1 = (int)std::ceil(std::max(r[0].get<float>(), r[2].get<float>()));
         y0 = (int)std::floor(std::min(r[1].get<float>(), r[3].get<float>()));
         y1 = (int)std::ceil(std::max(r[1].get<float>(), r[3].get<float>()));
      }
      const int mx = std::clamp(p.value("max", kV2LookDefault), kV2LookMin, kV2LookMax);
      std::vector<uint8_t> img;
      int ow = 0, oh = 0;
      float k = 1.0f;
      if (!doc->AgentLook(layer, x0, y0, x1, y1, mx, ++sLookFrame, img, ow, oh, k))
      {
         if (p.contains("rect"))
            return fail("E_SHAPE", "'rect' is off the document or empty");
         error = layer != 0 ? "could not draw layer " + std::to_string(layer) : std::string("the picture is not ready");
         return true;
      }
      x0 = std::clamp(x0, 0, W), x1 = std::clamp(x1, 0, W), y0 = std::clamp(y0, 0, H), y1 = std::clamp(y1, 0, H);
      // What changed since the last look at the same layer, region and size.
      const std::string key = std::to_string(layer) + ":" + std::to_string(x0) + "," + std::to_string(y0) + "," + std::to_string(x1) + "," +
                              std::to_string(y1) + ":" + std::to_string(mx);
      V2LookMemo& memo = V2LookMemos()[key];
      json diff = nullptr;
      if (memo.w == ow && memo.h == oh)
      {
         int box[kV2RectN];
         double mean = 0;
         const bool moved = Scene2DNode::AgentLookDiff(memo.px, img, ow, oh, box, mean);
         diff = { { "mean", mean }, { "changed", nullptr } };
         if (moved)
            diff["changed"] = { x0 + box[0] / k, y0 + box[1] / k, x0 + box[2] / k, y0 + box[3] / k };
      }
      memo.px = img;
      memo.w = ow;
      memo.h = oh;
      std::vector<uint8_t> png;
      stbi_write_png_to_func([](void* ctx, void* data, int size) {
         auto* v = (std::vector<uint8_t>*)ctx;
         v->insert(v->end(), (uint8_t*)data, (uint8_t*)data + size);
      }, &png, ow, oh, 4, img.data(), ow * 4);
      if (png.empty())
      {
         error = "could not encode the PNG";
         return true;
      }
      out = { { "ok", true }, { "size", { ow, oh } }, { "doc", { W, H } }, { "rect", { x0, y0, x1, y1 } }, { "scale", k }, { "diff", diff } };
      if (p.value("inline", false))
         out["png"] = Base64::Encode(png.data(), png.size());
      else
      {
         namespace fs = std::filesystem;
         fs::path file = p.contains("path") && p["path"].is_string() ? fs::path(p["path"].get<std::string>())
                                                                      : fs::path(AppPaths::AppSupportDir()) / "Agent" /
                                                                           ("look" + (layer != 0 ? "-layer" + std::to_string(layer) : std::string()) + ".png");
         std::error_code ec;
         fs::create_directories(file.parent_path(), ec);
         std::ofstream f(file, std::ios::binary);
         if (!f.write((const char*)png.data(), (std::streamsize)png.size()))
         {
            error = "could not write " + file.string();
            return true;
         }
         out["path"] = file.string();
      }
      return true;
   }

   // A `path` op's shapes in document px: SVG path data, a polyline, or anchors with handles.
   bool V2PathShapes(const json& c, std::vector<Scene2DNode::Shape>& out, std::string& why)
   {
      out.clear();
      if (c.contains("d"))
      {
         if (!c["d"].is_string() || c["d"].get<std::string>().size() > kV2TextMax)
         {
            why = "'d' wants SVG path data (under 1 MB)";
            return false;
         }
         return Scene2DNode::PathDataToShapes(c["d"].get<std::string>(), out, &why);
      }
      const bool anchors = c.contains("anchors");
      const json& v = anchors ? c["anchors"] : c.contains("points") ? c["points"] : json();
      if (!V2Nums(v, anchors ? 12 : 4, anchors ? 6 : 2))
      {
         why = anchors ? "'anchors' wants [x, y, inX, inY, outX, outY, ...] (two anchors or more)"
                       : "give 'd' (SVG path data), 'points' [x0, y0, x1, y1, ...] or 'anchors'";
         return false;
      }
      Scene2DNode::Shape s;
      s.type = Scene2DNode::Shape::kPath;
      for (size_t k = 0; k < v.size(); k += anchors ? 6 : 2)
         if (anchors)
            for (size_t j = 0; j < 6; j++)
               s.pts.push_back(v[k + j].get<float>());
         else
            s.pts.insert(s.pts.end(), { v[k].get<float>(), v[k + 1].get<float>(), v[k].get<float>(), v[k + 1].get<float>(),
                                        v[k].get<float>(), v[k + 1].get<float>() });
      s.closed = c.value("closed", false);
      out.push_back(s);
      return true;
   }

   // Fill and stroke for a `path` op: "fill": colour or false, "stroke": colour or false, "width".
}
namespace v2d
{
   void V2PathStyle(const json& c, std::vector<Scene2DNode::Shape>& shapes)
   {
      for (Scene2DNode::Shape& s : shapes)
      {
         float rgba[4];
         if (c.contains("fill"))
         {
            s.fillOn = !c["fill"].is_boolean() && !c["fill"].is_null() && V2Color(c["fill"], rgba);
            if (s.fillOn)
               std::copy(rgba, rgba + 4, s.fillC);
         }
         else
            s.fillOn = s.closed;
         if (c.contains("stroke"))
         {
            s.strokeOn = !c["stroke"].is_boolean() && !c["stroke"].is_null() && V2Color(c["stroke"], rgba);
            if (s.strokeOn)
               std::copy(rgba, rgba + 4, s.strokeC);
         }
         else
            s.strokeOn = !s.closed;   // an open path with nothing said shows as a line
         // "strokeGradient": {"kind": "linear" | "radial" | "reflected" | "conical", "angle": degrees, "stops": [[t, colour], ...]}
         if (c.contains("strokeGradient") && c["strokeGradient"].is_object())
         {
            const json& g = c["strokeGradient"];
            static const char* kKinds[5] = { "solid", "linear", "radial", "reflected", "conical" };
            const std::string kind = g.value("kind", std::string("linear"));
            s.strokeType = 1;
            for (int k = 0; k < 5; k++)
               if (kind == kKinds[k])
                  s.strokeType = k;
            const float ang = g.value("angle", s.strokeAngle);
            if (std::isfinite(ang))
               s.strokeAngle = ang;
            s.strokeStops.clear();
            if (g.contains("stops") && g["stops"].is_array())
               for (const json& st : g["stops"])
               {
                  Scene2DNode::GradStop gs;
                  if (st.is_array() && st.size() == 2 && st[0].is_number() && V2Color(st[1], gs.c) &&
                      s.strokeStops.size() < (size_t)Scene2DNode::kMaxStops)
                  {
                     gs.t = std::clamp(st[0].get<float>(), 0.0f, 1.0f);
                     s.strokeStops.push_back(gs);
                  }
               }
            Scene2DNode::SortStops(s.strokeStops);
            if (s.strokeStops.size() < (size_t)params::view2d::min_stroke_stops)
               s.strokeStops.clear();
            s.strokeOn = s.strokeOn || s.strokeType > 0;
         }
         if (c.contains("width"))
            s.width = std::clamp(c["width"].get<float>(), 0.0f, Scene2DNode::kAgentStrokeMax);
      }
   }
}
namespace
{

   // A Depth Select an agent asked for while the depth map was still being made: finished when it lands.
   struct V2DepthJob
   {
      bool on = false;
      float lo = Scene2DNode::kAgentDepthLo, hi = 1.0f, soft = Scene2DNode::kAgentDepthSoft;
      bool invert = false;
      int op = 0;
   };
   V2DepthJob& V2Depth()
   {
      static V2DepthJob j;
      return j;
   }

   // Finishes a waiting agent Depth Select; true when the selection changed.
}
namespace v2d
{
   bool V2DepthTick(Scene2DNode* doc)
   {
      V2DepthJob& j = V2Depth();
      if (!j.on || doc == nullptr || !doc->LiveSelActive())
      {
         j.on = false;
         return false;
      }
      const int state = doc->LiveDepthPoll();
      if (state == 0)
         return false;
      j.on = false;
      if (state < 0)
      {
         doc->LiveSelEnd(false);
         return false;
      }
      doc->DepthPreview(j.lo, j.hi, j.soft, j.invert, j.op);
      doc->LiveSelEnd(true);
      return true;
   }
}
namespace
{

   // Shape gate for one call. `made` holds the kinds the batch's earlier adds will make (layer -1 = the last one).
   void V2Check(Scene2DNode* doc, size_t i, const json& c, std::vector<Kind>& made, V2Err& err)
   {
      const std::string op = c.value("op", std::string());
      auto layerKind = [&](const char* key, bool required, Kind& kind) {
         if (!c.contains(key))
         {
            if (required)
               err.Add(i, "E_LAYER", std::string("'") + key + "' is missing");
            return false;
         }
         if (!c[key].is_number_integer())
         {
            err.Add(i, "E_LAYER", std::string("'") + key + "' wants a layer id");
            return false;
         }
         const int id = c[key].get<int>();
         if (id == -1)
         {
            if (made.empty())
            {
               err.Add(i, "E_LAYER", "layer -1 means the batch's last add; there is none before this call");
               return false;
            }
            kind = made.back();
            return true;
         }
         const Layer* l = doc != nullptr ? doc->FindLayer(id) : nullptr;
         if (l == nullptr)
         {
            json ids = json::array();
            if (doc != nullptr)
               for (const Layer& x : doc->Layers())
                  ids.push_back(x.id);
            err.Add(i, "E_LAYER", "no layer " + std::to_string(id), ids);
            return false;
         }
         kind = l->kind;
         return true;
      };
      Kind kind = Kind::Fill;
      if (op == "add")
      {
         const std::string k = c.value("kind", std::string());
         int found = -1;
         for (int n = 0; n < Scene2DNode::kKindCount; n++)
            if (k == kV2KindNames[n])
               found = n;
         if (found < 0 || found == (int)Kind::Vector)
         {
            err.Add(i, "E_KIND", "'" + k + "' is not a kind to add", json::array({ "fill", "text", "paint", "group", "adjust", "node" }));
            return;
         }
         if (found == (int)Kind::Node)
         {
            GraphNode* gn = c.contains("node") && c["node"].is_number_integer() ? FindNodeByIndex(c["node"].get<int>()) : nullptr;
            if (gn == nullptr)
               err.Add(i, "E_NODE", "'node' wants a canvas node index");
            else if (!View2DCanAdd(*gn))
               err.Add(i, "E_NODE", "node " + std::to_string(gn->index) + " (" + gn->typeName + ") cannot be a layer");
         }
         if (found == (int)Kind::Adjust)
         {
            const std::string t = c.value("type", std::string("Pixelate"));
            std::vector<std::string> names;
            bool ok = false;
            for (int a = 0; a < Scene2DNode::kAdjCount; a++)
            {
               names.push_back(Scene2DNode::AdjName(a));
               ok = ok || V2Key(names.back()) == V2Key(t);
            }
            if (!ok)
               err.Add(i, "E_ENUM", "'" + t + "' is not an adjustment", V2Near(t, names));
         }
         if (c.contains("above"))
            layerKind("above", false, kind);
         made.push_back((Kind)found);
      }
      else if (op == "set")
      {
         if (!layerKind("layer", true, kind))
            return;
         if (!c.contains("values") || !c["values"].is_object())
         {
            err.Add(i, "E_SHAPE", "'values' wants an object of field: value");
            return;
         }
         Layer probe;
         probe.kind = kind;
         probe.is3d = true;
         for (auto it = c["values"].begin(); it != c["values"].end(); ++it)
         {
            const std::string key = it.key();
            const json& v = it.value();
            const int f = V2Field(key);
            if (f >= 0)
            {
               if (!v.is_number())
                  err.Add(i, "E_VALUE", "'" + key + "' wants a number");
               else if (!Scene2DNode::LayerFieldApplies(probe, f))
                  err.Add(i, "E_FIELD_NA", "'" + key + "' does not apply to a " + kV2KindNames[(int)kind] + " layer");
               continue;
            }
            const std::string k = V2Key(key);
            if (k == "name" || k == "text")
            {
               if (!v.is_string())
                  err.Add(i, "E_VALUE", "'" + key + "' wants a string");
               else if (k == "text" && kind != Kind::Text)
                  err.Add(i, "E_FIELD_NA", "'text' is for text layers");
            }
            else if (k == "visible" || k == "is3d" || k == "output" || k == "below")
            {
               if (!v.is_boolean())
                  err.Add(i, "E_VALUE", "'" + key + "' wants true or false");
            }
            else if (k == "blend")
            {
               if (V2Blend(v) < 0)
                  err.Add(i, "E_ENUM", "not a blend mode", V2Near(v.is_string() ? v.get<std::string>() : "", BlendModes::Names()));
            }
            else if (k == "color" || k == "colorb")
            {
               float tmp[4];
               if (!V2Color(v, tmp))
                  err.Add(i, "E_VALUE", "'" + key + "' wants [r, g, b] or [r, g, b, a], 0..1");
            }
            else if (k == "depthscale")
            {
               if (!v.is_number() || std::fabs(v.get<float>()) < 0.01f)
                  err.Add(i, "E_VALUE", "'depthScale' wants a number, not near 0");
            }
            else
               err.Add(i, "E_FIELD", "no field '" + key + "'", V2Near(key, V2FieldNames()));
         }
      }
      else if (op == "move")
      {
         Kind k2;
         layerKind("layer", true, kind);
         layerKind("target", true, k2);
         if (c.value("into", false) && k2 != Kind::Group)
            err.Add(i, "E_LAYER", "'into' wants a group target");
      }
      else if (op == "remove")
         layerKind("layer", true, kind);
      else if (op == "select")
      {
         const std::string how = c.value("shape", std::string("rect"));
         static const std::vector<std::string> kShapes = { "rect", "ellipse", "all", "none", "invert", "expand", "contract",
                                                           "smooth", "border", "feather", "object", "subject", "color_range",
                                                           "grow", "similar", "depth" };
         const bool hasRect = c.contains("rect") && c["rect"].is_array() && c["rect"].size() == 4;
         const bool hasAt = c.contains("at") && c["at"].is_array() && c["at"].size() == 2;
         if (std::find(kShapes.begin(), kShapes.end(), how) == kShapes.end())
            err.Add(i, "E_ENUM", "'" + how + "' is not a selection shape", V2Near(how, kShapes));
         else if ((how == "rect" || how == "ellipse") && !hasRect)
            err.Add(i, "E_SHAPE", "'rect' wants [x0, y0, x1, y1] in document px");
         else if (how == "object" && !hasRect && !hasAt)
            err.Add(i, "E_SHAPE", "'object' wants 'rect' [x0, y0, x1, y1] (a box) or 'at' [x, y] (a click) in document px");
         else if (how == "object" && !hasRect && !AiSelect::Available())
            err.Add(i, "E_MISSING", "a click needs the \"select\" pack (" + AiSelect::Missing() + "); give 'rect' for the classic box");
         else if ((how == "expand" || how == "contract" || how == "smooth" || how == "border" || how == "feather") &&
                  c.contains("px") && !c["px"].is_number())
            err.Add(i, "E_VALUE", "'px' wants a number, 1..100");
         else if (how == "color_range")
         {
            const bool s = c.contains("samples") && c["samples"].is_array() && !c["samples"].empty();
            const bool k = c.contains("colors") && c["colors"].is_array() && !c["colors"].empty();
            if (!s && !k)
               err.Add(i, "E_SHAPE", "'color_range' wants 'samples' [[x, y], ...] (document px) or 'colors' [[r, g, b], ...]");
            if (s)
               for (const json& q : c["samples"])
                  if (!V2Pt(q))
                     err.Add(i, "E_SHAPE", "each sample is [x, y] in document px");
            float tmp[4];
            if (k)
               for (const json& q : c["colors"])
                  if (!V2Color(q, tmp))
                     err.Add(i, "E_VALUE", "each colour is [r, g, b], 0..1");
            if (c.contains("fuzziness") && !c["fuzziness"].is_number())
               err.Add(i, "E_VALUE", "'fuzziness' wants a number, 0..200");
         }
         else if ((how == "grow" || how == "similar") && c.contains("tolerance") && !c["tolerance"].is_number())
            err.Add(i, "E_VALUE", "'tolerance' wants a number, 0..255");
         else if (how == "depth")
         {
            if (c.contains("near") && !(V2Nums(c["near"], 2, 2) && c["near"].size() == 2))
               err.Add(i, "E_VALUE", "'near' wants [lo, hi]: 1 nearest, 0 farthest");
            if (!AiSelect::DepthAvailable())
               err.Add(i, "E_MISSING", "depth needs the depth model (Settings > AI models)");
         }
      }
      else if (op == "fill" || op == "stroke")
      {
         const int target = op == "stroke" && c.contains("target") && c["target"].is_string() ? V2Pick(kV2Targets, c["target"].get<std::string>()) : 0;
         if (target < 0)
            err.Add(i, "E_ENUM", "'target' wants layer, mask or filterMask", V2NamesOf(kV2Targets));
         if (layerKind("layer", true, kind) && kind != Kind::Paint && target == 0)
            err.Add(i, "E_FIELD_NA", op + " paints on a paint layer");
         float tmp[4];
         if (c.contains("color") && !V2Color(c["color"], tmp))
            err.Add(i, "E_VALUE", "'color' wants [r, g, b], 0..1");
         if (op == "fill" && !(c.contains("at") && c["at"].is_array() && c["at"].size() == 2))
            err.Add(i, "E_SHAPE", "'at' wants [x, y] in document px");
         if (op == "stroke" && !(c.contains("points") && c["points"].is_array() && c["points"].size() >= tok::view2d_v2_check_limit && c["points"].size() % tok::view2d_points_period == 0))
            err.Add(i, "E_SHAPE", "'points' wants [x0, y0, x1, y1, ...] in document px");
         else if (op == "stroke")
         {
            const size_t n = c["points"].size() / tok::view2d_points_period;
            if (c.contains("pressure") && !(V2Nums(c["pressure"], n, 1) && c["pressure"].size() == n))
               err.Add(i, "E_SHAPE", "'pressure' wants one number (0..1) per point");
            if (c.contains("tilt") && !(V2Nums(c["tilt"], 2 * n, 2) && c["tilt"].size() == 2 * n))
               err.Add(i, "E_SHAPE", "'tilt' wants [tx, ty] per point, -1..1");
            if (c.contains("sourceOffset") && !V2Pt(c["sourceOffset"]))
               err.Add(i, "E_SHAPE", "'sourceOffset' wants [dx, dy] in document px (clone and heal)");
            V2BrushCheck(i, c, err, false);
         }
         if (op == "fill" && c.contains("sampleAll") && !c["sampleAll"].is_boolean())
            err.Add(i, "E_VALUE", "'sampleAll' wants true or false");
      }
      else if (op == "brush")
         V2BrushCheck(i, c, err, true);
      else if (op == "gradient")
      {
         if (layerKind("layer", true, kind) && kind != Kind::Paint)
            err.Add(i, "E_FIELD_NA", "gradient paints on a paint layer");
         if (!(c.contains("from") && V2Pt(c["from"])) || !(c.contains("to") && V2Pt(c["to"])))
            err.Add(i, "E_SHAPE", "'from' and 'to' want [x, y] in document px");
         float tmp[4];
         if (c.contains("colors") && (!c["colors"].is_array() || c["colors"].size() != 2 || !V2Color(c["colors"][0], tmp) ||
                                      !V2Color(c["colors"][1], tmp)))
            err.Add(i, "E_VALUE", "'colors' wants two colours [[r, g, b], [r, g, b]]");
         for (const char* k : { "color", "colorB" })
            if (c.contains(k) && !V2Color(c[k], tmp))
               err.Add(i, "E_VALUE", std::string("'") + k + "' wants [r, g, b], 0..1");
         if (c.contains("kind") && (!c["kind"].is_string() || V2Pick(kV2Gradients, c["kind"].get<std::string>()) < 0))
            err.Add(i, "E_ENUM", "not a gradient kind", V2Near(c["kind"].is_string() ? c["kind"].get<std::string>() : "", V2NamesOf(kV2Gradients)));
         if (c.contains("extend") && (!c["extend"].is_string() || V2Pick(kV2Extends, c["extend"].get<std::string>()) < 0))
            err.Add(i, "E_ENUM", "not a way past the ends", V2NamesOf(kV2Extends));
      }
      else if (op == "path" || op == "svg")
      {
         if (c.contains("above"))
            layerKind("above", false, kind);
         if (op == "path")
         {
            std::vector<Scene2DNode::Shape> shapes;
            std::string why;
            if (!V2PathShapes(c, shapes, why))
               err.Add(i, "E_SHAPE", why.empty() ? std::string("the path data does not parse") : why);
            float tmp[4];
            for (const char* k : { "fill", "stroke" })
               if (c.contains(k) && !c[k].is_boolean() && !c[k].is_null() && !V2Color(c[k], tmp))
                  err.Add(i, "E_VALUE", std::string("'") + k + "' wants a colour [r, g, b(, a)] or false");
            if (c.contains("width") && !c["width"].is_number())
               err.Add(i, "E_VALUE", "'width' wants a number, px");
            made.push_back(Kind::Vector);
         }
         else
         {
            std::vector<Scene2DNode::SvgItem> items;
            float w = 0, h = 0;
            std::string why;
            if (!c.contains("svg") || !c["svg"].is_string() || c["svg"].get<std::string>().size() > kV2TextMax)
               err.Add(i, "E_SHAPE", "'svg' wants the SVG text (under 1 MB)");
            else if (!Scene2DNode::SvgToItems(c["svg"].get<std::string>(), items, w, h, &why) || items.empty())
               err.Add(i, "E_SHAPE", why.empty() ? std::string("no shapes to import in the SVG") : why);
            if (c.contains("at") && !V2Pt(c["at"]))
               err.Add(i, "E_SHAPE", "'at' wants [x, y] in document px (the SVG's top left)");
            if (c.contains("scale") && !(c["scale"].is_number() && c["scale"].get<float>() > 0.0f))
               err.Add(i, "E_VALUE", "'scale' wants a number above 0");
            made.push_back(items.size() > 1 ? Kind::Group : Kind::Vector);
         }
      }
      else if (op == "mask")
      {
         static const std::vector<std::string> kActs = { "add", "fromSelection", "invert", "apply", "remove" };
         const std::string a = c.value("action", std::string());
         layerKind("layer", true, kind);
         if (V2Index(kActs, a) < 0)
            err.Add(i, "E_ENUM", "'action' wants one of these", V2Near(a, kActs));
      }
      else if (op == "effect")
      {
         static const std::vector<std::string> kActs = { "add", "set", "remove" };
         const std::string a = c.value("action", std::string("add"));
         Kind lk = Kind::Fill;
         const bool hasLayer = layerKind("layer", true, lk);
         if (V2Index(kActs, a) < 0)
            err.Add(i, "E_ENUM", "'action' wants add, set or remove", V2Near(a, kActs));
         if (a == "add" && !(c.contains("name") && c["name"].is_string() && V2Index(V2AdjNames(), c["name"].get<std::string>()) >= 0))
            err.Add(i, "E_ENUM", "'name' wants an adjustment", V2Near(c.value("name", std::string()), V2AdjNames()));
         if ((a == "remove" || (a == "set" && !(hasLayer && lk == Kind::Adjust))) && !(c.contains("index") && c["index"].is_number_integer()))
            err.Add(i, "E_SHAPE", "'index' wants the effect's place in the layer's stack (0 = first)");
         if (hasLayer && c.contains("index") && c["index"].is_number_integer() && c["layer"].get<int>() != -1)
         {
            const Layer* l = doc != nullptr ? doc->FindLayer(c["layer"].get<int>()) : nullptr;
            const int ix = c["index"].get<int>();
            if (l != nullptr && (ix < 0 || ix >= (int)l->effects.size()))
               err.Add(i, "E_LAYER", "layer " + std::to_string(l->id) + " has " + std::to_string(l->effects.size()) + " effects");
         }
         if (c.contains("blend") && (!c["blend"].is_string() || V2Index(V2EffBlendNames(), c["blend"].get<std::string>()) < 0))
            err.Add(i, "E_ENUM", "not an effect blend", V2EffBlendNames());
         if (c.contains("points") && !V2Nums(c["points"], 4, 2))
            err.Add(i, "E_VALUE", "'points' wants curve points [x0, y0, x1, y1, ...], 0..1");
         if (c.contains("levels") && !(V2Nums(c["levels"], 4, 4) && c["levels"].size() == 4))
            err.Add(i, "E_VALUE", "'levels' wants [inBlack, inWhite, outBlack, outWhite], 0..1");
         if (c.contains("params") && !V2Nums(c["params"], 0, 1))
            err.Add(i, "E_VALUE", "'params' wants numbers");
         float tmp[4];
         for (const char* k : { "colorA", "colorB" })
            if (c.contains(k) && !V2Color(c[k], tmp))
               err.Add(i, "E_VALUE", std::string("'") + k + "' wants [r, g, b], 0..1");
      }
      else if (op == "style")
      {
         layerKind("layer", true, kind);
         if (!(c.contains("name") && c["name"].is_string() && V2Index(V2FxNames(), c["name"].get<std::string>()) >= 0))
            err.Add(i, "E_ENUM", "'name' wants a layer style", V2Near(c.value("name", std::string()), V2FxNames()));
         float tmp[4];
         if (c.contains("color") && !V2Color(c["color"], tmp))
            err.Add(i, "E_VALUE", "'color' wants [r, g, b(, a)], 0..1");
         if (c.contains("position") && (!c["position"].is_string() || V2Pick(kV2StrokePos, c["position"].get<std::string>()) < 0))
            err.Add(i, "E_ENUM", "'position' wants outside, inside or centre");
         for (const char* k : { "angle", "distance", "size", "spread", "opacity" })
            if (c.contains(k) && !c[k].is_number())
               err.Add(i, "E_VALUE", std::string("'") + k + "' wants a number");
      }
      else
         err.Add(i, "E_OP", "'" + op + "' is not an op",
                 V2Near(op, { "add", "set", "move", "remove", "select", "fill", "stroke", "brush", "gradient", "path", "svg", "mask",
                              "effect", "style" }));
   }

   // Applies one call that passed the gate; false when it still could not (the batch rolls back).
   bool V2Apply(Scene2DNode* doc, const json& c, int& last, json& made)
   {
      const std::string op = c.value("op", std::string());
      auto id = [&](const char* key) { const int v = c.value(key, 0); return v == -1 ? last : v; };
      if (op == "add")
      {
         const std::string k = c.value("kind", std::string());
         const int above = c.contains("above") ? id("above") : 0;
         int nid = 0;
         if (k == "paint")
            nid = doc->AddPaintLayer(above);
         else if (k == "node")
         {
            GraphNode* gn = FindNodeByIndex(c["node"].get<int>());
            if (gn == nullptr)
               return false;
            Layer& l = doc->AddLayer(Kind::Node, gn->uid, above);
            l.is3d = Is3DNode(gn->node.get());
            nid = l.id;
         }
         else
         {
            const Kind kind = k == "fill" ? Kind::Fill : k == "text" ? Kind::Text : k == "group" ? Kind::Group : Kind::Adjust;
            Layer& l = doc->AddLayer(kind, 0, above);
            if (kind == Kind::Text)
               l.text = c.value("text", std::string("Text"));
            if (kind == Kind::Adjust)
            {
               const std::string t = c.value("type", std::string("Pixelate"));
               for (int a = 0; a < Scene2DNode::kAdjCount; a++)
                  if (V2Key(Scene2DNode::AdjName(a)) == V2Key(t))
                     l.adjType = a;
               l.adjAmt = l.adjTo = Scene2DNode::AdjDefault(l.adjType);
               Scene2DNode::StartColours(l);
            }
            nid = l.id;
         }
         doc->Commit();
         last = nid;
         made.push_back(nid);
         return nid > 0;
      }
      if (op == "set")
      {
         Layer* l = doc->FindLayer(id("layer"));
         if (l == nullptr)
            return false;
         for (auto it = c["values"].begin(); it != c["values"].end(); ++it)
         {
            const json& v = it.value();
            const int f = V2Field(it.key());
            if (f >= 0)
            {
               float lo = 0, hi = 0;
               doc->LayerFieldRange(*l, f, lo, hi);
               if (float* p = Scene2DNode::LayerFieldPtr(*l, f))
                  *p = hi > lo ? std::clamp(v.get<float>(), lo, hi) : v.get<float>();
               continue;
            }
            const std::string k = V2Key(it.key());
            if (k == "name")
               l->name = v.get<std::string>();
            else if (k == "text")
               l->text = v.get<std::string>();
            else if (k == "visible")
               l->visible = v.get<bool>();
            else if (k == "is3d")
               l->is3d = v.get<bool>();
            else if (k == "output")
               l->output = v.get<bool>();
            else if (k == "below")
               l->below = v.get<bool>() && doc->CanTakeBelow(*l);
            else if (k == "blend")
               l->blend = V2Blend(v);
            else if (k == "depthscale")
               l->sz = v.get<float>();
            else if (k == "color" || k == "colorb")
            {
               float rgba[4];
               V2Color(v, rgba);
               float* dst = k == "colorb" ? l->colorB : l->kind == Kind::Text ? l->textC : l->colorA;
               std::copy(rgba, rgba + 4, dst);
            }
         }
         doc->Commit();
         return true;
      }
      if (op == "move")
      {
         doc->MoveLayer(id("layer"), id("target"), c.value("below", false), c.value("into", false));
         doc->Commit();
         return true;
      }
      if (op == "remove")
      {
         doc->RemoveLayer(id("layer"));
         doc->Commit();
         return true;
      }
      if (op == "select")
      {
         const std::string how = c.value("shape", std::string("rect"));
         const std::string mode = c.value("mode", std::string("new"));
         const int sop = mode == "add" ? Scene2DNode::kSelAdd : mode == "subtract" ? Scene2DNode::kSelSub
                       : mode == "intersect" ? Scene2DNode::kSelIntersect : Scene2DNode::kSelNew;
         if (how == "all")
            doc->SelectAll();
         else if (how == "none")
            doc->Deselect();
         else if (how == "invert")
            doc->InvertSelection();
         else if (how == "expand" || how == "contract" || how == "smooth" || how == "border" || how == "feather")
            doc->ModifySelection(how == "expand" ? 0 : how == "contract" ? 1 : how == "smooth" ? 2 : how == "feather" ? 5 : 3,
                                 std::clamp((int)std::lround(c.value("px", 4.0)), 1, 100));
         else if (how == "object" || how == "subject")
         {
            // The same tools as the bar: the whole picture by default, or one paint layer. The analysis can take a
            // second: the selection then lands after the batch, and the reply says "selection": "analysing".
            const bool all = c.value("allLayers", true);
            const int lid = c.contains("layer") ? id("layer") : 0;
            if (how == "subject")
               return doc->SelectSubject(sop, all, lid);
            float r[4];
            if (c.contains("rect"))
               for (int k = 0; k < 4; k++)
                  r[k] = c["rect"][k].get<float>();
            else
               r[0] = r[2] = c["at"][0].get<float>(), r[1] = r[3] = c["at"][1].get<float>();
            if (doc->SelectObjectAi(r[0], r[1], r[2], r[3], sop, all, lid) == 0)
            {
               if (r[0] == r[2] && r[1] == r[3])
                  return doc->SelectObjectPoint(r[0], r[1], sop, all, lid);   // false: clear pixels there
               doc->SelectObject(r[0], r[1], r[2], r[3], sop, all, lid);
            }
         }
         else if (how == "color_range")
         {
            // Samples are document points picked from the picture (or one layer), or colours given outright.
            const bool all = c.value("allLayers", true);
            const int lid = c.contains("layer") ? id("layer") : 0;
            std::vector<SelectMaths::Sample> samples;
            if (c.contains("samples"))
               for (const json& q : c["samples"])
               {
                  SelectMaths::Sample s;
                  s.x = q[0].get<float>(), s.y = q[1].get<float>();
                  if (!doc->Pick(s.x, s.y, s.rgb, 3, all ? 0 : lid))
                     return false;
                  samples.push_back(s);
               }
            if (c.contains("colors"))
               for (const json& q : c["colors"])
               {
                  SelectMaths::Sample s;
                  float rgba[4];
                  V2Color(q, rgba);
                  std::copy(rgba, rgba + 3, s.rgb);
                  samples.push_back(s);
               }
            SelectMaths::RangeParams rp;
            rp.fuzziness = std::clamp(c.value("fuzziness", 40.0f), 0.0f, 200.0f);
            return doc->SelectColorRange(samples, rp, c.value("invert", false), sop, all, lid);
         }
         else if (how == "grow" || how == "similar")
            return doc->GrowSelection(how == "similar", std::clamp(c.value("tolerance", 32), 0, 255), c.value("allLayers", true),
                                      c.contains("layer") ? id("layer") : 0);
         else if (how == "depth")
         {
            // Near (1) to far (0) on the depth map. The map can take a second: the selection then lands when it is
            // made, and the reply says "selection": "analysing".
            const bool all = c.value("allLayers", true);
            V2DepthJob j;
            j.on = true;
            if (c.contains("near"))
               j.lo = c["near"][0].get<float>(), j.hi = c["near"][1].get<float>();
            j.soft = std::clamp(c.value("soft", Scene2DNode::kAgentDepthSoft), 0.0f, 1.0f);
            j.invert = c.value("invert", false);
            j.op = sop;
            if (doc->LiveSelActive() || !doc->LiveSelBegin(all, c.contains("layer") ? id("layer") : 0))
               return false;
            V2Depth() = j;
            V2DepthTick(doc);
            return true;
         }
         else
         {
            const json& r = c["rect"];
            doc->SelectRect(r[0].get<float>(), r[1].get<float>(), r[2].get<float>(), r[3].get<float>(), sop, c.value("feather", 0.0f),
                            how == "ellipse");
         }
         return true;
      }
      if (op == "fill" || op == "stroke")
      {
         float rgba[4] = { 0, 0, 0, 1 };
         if (c.contains("color"))
            V2Color(c["color"], rgba);
         const int lid = id("layer");
         if (op == "fill")
            return doc->Bucket(lid, c["at"][0].get<float>(), c["at"][1].get<float>(), rgba, c.value("opacity", 1.0f),
                               c.value("tolerance", 32), c.value("contiguous", true), c.value("sampleAll", false));
         // The agent's brush with this stroke's overrides; pressure and tilt per point, as a pen sends them.
         BrushEngine::Brush b = V2Brush();
         V2BrushFrom(c, b);
         if (!c.contains("color"))
            std::copy(V2Brush().color, V2Brush().color + 3, b.color);
         if (c.contains("sourceOffset"))
            b.sourceOffset[0] = c["sourceOffset"][0].get<float>(), b.sourceOffset[1] = c["sourceOffset"][1].get<float>();
         const int target = c.contains("target") ? std::max(0, V2Pick(kV2Targets, c["target"].get<std::string>())) : 0;
         const json& pts = c["points"];
         auto pressure = [&](size_t k) { return c.contains("pressure") ? std::clamp(c["pressure"][k].get<float>(), 0.0f, 1.0f) : 1.0f; };
         auto tilt = [&](size_t k) {
            if (c.contains("tilt"))
               doc->SetPaintMeta(c["tilt"][2 * k].get<float>(), c["tilt"][2 * k + 1].get<float>(), 0.0f, (double)k / 120.0);
         };
         tilt(0);
         if (!doc->BeginPaint(lid, target, b, pts[0].get<float>(), pts[1].get<float>(), pressure(0)))
            return false;
         for (size_t k = 1; 2 * k + 1 < pts.size(); k++)
         {
            tilt(k);
            doc->PaintTo(pts[2 * k].get<float>(), pts[2 * k + 1].get<float>(), pressure(k));
         }
         doc->EndPaint();
         return true;
      }
      if (op == "brush")
      {
         V2BrushFrom(c, V2Brush());
         return true;
      }
      if (op == "gradient")
      {
         float a[4] = { 0, 0, 0, 1 }, b[4] = { 1, 1, 1, 1 };
         if (c.contains("colors"))
            V2Color(c["colors"][0], a), V2Color(c["colors"][1], b);
         if (c.contains("color"))
            V2Color(c["color"], a);
         if (c.contains("colorB"))
            V2Color(c["colorB"], b);
         const int kind = c.contains("kind") ? V2Pick(kV2Gradients, c["kind"].get<std::string>()) : 1;
         const int ext = c.contains("extend") ? V2Pick(kV2Extends, c["extend"].get<std::string>()) : 0;
         return doc->Gradient(id("layer"), c["from"][0].get<float>(), c["from"][1].get<float>(), c["to"][0].get<float>(),
                              c["to"][1].get<float>(), a, b, kind, std::clamp(c.value("opacity", 1.0f), 0.0f, 1.0f), ext,
                              c.value("dither", true), c.value("method", std::string()) == "smooth" ? 1 : 0,
                              std::clamp(c.value("smoothness", 1.0f), 0.0f, 1.0f));
      }
      if (op == "path")
      {
         std::vector<Scene2DNode::Shape> shapes;
         std::string why;
         if (!V2PathShapes(c, shapes, why))
            return false;
         V2PathStyle(c, shapes);
         const int nid = doc->AddPathLayer(shapes, c.contains("above") ? id("above") : 0, c.value("name", std::string()));
         last = nid;
         made.push_back(nid);
         return nid > 0;
      }
      if (op == "svg")
      {
         const float x = c.contains("at") ? c["at"][0].get<float>() : 0.0f, y = c.contains("at") ? c["at"][1].get<float>() : 0.0f;
         std::string why;
         const int nid = doc->ImportSvgEditable(c["svg"].get<std::string>(), c.contains("above") ? id("above") : 0, x, y,
                                                c.value("scale", 1.0f), &why);
         last = nid;
         made.push_back(nid);
         return nid > 0;
      }
      if (op == "mask")
      {
         const std::string a = c.value("action", std::string());
         const int lid = id("layer");
         if (a == "add")
            return doc->AddPixelMask(lid);
         if (a == "fromSelection")
            return doc->MaskFromSelection(lid);
         if (a == "invert")
            return doc->InvertPixelMask(lid);
         if (a == "apply")
            return doc->ApplyPixelMask(lid);
         doc->RemovePixelMask(lid);
         return true;
      }
      if (op == "effect")
      {
         Layer* l = doc->FindLayer(id("layer"));
         if (l == nullptr)
            return false;
         const std::string a = c.value("action", std::string("add"));
         const int ix = c.value("index", -1);
         if (a == "remove")
         {
            if (ix < 0 || ix >= (int)l->effects.size())
               return false;
            l->effects.erase(l->effects.begin() + ix);
            doc->Commit();
            return true;
         }
         Scene2DNode::Effect* e = nullptr;
         if (a == "add")
         {
            l->effects.push_back(NewNativeEffect(V2Index(V2AdjNames(), c["name"].get<std::string>())));
            e = &l->effects.back();
         }
         else if (ix >= 0 && ix < (int)l->effects.size())
            e = &l->effects[(size_t)ix];
         // The settings an effect shares with an adjustment layer; `set` without an index edits the layer's own.
         int* type = e != nullptr ? &e->adjType : &l->adjType;
         float* amt = e != nullptr ? &e->adjAmt : &l->adjAmt;
         float* levels = e != nullptr ? e->levels : l->levels;
         std::vector<float>* curve = e != nullptr ? &e->curve : &l->curve;
         std::vector<float>* adjP = e != nullptr ? &e->adjP : &l->adjP;
         float* colA = e != nullptr ? e->colorA : l->colorA;
         float* colB = e != nullptr ? e->colorB : l->colorB;
         if (e == nullptr && l->kind != Kind::Adjust)
            return false;
         if (a == "set" && c.contains("name"))
         {
            const int t = V2Index(V2AdjNames(), c["name"].get<std::string>());
            if (t >= 0 && t != *type)
            {
               *type = t;
               *amt = Scene2DNode::AdjDefault(t);
               *adjP = Scene2DNode::AdjParamDefault(t);
            }
         }
         if (c.contains("amount"))
         {
            *amt = c["amount"].get<float>();
            if (e == nullptr)
               l->adjTo = *amt;
         }
         if (c.contains("levels"))
            for (int k = 0; k < 4; k++)
               levels[k] = std::clamp(c["levels"][k].get<float>(), 0.0f, 1.0f);
         if (c.contains("points"))
         {
            // Sorted by x with the ends in, as the Curves graph keeps them.
            std::vector<std::pair<float, float>> p;
            for (size_t k = 0; k + 1 < c["points"].size(); k += 2)
               p.push_back({ std::clamp(c["points"][k].get<float>(), 0.0f, 1.0f), std::clamp(c["points"][k + 1].get<float>(), 0.0f, 1.0f) });
            std::sort(p.begin(), p.end());
            curve->clear();
            for (const auto& q : p)
               curve->insert(curve->end(), { q.first, q.second });
         }
         if (c.contains("params"))
         {
            const int n = Scene2DNode::AdjParamCount(*type);
            if ((int)adjP->size() < n)
               adjP->resize((size_t)n, 0.0f);
            for (size_t k = 0; k < c["params"].size() && (int)k < n; k++)
               (*adjP)[k] = c["params"][k].get<float>();
         }
         if (c.contains("colorA"))
            V2Color(c["colorA"], colA);
         if (c.contains("colorB"))
            V2Color(c["colorB"], colB);
         if (e != nullptr)
         {
            if (c.contains("opacity"))
               e->opacity = std::clamp(c["opacity"].get<float>(), 0.0f, 1.0f);
            if (c.contains("blend"))
               e->blend = std::max(0, V2Index(V2EffBlendNames(), c["blend"].get<std::string>()));
            if (c.contains("on"))
               e->on = c["on"].get<bool>();
         }
         doc->Commit();
         return true;
      }
      if (op == "style")
      {
         Layer* l = doc->FindLayer(id("layer"));
         const int f = V2Index(V2FxNames(), c["name"].get<std::string>());
         if (l == nullptr || f < 0)
            return false;
         Scene2DNode::Fx& fx = l->fx[f];
         fx.on = c.value("on", true);
         if (c.contains("color"))
         {
            const float keep = fx.c[3];
            V2Color(c["color"], fx.c);
            if (!(c["color"].is_array() && c["color"].size() == 4))
               fx.c[3] = keep;
         }
         if (c.contains("opacity"))
            fx.c[3] = std::clamp(c["opacity"].get<float>(), 0.0f, 1.0f);
         if (c.contains("angle"))
            fx.angle = c["angle"].get<float>();
         if (c.contains("distance"))
            fx.dist = std::max(0.0f, c["distance"].get<float>());
         if (c.contains("size"))
            fx.size = std::max(0.0f, c["size"].get<float>());
         if (c.contains("spread"))
            fx.spread = std::clamp(c["spread"].get<float>(), 0.0f, 1.0f);
         if (c.contains("position"))
            fx.pos = V2Pick(kV2StrokePos, c["position"].get<std::string>());
         doc->Commit();
         return true;
      }
      return false;
   }
}

bool View2DRpc(const json& params, json& out, std::string& error)
{
   const std::string op = params.value("op", std::string());
   Scene2DNode* doc = FindDoc();
   if (op == "layers" || op.empty())
   {
      json layers = json::array();
      if (doc != nullptr)
         for (const Layer& l : doc->Layers())
            layers.push_back(V2Layer(doc, l));
      out = { { "doc", doc != nullptr }, { "layers", layers } };
      if (doc != nullptr)
         out["size"] = { doc->Doc().w, doc->Doc().h };
      return true;
   }
   if (op == "fields")
   {
      out = { { "fields", V2FieldNames() }, { "blends", BlendModes::Names() }, { "presets", V2PresetNames() },
              { "tips", BrushEngine::TipNames() }, { "tools", V2NamesOf(kV2Tools) }, { "effects", V2AdjNames() },
              { "effectBlends", V2EffBlendNames() }, { "styles", V2FxNames() }, { "gradients", V2NamesOf(kV2Gradients) },
              { "brushKeys", kV2BrushKeys },
              { "limits", { { "calls", kV2CallsMax }, { "points", kV2PointsMax }, { "adds", kV2AddsMax }, { "text", kV2TextMax },
                            { "look", kV2LookMax } } } };
      return true;
   }
   if (op == "look")
   {
      V2DepthTick(doc);
      return V2Look(doc, params, out, error);
   }
   if (op == "undo" || op == "redo")
   {
      // Only the agent's own steps: a user's edit on top is theirs to undo.
      const std::string top = op == "undo" ? UndoLabelAt(0) : RedoLabelAt(0);
      if (top.rfind("Agent: ", 0) != 0)
      {
         out = { { "ok", false },
                 { "errors", json::array({ { { "code", "E_UNDO" },
                                             { "message", top.empty() ? "nothing to " + op
                                                                      : "the last step is not the agent's (" + top + "); the user undoes it" } } }) } };
         return true;
      }
      if (op == "undo")
         Undo();
      else
         Redo();
      Touch();
      out = { { "ok", true }, { op, top } };
      return true;
   }
   // Writes: one call or a batch, all through the gate.
   json calls = json::array();
   if (op == "apply")
   {
      if (!params.contains("calls") || !params["calls"].is_array() || params["calls"].empty())
      {
         error = "apply wants 'calls': [{op, ...}, ...]";
         return true;
      }
      calls = params["calls"];
   }
   else
      calls.push_back(params);
   V2Err err;
   std::vector<Kind> made;
   // Limits: one batch is one undo step a person can still read, and one frame's work.
   size_t points = 0;
   for (const json& c : calls)
      if (c.is_object() && c.contains("points") && c["points"].is_array())
         points += c["points"].size() / tok::view2d_points_period;
   if (calls.size() > kV2CallsMax || points > kV2PointsMax)
   {
      out = { { "ok", false },
              { "errors", json::array({ { { "code", "E_LIMIT" },
                                          { "message", calls.size() > kV2CallsMax ? "a batch takes up to " + std::to_string(kV2CallsMax) + " calls"
                                                                                  : "a batch takes up to " + std::to_string(kV2PointsMax) + " stroke points" } } }) } };
      return true;
   }
   for (size_t i = 0; i < calls.size(); i++)
      if (calls[i].is_object())
         V2Check(doc, i, calls[i], made, err);
      else
         err.Add(i, "E_SHAPE", "each call is an object {op, ...}");
   if (made.size() > kV2AddsMax)
      err.Add(calls.size() - 1, "E_LIMIT", "a batch makes up to " + std::to_string(kV2AddsMax) + " layers");
   if (!err.list.empty())
   {
      out = { { "ok", false }, { "errors", err.list } };
      return true;
   }
   if (doc == nullptr)
      doc = MakeDoc(0.0f, 0.0f, "");
   if (doc == nullptr)
   {
      error = "could not make a 2D document";
      return true;
   }
   const std::string label = "Agent: " + params.value("label", op == "apply" ? std::string("2D View edit") : op + " layer");
   PushUndoCheckpoint(label.c_str());
   const std::string before = doc->DocText();
   int last = 0;
   json ids = json::array();
   for (size_t i = 0; i < calls.size(); i++)
      if (!V2Apply(doc, calls[i], last, ids))
      {
         doc->SetDocText(before);
         doc->Commit();
         err.Add(i, "E_APPLY", "the call passed the checks but could not be applied; nothing changed");
         out = { { "ok", false }, { "errors", err.list } };
         return true;
      }
   doc->Commit();
   sSel.erase(std::remove_if(sSel.begin(), sSel.end(), [&](int id) { return doc->FindLayer(id) == nullptr; }), sSel.end());
   Touch();
   out = { { "ok", true }, { "ids", ids }, { "undo", label } };
   if (doc->AiSelectWaiting() || V2Depth().on)
      out["selection"] = "analysing";
   return true;
}

// 3D nodes land as 3D cards.
bool Is3DNode(INode* n)
{
   return dynamic_cast<IGeometrySource*>(n) != nullptr || dynamic_cast<Render3DNode*>(n) != nullptr ||
          dynamic_cast<Scene3DNode*>(n) != nullptr;
}

} // namespace app
