// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/ui/design/UiScope.h"
#include "app/panels/View2DInternal.h"
#include "app/ui/design/components/Surface.h"

namespace app::v2d
{
// The shown top-level layers, bottom to top.

std::vector<int> VisibleTop(Scene2DNode* doc)
{
   std::vector<int> ids;
   for (int c : doc->ChildrenOf(0))
      if (const Layer* l = doc->FindLayer(c))
         if (doc->Shown(*l))
            ids.push_back(c);
   return ids;
}

// A new pixel layer holding `set` drawn as one picture (optionally cut to the selection), above `above`

// (0: on top). 0 when nothing shows.

int MergedLayer(Scene2DNode* doc, const std::vector<int>& set, bool cutToSelection, int above)
{
   static int sStampFrame = 1 << 25;
   std::vector<uint8_t> rgba;
   const int W = doc->Doc().w, H = doc->Doc().h;
   if (set.empty() || !doc->RenderSet(set, ++sStampFrame, rgba) || rgba.size() < (size_t)W * H * 4)  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
      return 0;
   if (cutToSelection && doc->HasSelection())
   {
      const std::vector<uint8_t>& m = doc->SelectionPixels();
      if (m.size() == (size_t)W * H)   // the render is top-down, the selection bottom row first
         for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
            {
               uint8_t& a = rgba[((size_t)y * W + x) * 4 + 3];
               a = (uint8_t)(a * m[(size_t)(H - 1 - y) * W + x] / 255);
            }
   }
   bool any = false;
   for (size_t i = 3; i < rgba.size() && !any; i += 4)
      any = rgba[i] != 0;
   if (!any)
      return 0;
   const int nid = doc->AddFileLayer(0, above != 0 ? "Stamp" : "Merged", 0, 0, W, H, rgba, above);
   doc->Commit();
   return nid;
}

bool OsClipImage(std::vector<unsigned char>& png, std::vector<unsigned char>& rgba, int& w, int& h)
{
   png.clear(), rgba.clear(), w = h = 0;
   if (sFakeOsClip.on)
   {
      png = sFakeOsClip.png;
      return !png.empty();
   }
   return !OsClipboardOff() && Platform::ClipboardImage(png, rgba, w, h);
}

static bool OsClipSetImage(const std::vector<unsigned char>& png, const std::vector<unsigned char>& rgba, int w, int h)
{
   if (sFakeOsClip.on)
   {
      if (sFakeOsClip.refuse)
         return false;
      sFakeOsClip.png = png;
      sFakeOsClip.count++;
      return true;
   }
   return !OsClipboardOff() && Platform::SetClipboardImage(png, rgba, w, h);
}

uint64_t OsClipCount()
{
   if (sFakeOsClip.on)
      return sFakeOsClip.noCount ? 0 : sFakeOsClip.count;
   return OsClipboardOff() ? 0 : Platform::ClipboardChangeCount();
}

size_t OsClipHash(const std::vector<unsigned char>& png, const std::vector<unsigned char>& rgba)
{
   const std::vector<unsigned char>& b = png.empty() ? rgba : png;
   return b.empty() ? 0 : std::hash<std::string>()(std::string(b.begin(), b.end()));
}

// True when the picture on the system clipboard came after this view's last copy, so Paste takes it.
// With a change count (macOS, Windows): it changed since the copy, unless the picture is the very one the copy
// wrote (a clipboard manager putting it back). Without one (Linux): the picture differs from the one there after
// the copy. A picture that was already there when the layers were copied is older, never newer.
bool OsPictureIsNewer(const std::vector<unsigned char>& png, const std::vector<unsigned char>& rgba)
{
   const size_t hash = OsClipHash(png, rgba);
   const uint64_t count = OsClipCount();
   if (count != 0 && sOsClipCount != 0)
      return count != sOsClipCount && (sOsOwnHash == 0 || hash != sOsOwnHash);
   return hash != sOsClipHash;
}

// Every copy (layers, a pixel selection, Copy Merged) puts what it copied on the system clipboard as a PNG cropped
// to what shows, so other apps paste it, and notes what the clipboard holds afterwards so Paste knows the copy is
// newer than any picture that was there before. Call it before the copied layers are removed or cut.
// Self-tests never write the person's clipboard (only the stand-in).

void ClipToOs(Scene2DNode* doc, const std::vector<int>& set)
{
   sOsOwnHash = 0;
   if (!OsClipboardOff() || sFakeOsClip.on)
   {
      static int sClipFrame = 1 << 26;
      std::vector<uint8_t> rgba;
      const int W = doc->Doc().w, H = doc->Doc().h;
      int x0 = W, y0 = H, x1 = -1, y1 = -1;
      if (!set.empty() && doc->RenderSet(set, ++sClipFrame, rgba) && rgba.size() >= (size_t)W * H * 4)  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
         for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
               if (rgba[((size_t)y * W + x) * 4 + 3] != 0)
                  x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
      if (x1 >= x0)
      {
         const int w = x1 - x0 + 1, h = y1 - y0 + 1;
         std::vector<uint8_t> crop((size_t)w * h * 4);  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
         for (int y = 0; y < h; y++)
            std::memcpy(&crop[(size_t)y * w * 4], &rgba[((size_t)(y0 + y) * W + x0) * 4], (size_t)w * 4);
         std::vector<uint8_t> png;
         stbi_write_png_to_func([](void* ctx, void* data, int size) {
            auto* out = static_cast<std::vector<uint8_t>*>(ctx);
            out->insert(out->end(), (uint8_t*)data, (uint8_t*)data + size);
         }, &png, w, h, 4, crop.data(), w * 4);
         if (OsClipSetImage(png, crop, w, h))
            sOsOwnHash = OsClipHash(png, {});
      }
   }
   // Nothing written (an empty or hidden layer, an adjustment alone, no clipboard tool): the picture still there is
   // older than this copy, so its bytes are noted and Paste keeps to the layers.
   if (sOsOwnHash != 0)
      sOsClipHash = sOsOwnHash;
   else
   {
      std::vector<unsigned char> png, rgba;
      int w = 0, h = 0;
      sOsClipHash = OsClipImage(png, rgba, w, h) ? OsClipHash(png, rgba) : 0;
   }
   sOsClipCount = OsClipCount();
}

// A picture another app copied after this view's last copy pastes as a new pixel layer, centred (Photoshop). False
// when the clipboard holds no picture, or the layers copied here are newer (then they paste, as layers of their own
// kind: a vector stays vector, text stays live text).

bool PasteFromOs(Scene2DNode* doc)
{
   std::vector<unsigned char> png, rgba;
   int w = 0, h = 0;
   if (!OsClipImage(png, rgba, w, h))
      return false;
   if (!sClip.empty() && !OsPictureIsNewer(png, rgba))
      return false;
   if (!png.empty())
   {
      int ch = 0;
      unsigned char* img = stbi_load_from_memory(png.data(), (int)png.size(), &w, &h, &ch, 4);
      if (img == nullptr)
         return false;
      rgba.assign(img, img + (size_t)w * h * 4);
      stbi_image_free(img);
   }
   if (w <= 0 || h <= 0 || rgba.size() < (size_t)w * h * 4)  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
      return false;
   Layer* a = Active(doc);
   PushUndoCheckpoint("Paste");
   const int x = (doc->Doc().w - w) / tok::view2d_infinite_view2_dtest_scale, y = (doc->Doc().h - h) / tok::view2d_infinite_view2_dtest_scale;
   const int nid = doc->AddFileLayer(0, "Pasted", x, y, w, h, rgba, a != nullptr ? a->id : 0);
   doc->Commit();
   SelectOnly(nid);
   Touch();
   return true;
}

// Spawns an entry's node and its recipe helper on the canvas, beside the document's node (the helper wired into

// the second input); 0 on failure. Nothing the 2D View makes runs hidden.

uint64_t SpawnEffectNode(const NodeEffectEntry& ne, float x, float y)
{
   if (x == 0.0f && y == 0.0f)
      if (GraphNode* host = DocGraphNode())
         x = host->liveX - tok::view2d_x_span, y = host->liveY + tok::view2d_y_span;
   GraphNode* gn = SpawnNode(ne.type, ne.category, x, y);   // checkpoints the undo itself
   if (gn == nullptr)
      return 0;
   // Field Pixel starts as a UV generator with no image input pin; seed it with an image-input pass-through
   // kernel so DeclaredImageInput(0) exists immediately when attached as a 2D View effect.
   if (auto* fp = dynamic_cast<FieldPixelNode*>(gn->node.get()))
   {
      fp->code = "input pixel image img;\ncol = img.rgb;\nalpha = img.a;";
      fp->CookIfNeeded(-1);
   }
   if (auto* rd = dynamic_cast<ReactionDiffusionNode*>(gn->node.get()))
   {
      rd->sourceInfluence = 0.65f;
      rd->Reseed();
   }
   const uint64_t uid = gn->uid;
   if (ne.helper != nullptr)
      if (GraphNode* h = SpawnNode(ne.helper, ne.helperCat, x - 260.0f, y))   // can move gNodes: find the effect again
      {
         const int hi = h->index;
         if (GraphNode* again = FindNodeByUid(uid))
         {
            std::string err;
            ConnectNodes(hi, 0, again->index, 1, err);
         }
      }
   return uid;
}

// A param name as a label: "edgeSoftness" -> "Edge softness" (with short labels for verbose names).

std::string ParamLabel(const char* name)
{
   if (std::strcmp(name, "blendMode") == 0) return "Blend";
   if (std::strcmp(name, "delayFrames") == 0) return "Delay";
   std::string out;
   for (const char* c = name; *c; c++)
   {
      if (std::isupper((unsigned char)*c) && !out.empty())
      {
         out += ' ';
         out += (char)std::tolower((unsigned char)*c);
      }
      else
         out += *c == '_' ? ' ' : *c;
   }
   if (!out.empty())
      out[0] = (char)std::toupper((unsigned char)out[0]);
   return out;
}

const std::vector<std::string>& EffResNames() { static const std::vector<std::string> v = { "Full", "Half", "Quarter" }; return v; }

const std::vector<std::string>& EffTrailBlends() { static const std::vector<std::string> v = { "Max", "Add", "Screen" }; return v; }

const std::vector<std::string>& EffFlowViews() { static const std::vector<std::string> v = { "Vectors", "Colour" }; return v; }

const std::vector<std::string>& EffPixelDomains() { static const std::vector<std::string> v = { "Image", "Material" }; return v; }

const EffHint* FindEffHint(const std::string& type, const char* param)
{
   for (const EffHint& h : kEffHints)
      if (type == h.type && std::strcmp(param, h.param) == 0)
         return &h;
   return nullptr;
}

// Opacity and blend, in the settings window. `blend` null = opacity only (a mask effect has no blend).

void MixRow(float& opacity, int* blend)
{
   // Its own ID scope: a node param can be called "Blend" or "Opacity" too (Trails), in the same window.
   const ParamIdScope ids("##mixrow");
   SliderRow(T("Opacity"), &opacity, 0.0f, 1.0f, "%.2f");
   if (blend == nullptr)
      return;
   std::vector<std::string> blends;
   for (const char* b : Scene2DNode::kEffBlendNames)
      blends.push_back(T(b));
   ComboRow(T("Blend"), blend, blends);
}

// A muted group title inside a settings window ("Mix", "More"): no fold, the window shows everything.

void WinSection(const char* text)
{
   Ui::Spacer(Ui::Space::S1);
   ImGui::TextDisabled("%s", text);
}

// Where a card's settings window first appears: left of the panel, level with the card's header.

// The whole side panel's edge, tab column included: a card sits in ##v2dprops, right of the tabs, and a window
// opened from its own edge covered the tab column (layout gate, 2026-12-12).
ImVec2 WinAt(float headerY) { return ImVec2((sSideX >= 0.0f ? sSideX : ImGui::GetWindowPos().x) - tok::space_2, headerY); }

// The card title: click opens the settings window, drag (where the caller adds a source) reorders.

// Returns the header rect's left top. `chips` = how many header icons follow on the right.

ImVec2 CardTitle(const std::string& id, const std::string& title, bool on, int chips, const std::string& winKey, const char* tip)
{
   const float fh = ImGui::GetFrameHeight();
   const float chipsW = chips * fh + std::max(0, chips - 1) * tok::space_1;
   const float nameW = std::max(1.0f, Ui::AvailW() - chipsW - tok::space_2);
   const ImVec2 np = ImGui::GetCursorScreenPos();
   // The whole card, for the drag-to-reorder bar: on box on the left, header icons on the right, card padding round.
   const float pad = SectionCard::Pad();
   sCardSpan[0] = ImVec2(np.x - CheckBox::Size() - tok::space_2 - pad, np.y - pad);
   sCardSpan[1] = ImVec2(np.x + Ui::AvailW() + pad, np.y + fh + pad);
   if (UiInteract::Hit(id.c_str(), ImVec2(nameW, fh)) && !winKey.empty())
      SettingsWindow::Toggle(winKey);
   const bool hov = ImGui::IsItemHovered();
   if (hov && tip != nullptr)
      HelpTip("%s", tip);
   const ImU32 col = ImGui::GetColorU32(on ? ImGuiCol_Text : ImGuiCol_TextDisabled, hov || !on ? 1.0f : tok::view2d_card_title_color_alpha_mul);
   const std::string shown = app::TruncateWithEllipsis(title, std::max(16.0f, nameW - tok::space_0_5));
   Surface::Text(ImGui::GetWindowDrawList(), ImVec2(np.x, np.y + (fh - ImGui::GetFontSize()) * 0.5f), col, shown.c_str());
   return np;
}

// A native effect whose settings are still its fresh ones: Reset has nothing to do.

bool EffectAtDefault(const Scene2DNode::Effect& e)
{
   const Scene2DNode::Effect d = NewNativeEffect(e.adjType);
   bool same = e.opacity == d.opacity && e.blend == d.blend && e.adjAmt == d.adjAmt && e.adjMap == d.adjMap &&
               std::equal(e.colorA, e.colorA + 4, d.colorA) && std::equal(e.colorB, e.colorB + 4, d.colorB) &&
               std::equal(e.levels, e.levels + 4, d.levels) && e.curve == d.curve && e.adjP == d.adjP &&
               e.stops == d.stops && e.adjFile == d.adjFile;
   for (int c = 0; c < 3 && same; c++)
      same = std::equal(e.levelsCh[c], e.levelsCh[c] + 4, d.levelsCh[c]) && e.curveCh[c] == d.curveCh[c];
   return same;
}

void EffectMenu(Layer& l, int i, const std::string& winKey)
{
   const std::string pop = "##v2deffmenu" + std::to_string(l.id) + "_" + std::to_string(i);
   if (RowDupPressed() && l.effects[(size_t)i].uid == 0)
      sEffOp = { l.id, i, 5, sDocUid };
   if (MenuParts::ContextClicked() || MenuParts::TestOpen("##v2deffmenu"))
      ImGui::OpenPopup(pop.c_str());
   if (!MenuParts::BeginPopup(pop.c_str()))
      return;
   MenuParts::ProbeName("##v2deffmenu");
   const Scene2DNode::Effect& e = l.effects[(size_t)i];
   const int n = (int)l.effects.size();
   if (MenuParts::Item(T("All Settings"), nullptr, SettingsWindow::IsOpen(winKey)))
      SettingsWindow::Toggle(winKey);
   // One menu for every effect card: node rows grey on an adjustment, adjustment rows grey on a node.
   if (MenuParts::Item(T(CanvasLink::Label(e.shown ? CanvasLink::Verb::Hide : CanvasLink::Verb::Show)), nullptr, e.shown, e.uid != 0))
   {
      PushUndoCheckpoint("Show effect node");
      l.effects[(size_t)i].shown = !e.shown;
      Touch();
   }
   MenuParts::Separator();
   if (MenuParts::Item(T("Move Up"), nullptr, false, i > 0))
      sEffOp = { l.id, i, 1, sDocUid };
   if (MenuParts::Item(T("Move Down"), nullptr, false, i + 1 < n))
      sEffOp = { l.id, i, 2, sDocUid };
   if (MenuParts::Item(T("Duplicate"), Keymap::Text(Keymap::Act::V2DuplicateLayerD), false, e.uid == 0))
      sEffOp = { l.id, i, 5, sDocUid };
   if (MenuParts::Item(T("Reset"), nullptr, false, e.uid == 0 && !EffectAtDefault(e)))
      sEffOp = { l.id, i, 6, sDocUid };
   MenuParts::Separator();
   if (MenuParts::Item(T("Remove Effect"), nullptr))
      sEffOp = { l.id, i, 3, sDocUid };
   MenuParts::EndPopup();
}

void EffectRows(Scene2DNode* doc, Layer& l, int i)
{
   using S = Scene2DNode;
   S::Effect& e = l.effects[(size_t)i];
   const std::string name = e.uid != 0 ? e.entry : std::string(T(S::AdjName(e.adjType)));
   const std::string base = "##v2deff" + std::to_string(l.id) + "_" + std::to_string(i);
   // One header row: on box, name, gear (the 3D View grammar). The card shows
   // the effect's one or two everyday rows; the gear (or a click on the name) opens all of them in a window.
   const std::string cardKey = std::to_string(l.id) + "/" + (e.uid != 0 ? std::to_string(e.uid) : "a" + std::to_string(e.adjType));
   const std::string winKey = "v2deff/" + std::to_string(sDocUid) + "/" + cardKey;
   SectionCard::Begin();
   const float rowY = ImGui::GetCursorPosY();
   {
      Ui::CentreInRow centred(ImGui::GetFrameHeight(), CheckBox::Size());
      bool on = e.on;
      if (CheckBox::Box((base + "on").c_str(), &on))
      {
         PushUndoCheckpoint("Effect on");
         e.on = on;
         Touch();
      }
      if (ImGui::IsItemHovered())
         HelpTip("%s", T("On"));
      FormParts::Inline(0.0f, tok::space_2);
   }
   // The 3D View's card grammar: on box, name, gear. Show on canvas and Remove are on the right-click menu.
   const ImVec2 np = CardTitle(base + "name", name, e.on, 1, winKey, T("Click for all settings, drag to reorder, right-click for more"));
   // Drag the card to move the effect: the other cards slide aside live (the shared reorder motion).
   {
      const int pay[2] = { l.id, i };
      ReorderDrag::Item(i, name.c_str(), pay, sizeof(pay), sCardSpan);
   }
   EffectMenu(l, i, winKey);
   FormParts::Inline(0.0f, tok::space_2);
   if (HeaderIcon((base + "set").c_str(), IconsInfinite::Sliders, SettingsWindow::IsOpen(winKey), T("All settings"), rowY))
      SettingsWindow::Toggle(winKey);
   // The effect's controls, all in its settings window: every row, the rarely used ones under More, then Mix.
   // The card itself is the header alone.
   auto rows = [&]() {
      if (e.uid == 0)
      {
         float lo = 0, hi = 1;
         S::AdjRange(e.adjType, lo, hi);
         if (e.adjType != S::kAdjGradientMap)
         {
            SliderRow(T(AdjAmountLabel(e.adjType)), &e.adjAmt, lo, hi, AdjFmt(e.adjType));
            AdjExtras(e, 100000 + l.id * 64 + i, doc);
         }
         if (e.adjType == S::kAdjGradientMap || e.adjMap)
         {
            if (GradientRows((std::string("##v2deffgrad") + std::to_string(i)).c_str(), e.stops, e.colorA, e.colorB))
            {
               std::copy(e.stops.front().c, e.stops.front().c + 4, e.colorA);
               std::copy(e.stops.back().c, e.stops.back().c + 4, e.colorB);
               Touch();
            }
         }
      }
      else
      {
         GraphNode* gn = FindNodeByUid(e.uid);
         if (gn == nullptr)
            FieldLabel(T("Node gone"));
         else
         {
            if (auto* fn = dynamic_cast<FilterNode*>(gn->node.get()))
            {
               const FilterDef& def = fn->Def();
               // Linear light is a rendering choice, not a look: it waits under More.
               auto rare = [](const FilterParamDef& pd) { return pd.label == "linear light"; };
               auto row = [&](size_t pi) {
                  const ParamIdScope ids((int)pi);
                  const FilterParamDef& pd = def.params[pi];
                  const std::string plabel = ParamLabel(pd.label.c_str());
                  float* pv = fn->ParamPtr(pi);
                  if (pd.type == FilterParamDef::Type::Float)
                  {
                     // Angles read in degrees everywhere in the panel; a filter that stores radians converts here.
                     if (pd.format.find("rad") != std::string::npos)
                     {
                        float deg = *pv * 57.29578f;
                        if (SliderRow(T(plabel.c_str()), &deg, pd.minVal * 57.29578f, pd.maxVal * 57.29578f, "%.0f\xC2\xB0"))   // ui-audit-ok: unit (radians to degrees)
                           *pv = deg / 57.29578f;
                        return;
                     }
                     const char* fmt = !pd.format.empty() ? pd.format.c_str() : (pd.integer ? "%.0f" : "%.2f");
                     if (SliderRow(T(plabel.c_str()), pv, pd.minVal, pd.maxVal, fmt) && pd.integer)
                        *pv = std::round(*pv);
                  }
                  else if (pd.type == FilterParamDef::Type::Int)
                  {
                     if (SliderRow(T(plabel.c_str()), pv, pd.minVal, pd.maxVal, "%.0f"))
                        *pv = std::round(*pv);
                  }
                  else if (pd.type == FilterParamDef::Type::Bool)
                  {
                     bool bv = *pv > 0.5f;
                     if (BoolRow(T(plabel.c_str()), &bv))
                        *pv = bv ? 1.0f : 0.0f;
                  }
                  else if (pd.type == FilterParamDef::Type::Enum && !pd.options.empty())
                  {
                     int ev = (int)std::lround(*pv);
                     std::vector<std::string> opts;
                     for (const std::string& o : pd.options)
                        opts.push_back(T(o.c_str()));
                     if (ComboRow(T(plabel.c_str()), &ev, opts))
                        *pv = (float)ev;
                  }
                  else if (pd.type == FilterParamDef::Type::Color)
                  {
                     float c[4] = { pv[0], pv[1], pv[2], 1.0f };
                     if (ColorRow(T(plabel.c_str()), c))
                        std::copy(c, c + 3, pv);
                  }
               };
               bool anyRare = false;
               for (size_t pi = 0; pi < def.params.size(); pi++)
                  if (rare(def.params[pi]))
                     anyRare = true;
                  else
                     row(pi);
               if (anyRare)
               {
                  WinSection(T("More"));
                  for (size_t pi = 0; pi < def.params.size(); pi++)
                     if (rare(def.params[pi]))
                        row(pi);
               }
            }
            else
            {
               EffParamRows r(*gn, 0);
               gn->node->VisitParams(r);
               if (auto* fp = dynamic_cast<FieldPixelNode*>(gn->node.get()))
               {
                  WinSection(T("Formula"));
                  const auto& presets = FieldPixelNode::Presets();
                  std::vector<std::string> pNames;
                  pNames.reserve(presets.size());
                  int pIdx = -1;
                  for (size_t pi = 0; pi < presets.size(); pi++)
                  {
                     pNames.push_back(T(presets[pi].name));
                     if (fp->code == presets[pi].code)
                        pIdx = (int)pi;
                  }
                  if (ComboRow(T("Preset"), &pIdx, pNames) && pIdx >= 0 && pIdx < (int)presets.size())
                  {
                     PushUndoCheckpoint("Field pixel preset");
                     fp->code = presets[pIdx].code;
                     fp->Apply();
                     Touch();
                  }
                  static std::map<uint64_t, std::pair<std::string, std::string>> sCodeDrafts;
                  auto& entry = sCodeDrafts[gn->uid];
                  if (entry.second != fp->code)
                  {
                     entry.first = fp->code;
                     entry.second = fp->code;
                  }
                  FieldWell::InputTextMultiline((std::string("##v2dfpcode") + std::to_string(gn->uid)).c_str(),
                                                  &entry.first, ImVec2(-1.0f, tok::field_patcher_edit_code_box_min));
                  if (ActionButton::Draw((std::string(T("Apply Formula")) + base + "fpapply").c_str(), ImVec2(-1.0f, 0.0f),
                                         ActionButton::Kind::Selected))
                  {
                     PushUndoCheckpoint("Apply field formula");
                     fp->code = entry.first;
                     entry.second = fp->code;
                     fp->Apply();
                     Touch();
                  }
                  const std::string err = fp->LastError();
                  if (!err.empty())
                     ImGui::TextWrapped("%s", err.c_str());
                  else if (!fp->Notice().empty())
                     ImGui::TextDisabled("%s", fp->Notice().c_str());
               }
               if (auto* fl = dynamic_cast<FluidNode*>(gn->node.get()))
               {
                  if (ActionButton::Draw((std::string(T("Reset Fluid")) + base + "flrst").c_str(), ImVec2(-1.0f, 0.0f), ActionButton::Kind::Plain))
                  {
                     fl->Reset();
                     Touch();
                  }
                  ImGui::TextDisabled("%s", T("Swirls this layer as fluid dye over time"));
               }
               if (auto* rd = dynamic_cast<ReactionDiffusionNode*>(gn->node.get()))
               {
                  if (ActionButton::Draw((std::string(T("Reseed Pattern")) + base + "rdrst").c_str(), ImVec2(-1.0f, 0.0f), ActionButton::Kind::Plain))
                  {
                     rd->Reseed();
                     Touch();
                  }
                  ImGui::TextDisabled("%s", T("Grows Gray-Scott patterns shaped by layer luma"));
               }
               if (auto* tr = dynamic_cast<TrailsNode*>(gn->node.get()))
               {
                  if (ActionButton::Draw((std::string(T("Clear Trails")) + base + "trclr").c_str(), ImVec2(-1.0f, 0.0f), ActionButton::Kind::Plain))
                  {
                     tr->Clear();
                     Touch();
                  }
                  ImGui::TextDisabled("%s", T("Accumulates motion or Zoom/Rotate/Drift echoes"));
               }
               if (dynamic_cast<FeedbackNode*>(gn->node.get()) != nullptr)
                  ImGui::TextDisabled("%s", T("1-frame delay buffer (for Node Graph feedback loops)"));
               if (dynamic_cast<TimeMachineNode*>(gn->node.get()) != nullptr)
                  ImGui::TextDisabled("%s", T("Slit-scan delay across frames (needs moving layer/video)"));
               if (dynamic_cast<OpticalFlowNode*>(gn->node.get()) != nullptr)
                  ImGui::TextDisabled("%s", T("Outputs 2D motion vectors between frames (needs video)"));
               if (auto* pc = dynamic_cast<PredictiveColoringNode*>(gn->node.get()))
               {
                  const bool learning = pc->IsLearning();
                  const char* learnLabel = learning ? T("Stop learning") : pc->TotalSamples() > 0 ? T("Learn again") : T("Learn");
                  if (ActionButton::Draw((std::string(learnLabel) + base + "learn").c_str(), ImVec2(-1.0f, 0.0f), ActionButton::Kind::Plain))
                  {
                     PushUndoCheckpoint("Learn");
                     pc->SetLearning(!learning);
                     Touch();
                  }
               }
               if (r.hasMore)
               {
                  WinSection(T("More"));
                  EffParamRows more(*gn, 1);
                  gn->node->VisitParams(more);
               }
            }
            if (auto* rbg = dynamic_cast<RemoveBgNode*>(gn->node.get()))
            {
               if (ActionButton::Draw((std::string(T("Remove Background")) + base + "rbg").c_str(), ImVec2(-1.0f, 0.0f),
                                      ActionButton::Kind::Plain))
               {
                  PushUndoCheckpoint("Remove Background");
                  rbg->RequestMask();
                  Touch();
               }
               ImGui::TextDisabled("%s", rbg->Status().c_str());
            }
         }
      }
      WinSection(T("Mix"));
      MixRow(e.opacity, e.toMask ? nullptr : &e.blend);
   };
   SettingsWindow::Draw(winKey, name.c_str(), WinAt(np.y), [&]() {
      MoreRows mr;
      rows();
   });
}

bool FilterMatch(const char* haystack, const char* needle)
{
   if (needle == nullptr || needle[0] == 0)
      return true;
   std::string h(haystack), q(needle);
   for (char& ch : h) ch = (char)std::tolower((unsigned char)ch);
   for (char& ch : q) ch = (char)std::tolower((unsigned char)ch);
   return h.find(q) != std::string::npos;
}

void AddEffectMenu(Layer& l, float btnW)
{
   using S = Scene2DNode;
   static char sEffSearch[64] = "";
   static ImVec2 sEffPopPos(0, 0);
   // Layer styles sit in the same menu (group "Style"); one already on adds a second of its kind.
   const bool styles = l.kind != Kind::Group;
   auto addStyle = [&](int t) {
      PushUndoCheckpoint("Add layer style");
      if (!l.fx[t].on)
         l.fx[t].on = true;
      else
      {
         Scene2DNode::Fx g = l.fx[t];
         l.fxMore.emplace_back(t, g);
      }
      Touch();
   };
   if (ActionButton::Draw((std::string(T("Add")) + "##v2deffadd").c_str(), ImVec2(btnW, 0.0f), ActionButton::Kind::Plain))
   {
      sEffSearch[0] = 0;
      sEffPopPos = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + tok::space_1);
      ImGui::OpenPopup("##v2deffpop");
   }
   ImGui::SetNextWindowPos(sEffPopPos, ImGuiCond_Appearing);
   if (!MenuParts::BeginPopup("##v2deffpop"))
      return;
   ImGui::SetNextItemWidth(sFieldW);
   if (ImGui::IsWindowAppearing())
      UiInteract::FocusHere();
   FieldWell::InputText("##v2deffq", sEffSearch, sizeof sEffSearch);
   MenuParts::Separator();
   if (sEffSearch[0] != 0)
   {
      bool any = false;
      for (int t = 0; t < S::kAdjCount; t++)
         if (FilterMatch(T(S::AdjName(t)), sEffSearch) || FilterMatch(S::AdjGroup(t), sEffSearch))
         {
            any = true;
            if (MenuParts::Item(T(S::AdjName(t)), T(S::AdjGroup(t)), false, true))
               sEffAdd = { l.id, t, -1, sDocUid };
         }
      for (int k = 0; k < (int)(sizeof(kNodeEffects) / sizeof(kNodeEffects[0])); k++)
         if (FilterMatch(T(kNodeEffects[k].label), sEffSearch) || FilterMatch(kNodeEffects[k].group, sEffSearch))
         {
            any = true;
            if (MenuParts::Item(T(kNodeEffects[k].label), T(kNodeEffects[k].group), false, true))
               sEffAdd = { l.id, -1, k, sDocUid };
         }
      for (int t = 0; styles && t < S::kFxCount; t++)
         if (FilterMatch(T(S::FxName(t)), sEffSearch) || FilterMatch("Style", sEffSearch))
         {
            any = true;
            if (MenuParts::Item((std::string(T(S::FxName(t))) + "##v2dfxq" + std::to_string(t)).c_str(), T("Style"), false, true))
               addStyle(t);
         }
      if (!any)
         ImGui::TextDisabled("%s", T("No matches"));
   }
   else
   {
      for (const char* g : kEffGroups)
      {
         if (!MenuParts::SubMenu(T(g), true))
            continue;
         for (int t = 0; t < S::kAdjCount; t++)
            if (std::strcmp(S::AdjGroup(t), g) == 0 && MenuParts::Item(T(S::AdjName(t)), nullptr, false, true))
               sEffAdd = { l.id, t, -1, sDocUid };
         for (int k = 0; k < (int)(sizeof(kNodeEffects) / sizeof(kNodeEffects[0])); k++)
            if (std::strcmp(kNodeEffects[k].group, g) == 0 && MenuParts::Item(T(kNodeEffects[k].label), nullptr, false, true))
               sEffAdd = { l.id, -1, k, sDocUid };
         MenuParts::EndMenu();
      }
      if (styles && MenuParts::SubMenu(T("Style"), true))
      {
         for (int t = 0; t < S::kFxCount; t++)
            if (MenuParts::Item((std::string(T(S::FxName(t))) + "##v2dfxm" + std::to_string(t)).c_str(), nullptr, false, true))
               addStyle(t);
         MenuParts::EndMenu();
      }
   }
   MenuParts::EndPopup();
}

std::string EffPresetDir() { return AppPaths::AppSupportDir() + "/2dfx"; }

std::string StylePresetDir() { return AppPaths::AppSupportDir() + "/2dstyle"; }

// "--node <effect index>" then its param lines, after the stack text.

std::string EffectParamsText(const Layer& l)
{
   std::string out;
   for (size_t i = 0; i < l.effects.size(); i++)
      if (l.effects[i].uid != 0)
         if (GraphNode* gn = FindNodeByUid(l.effects[i].uid))
            if (gn->node)
            {
               ParamLines pl;
               gn->node->VisitParams(pl);
               out += "--node " + std::to_string(i) + "\n" + pl.o.str();
            }
   return out;
}

std::map<int, ParamSet> ParseEffectParams(const std::string& text)
{
   std::map<int, ParamSet> out;
   std::istringstream s(text);
   std::string line;
   int at = -1;
   while (std::getline(s, line))
   {
      if (line.rfind("--node ", 0) == 0)
      {
         at = std::atoi(line.c_str() + 7);
         continue;
      }
      const size_t sp = line.find(' ');
      if (at >= 0 && sp != std::string::npos)
         out[at].v[line.substr(0, sp)] = line.substr(sp + 1);
   }
   return out;
}

bool HasCopiedEffects() { return !sEffClipText.empty(); }

void CopyLayerEffects(const Layer& l)
{
   sEffClipText = Scene2DNode::EffectsText(l);
   sEffClipParams = EffectParamsText(l);
}

void PasteLayerEffects(Scene2DNode* doc, int id)
{
   Layer* cur = doc != nullptr ? doc->FindLayer(id) : nullptr;
   if (cur == nullptr || sEffClipText.empty())
      return;
   Layer got = *cur;
   if (!Scene2DNode::ParseEffects(sEffClipText, got))
      return;
   std::map<int, ParamSet> sets = ParseEffectParams(sEffClipParams);
   std::vector<Scene2DNode::Effect> keep;
   for (int gi = 0; gi < (int)got.effects.size(); gi++)
   {
      Scene2DNode::Effect& ef = got.effects[(size_t)gi];
      if (ef.uid == 0)
      {
         keep.push_back(ef);
         continue;
      }
      for (const NodeEffectEntry& ne : kNodeEffects)
         if (ef.entry == ne.label)
            if (const uint64_t uid = SpawnEffectNode(ne, 0.0f, 0.0f))
            {
               const auto ps = sets.find(gi);
               if (ps != sets.end())
                  if (GraphNode* gn = FindNodeByUid(uid))
                     if (gn->node)
                        gn->node->VisitParams(ps->second);
               ef.uid = uid;
               ef.shown = false;
               keep.push_back(ef);
            }
   }
   if (Layer* target = doc->FindLayer(id))
   {
      PushUndoCheckpoint("Paste effects");
      for (Scene2DNode::Effect& ef : keep)
         target->effects.push_back(ef);
      Touch();
   }
}

void EffectPresets(Layer& l, float btnW)
{
   static char name[64] = "";
   static std::vector<std::string> sFiles;
   auto rescan = [&]()
   {
      sFiles.clear();
      std::error_code ec;
      for (const auto& de : std::filesystem::directory_iterator(EffPresetDir(), ec))
         if (de.path().extension() == ".inf2dfx")
            sFiles.push_back(de.path().stem().string());
      // Style presets saved before stacks held styles: listed too, they apply as a stack with styles only.
      for (const auto& de : std::filesystem::directory_iterator(StylePresetDir(), ec))
         if (de.path().extension() == ".inf2dstyle")
            sFiles.push_back(de.path().stem().string() + "\x1f");
      std::sort(sFiles.begin(), sFiles.end());
   };
   // Presets are their own window (the settings-window recipe: a title, a close button, it opens beside the
   // panel at the button and stays while you try presets on the canvas), not a popup hanging off the button.
   const std::string winKey = "v2dpre/" + std::to_string(sDocUid);
   const bool winOpen = SettingsWindow::IsOpen(winKey);
   if (ActionButton::Draw((std::string(T("Presets")) + "##v2deffprebtn").c_str(), ImVec2(btnW, 0.0f),
                          winOpen ? ActionButton::Kind::Selected : ActionButton::Kind::Plain))
   {
      if (!winOpen)
         rescan();
      SettingsWindow::Toggle(winKey);
   }
   const float btnY = ImGui::GetItemRectMin().y;
   SettingsWindow::Draw(winKey, T("Look presets"), WinAt(btnY), [&]() {
   MoreRows mr;
   if (ImGui::IsWindowAppearing())
      rescan();
   WinSection(T("Save this look"));
   ImGui::SetNextItemWidth(sLabelW + sFieldW);
   FieldWell::InputText("##v2deffname", name, sizeof name);
   // One kind of preset: the stack, which is the layer's whole look (its effects and its styles).
   const bool any = !l.effects.empty() || l.AnyFx();
   Ui::BeginDisabled(name[0] == 0 || !any);
   const bool saveStack = ActionButton::Draw((std::string(T("Save")) + "##v2deffsave").c_str(), ImVec2(sLabelW + sFieldW, 0.0f), ActionButton::Kind::Plain);
   Ui::EndDisabled();
   if (saveStack && name[0] != 0 && any)
   {
      std::error_code ec;
      std::filesystem::create_directories(EffPresetDir(), ec);
      std::ofstream f(AppPaths::FsPath(EffPresetDir() + "/" + name + ".inf2dfx"));
      f << Scene2DNode::EffectsText(l) << L("\n--params\n") << EffectParamsText(l);
      if (l.AnyFx())
         f << L("\n--styles\n") << Scene2DNode::StyleText(l);
      rescan();
   }
   WinSection(T("Saved"));
   if (sFiles.empty())
      ImGui::TextDisabled("%s", T("None yet"));
   else
   {
      for (size_t fi = 0; fi < sFiles.size(); fi++)
      {
         const bool styleOnly = !sFiles[fi].empty() && sFiles[fi].back() == '\x1f';
         const std::string shown = styleOnly ? sFiles[fi].substr(0, sFiles[fi].size() - 1) : sFiles[fi];
         if (MenuParts::Item((shown + "##pre" + std::to_string(fi)).c_str()))
         {
            std::ifstream f(AppPaths::FsPath(styleOnly ? StylePresetDir() + "/" + shown + ".inf2dstyle"
                                                       : EffPresetDir() + "/" + shown + ".inf2dfx"));
            std::stringstream ss;
            ss << f.rdbuf();
            std::string text = ss.str(), params, styles;
            if (styleOnly)
            {
               styles = text;
               text.clear();
            }
            if (const size_t sc = text.find("\n--styles\n"); sc != std::string::npos)
            {
               styles = text.substr(sc + 10);
               text.resize(sc);
            }
            if (!styles.empty())
            {
               Layer got = l;
               if (Scene2DNode::ParseStyle(styles, got))
               {
                  PushUndoCheckpoint("Apply layer style");
                  std::copy(got.fx, got.fx + Scene2DNode::kFxCount, l.fx);
                  l.fxMore = got.fxMore;
                  Touch();
               }
            }
            const size_t cut = text.find("\n--params\n");
            if (cut != std::string::npos)
            {
               params = text.substr(cut + 10);
               text.resize(cut);
            }
            Layer got = l;
            if (!text.empty() && Scene2DNode::ParseEffects(text, got))
            {
               std::map<int, ParamSet> sets = ParseEffectParams(params);
               std::vector<Scene2DNode::Effect> keep;
               for (int gi = 0; gi < (int)got.effects.size(); gi++)
               {
                  Scene2DNode::Effect& e = got.effects[(size_t)gi];
                  if (e.uid == 0)
                  {
                     keep.push_back(e);
                     continue;
                  }
                  for (const NodeEffectEntry& ne : kNodeEffects)
                     if (e.entry == ne.label)
                        if (const uint64_t uid = SpawnEffectNode(ne, 0.0f, 0.0f))
                        {
                           const auto ps = sets.find(gi);
                           if (ps != sets.end())
                              if (GraphNode* gn = FindNodeByUid(uid))
                                 if (gn->node)
                                    gn->node->VisitParams(ps->second);
                           e.uid = uid;
                           e.shown = false;
                           keep.push_back(e);
                        }
               }
               PushUndoCheckpoint("Load effect stack");
               for (Scene2DNode::Effect& e : keep)
                  l.effects.push_back(e);
               Touch();
            }
         }
      }
   }
   });
}

// Attaches a node effect from `kNodeEffects` to `layerId` and triggers it immediately if applicable.

void AddNodeEffect(Scene2DNode* doc, int layerId, int nodeIdx)
{
   if (nodeIdx < 0 || nodeIdx >= (int)(sizeof(kNodeEffects) / sizeof(kNodeEffects[0])))
      return;
   const NodeEffectEntry& ne = kNodeEffects[nodeIdx];
   sLastFilter = nodeIdx;
   GraphNode* host = nullptr;
   for (GraphNode& gn : gNodes)
      if (gn.node.get() == doc)
         host = &gn;
   const float x = host != nullptr ? host->liveX - tok::view2d_x_span : 0.0f, y = host != nullptr ? host->liveY + tok::view2d_y_span : 0.0f;
   if (const uint64_t uid = SpawnEffectNode(ne, x, y))
   {
      Scene2DNode::Effect e;
      e.uid = uid;
      e.entry = ne.label;
      e.shown = false;
      e.animated = ne.animated;
      e.toMask = ne.toMask;
      if (GraphNode* spawnedGn = FindNodeByUid(uid))
         if (auto* rbg = dynamic_cast<RemoveBgNode*>(spawnedGn->node.get()))
            rbg->RequestMask();
      if (Layer* again = doc->FindLayer(layerId))
         again->effects.push_back(e);
      Touch();
   }
}

// Adds, moves and removes effects after the rows are drawn (adding spawns nodes, which can move gNodes).

Scene2DNode::Effect NewNativeEffect(int type)
{
   using S = Scene2DNode;
   S::Effect e;
   e.adjType = type;
   e.adjAmt = S::AdjDefault(e.adjType);
   e.adjP = S::AdjParamDefault(e.adjType);
   if (e.adjType == S::kAdjPhotoFilter)
   {
      const float warm[4] = { 0.93f, 0.54f, 0.13f, 1.0f };   // Photoshop's Warming Filter (85)
      std::copy(warm, warm + 4, e.colorA);
   }
   return e;
}

void ApplyEffectEdits(Scene2DNode* doc)
{
   using S = Scene2DNode;
   if (sEffAdd.layer != 0 && sEffAdd.doc == sDocUid)
      if (Layer* l = doc->FindLayer(sEffAdd.layer))
      {
         if (sEffAdd.native >= 0)
         {
            PushUndoCheckpoint("Add effect");
            l->effects.push_back(NewNativeEffect(sEffAdd.native));
            Touch();
         }
         else if (sEffAdd.node >= 0)
         {
            AddNodeEffect(doc, sEffAdd.layer, sEffAdd.node);
         }
      }
   sEffAdd = {};
   if (sEffOp.layer != 0 && sEffOp.doc == sDocUid)
      if (Layer* l = doc->FindLayer(sEffOp.layer))
      {
         const int i = sEffOp.index, n = (int)l->effects.size();
         if (i >= 0 && i < n)
         {
            PushUndoCheckpoint("Edit effects");
            if (sEffOp.op == 1 && i > 0)
               std::swap(l->effects[(size_t)i], l->effects[(size_t)i - 1]);
            else if (sEffOp.op == 2 && i + 1 < n)
               std::swap(l->effects[(size_t)i], l->effects[(size_t)i + 1]);
            else if (sEffOp.op == 4 && sEffOp.to >= 0 && sEffOp.to < n && sEffOp.to != i)
            {
               auto moved = std::move(l->effects[(size_t)i]);
               l->effects.erase(l->effects.begin() + i);
               l->effects.insert(l->effects.begin() + sEffOp.to, std::move(moved));
            }
            else if (sEffOp.op == 5 && l->effects[(size_t)i].uid == 0)
            {
               const S::Effect copy = l->effects[(size_t)i];
               l->effects.insert(l->effects.begin() + i + 1, copy);
            }
            else if (sEffOp.op == 6 && l->effects[(size_t)i].uid == 0)
            {
               S::Effect& e = l->effects[(size_t)i];
               S::Effect fresh = NewNativeEffect(e.adjType);
               fresh.on = e.on;
               e = fresh;
            }
            else if (sEffOp.op == 3)
            {
               const uint64_t uid = l->effects[(size_t)i].uid;
               l->effects.erase(l->effects.begin() + i);
               if (GraphNode* gn = uid != 0 ? FindNodeByUid(uid) : nullptr)
                  RemoveNodeByIndex(gn->index);
            }
            Touch();
         }
      }
   sEffOp = {};
}

void EffectStack(Scene2DNode* doc, Layer& l)
{
   SectionCard::Begin(T("Look"));
   const float avail = Ui::AvailW();
   const float preW = tok::view2d_pre_w;
   AddEffectMenu(l, std::max(tok::view2d_effect_stack_min, avail - preW - tok::space_1));
   FormParts::Inline(0.0f, tok::space_1);
   EffectPresets(l, preW);
   if (!l.effects.empty())
   {
      NodeRow(T("Mask from"), &l.effMaskUid, true, "effmask" + std::to_string(l.id));
      // The painted filter mask: black brings the layer back as it was there.
      if (!l.HasFilterMask())
      {
         if (TextChip(L("Paint a mask##v2dfmadd"), false, T("Add a filter mask to paint where the effects show")))
            sPending.what = Pending::AddFxMask;
      }
      else
      {
         const bool aim = sEditFxMask && Active(doc) == &l;
         if (TextChip(L("Paint mask##v2dfmpaint"), aim, T("The brush paints the filter mask")))
         {
            SelectOnly(l.id);
            sEditFxMask = !aim;
            sEditMask = false;
         }
         FormParts::Inline(0.0f, tok::space_1);
         if (TextChip(L("Blur##v2dfmblur"), false, T("Blur the filter mask: feathers its edges")))
            sPending.what = Pending::BlurFxMask;
         FormParts::Inline(0.0f, tok::space_1);
         if (TextChip(L("Delete##v2dfmdel"), false, T("Delete the filter mask")))
            sPending.what = Pending::RemoveFxMask;
         BarSlider("##v2dfmblurpx", &sFxMaskBlur, params::view2d::feather_lo, params::view2d::feather_hi, "Blur %.0f px", kWellL);
      }
   }
   for (int i : ReorderDrag::Order("V2DEFF", (int)l.effects.size()))
   {
      ReorderDrag::Flow(i);
      ImGui::PushID(1000 + i);
      EffectRows(doc, l, i);
      ImGui::PopID();
   }
   SectionCard::End();   // the last card closes inside the list, so its glide applies to it too
   if (const ReorderDrag::Move m = ReorderDrag::End())
      sEffOp = { l.id, m.from, 4, sDocUid, m.to };
}

// A style's settings; `primary` is the layer's own slot (its rows can be modulated), else one of its extras.

void FxContourRow(Scene2DNode::Fx& f, int key)
{
   static const float kPre[4][4] = { { 0.25f, 0.25f, 0.75f, 0.75f }, { 0.3f, 0.1f, 0.7f, 0.9f }, { 0.45f, 0.05f, 0.55f, 0.95f },
                                     { 0.4f, 1.0f, 0.8f, 0.0f } };
   static std::map<int, bool> sCustomContours;
   int pick = sCustomContours[key] ? 4 : -1;
   if (pick < 0)
   {
      pick = 4;
      for (int i = 0; i < 4; i++)
         if (std::equal(f.contour, f.contour + 4, kPre[i]))
            pick = i;
   }
   if (ComboRow(T("Contour"), &pick, { T("Linear"), T("Soft"), T("Hard"), T("Ring"), T("Custom") }))
   {
      if (pick < 4)
      {
         sCustomContours[key] = false;
         std::copy(kPre[pick], kPre[pick] + 4, f.contour);
         Touch();
      }
      else
      {
         sCustomContours[key] = true;
      }
   }
   if (pick == 4)
   {
      std::vector<float> c = { 0.0f, 0.0f, f.contour[0], f.contour[1], f.contour[2], f.contour[3], 1.0f, 1.0f };
      CurveEditor(c, key);
      const size_t n = c.size();
      const float got[4] = { n >= 6 ? c[2] : 0.25f, n >= 6 ? c[3] : 0.25f, n >= 6 ? c[n - 4] : 0.75f, n >= 6 ? c[n - 3] : 0.75f };
      if (!std::equal(got, got + 4, f.contour))
      {
         std::copy(got, got + 4, f.contour);
         Touch();
      }
   }
}

void FxRows(Layer& l, int t, Scene2DNode::Fx& f, bool primary)
{
   using S = Scene2DNode;
   const bool two = t == S::kFxBevel || t == S::kFxGradient || t == S::kFxPattern;
   if (t == S::kFxGradient)
   {
      const float a[4] = { f.c[0], f.c[1], f.c[2], 1.0f }, b[4] = { f.c2[0], f.c2[1], f.c2[2], 1.0f };
      if (GradientRows("##v2dfxgrad", f.stops, a, b))
      {
         // The ends stay in the two colours; the first colour's alpha is the effect's opacity.
         std::copy(f.stops.front().c, f.stops.front().c + 3, f.c);
         std::copy(f.stops.back().c, f.stops.back().c + 3, f.c2);
      }
   }
   else
      ColorRow(T(t == S::kFxBevel ? "Highlight" : "Colour"), f.c);
   if (two && t != S::kFxGradient && !(t == S::kFxBevel && f.material >= 0))
      ColorRow(T(t == S::kFxBevel ? "Shadow" : "Second"), f.c2);
   const int fb = S::kLfFxBase + t * S::kLfFxFields;
   if (primary)
      ModNext(l, fb + 3);
   SliderRow(T("Opacity"), &f.c[3], 0.0f, 1.0f, "%.2f");
   if (t != S::kFxBevel)
   {
      int bm = std::clamp(f.blend, 0, 6);
      if (ComboRow(T("Blend"), &bm, { T("Normal"), T("Multiply"), T("Screen"), T("Overlay"), T("Soft Light"), T("Add"), T("Colour") }))
         f.blend = bm;
   }
   if (t == S::kFxGradient)
   {
      int gs = std::clamp(f.style, 0, 3);
      if (ComboRow(T("Style"), &gs, { T("Linear"), T("Radial"), T("Reflected"), T("Diamond") }))
         f.style = gs;
   }
   if (t == S::kFxInnerGlow)
   {
      int igs = std::clamp(f.style, 0, 1);
      if (ComboRow(T("Source"), &igs, { T("Edge"), T("Centre") }))
         f.style = igs;
   }
   if (t == S::kFxSatin)
   {
      bool inv = f.style != 0;
      if (BoolRow(T("Invert"), &inv))
         f.style = inv ? 1 : 0;
   }
   if (t == S::kFxBevel)
   {
      int dir = std::clamp(f.style, 0, 1);
      if (ComboRow(T("Direction"), &dir, { T("Up"), T("Down") }))
         f.style = dir;
   }
   if (t == S::kFxShadow || t == S::kFxInner || t == S::kFxSatin || two)
   {
      if (primary)
         ModNext(l, fb + 2);
      SliderRow(T("Angle"), &f.angle, params::view2d::angle_lo, params::view2d::angle_hi, "%.0f°");
      if (t == S::kFxShadow || t == S::kFxInner || t == S::kFxBevel)
      {
         if (ActionButton::Draw((std::string(T("Sync Light Angle")) + "##v2dfxgl" + std::to_string(t)).c_str(),
                                ImVec2(-1.0f, 0.0f), ActionButton::Kind::Plain))
         {
            PushUndoCheckpoint("Sync global light angle");
            l.fx[S::kFxShadow].angle = f.angle;
            l.fx[S::kFxInner].angle = f.angle;
            l.fx[S::kFxBevel].angle = f.angle;
            Touch();
         }
      }
   }
   if (t == S::kFxShadow || t == S::kFxInner || t == S::kFxBevel || t == S::kFxSatin)
   {
      if (primary)
         ModNext(l, fb + 1);
      if (t == S::kFxBevel)
         SliderRow(T("Depth"), &f.dist, params::view2d::dist_lo, params::view2d::dist_hi, "%.0f%%");
      else
         SliderRow(T("Distance"), &f.dist, params::view2d::dist_lo, params::view2d::dist_hi, "%.0f px");
   }
   if (t != S::kFxOverlay && t != S::kFxGradient)
   {
      if (primary)
         ModNext(l, fb);
      SliderRow(T(t == S::kFxStroke ? "Width" : t == S::kFxPattern ? "Scale" : "Size"), &f.size, params::view2d::size_3_lo, params::view2d::size_3_hi, "%.0f px");
   }
   if (t == S::kFxShadow || t == S::kFxInner || t == S::kFxGlow || t == S::kFxInnerGlow)
      SliderRow(T("Spread"), &f.spread, 0.0f, 1.0f, "%.2f");
   if (t == S::kFxStroke)
   {
      int pos = f.pos;
      if (ComboRow(T("Position"), &pos, { T("Outside"), T("Inside"), T("Centre") }))
         f.pos = pos;
   }
   if (t == S::kFxPattern)
   {
      std::vector<std::string> names;
      for (int p = 0; p < S::kFxPatternCount; p++)
         names.push_back(T(S::FxPatternName(p)));
      int p = std::clamp(f.pattern, 0, S::kFxPatternCount - 1);
      if (ComboRow(T("Pattern"), &p, names))
         f.pattern = p;
   }
   if (t == S::kFxBevel)
   {
      int m = f.material + 1;
      if (ComboRow(T("Material"), &m, { T("Plain"), T("Plasticine"), T("Metal"), T("Chrome"), T("Stipple") }))
         f.material = m - 1;
   }
   if (t == S::kFxShadow || t == S::kFxGlow || t == S::kFxBevel || t == S::kFxSatin)
      FxContourRow(f, (int)ImHashData(&t, sizeof t, ImGui::GetID("ct")));   // whole id: this layer's scope plus the effect
}

void DrawEffectsTab(Scene2DNode* doc)
{
   Layer* l = Active(doc);
   if (l == nullptr || l->kind == Kind::Adjust)
   {
      CentredText(ImGui::GetCursorScreenPos().y, l == nullptr ? T("No layer selected") : T("No effects here"));
      return;
   }
   EffectStack(doc, *l);
   ApplyEffectEdits(doc);
   l = Active(doc);
   if (l == nullptr || l->kind == Kind::Group)
      return;
   int removeMore = -1;
   for (int t = 0; t < Scene2DNode::kFxCount; t++)
   {
      if (!l->fx[t].on)
         continue;
      ImGui::PushID(t);
      const std::string base = "##v2dfx" + std::to_string(l->id) + "_" + std::to_string(t);
      const std::string winKey = "v2dfx/" + std::to_string(sDocUid) + "/" + std::to_string(l->id) + "/" + std::to_string(t);
      const char* english = Scene2DNode::FxName(t);
      SectionCard::Begin();
      const float rowY = ImGui::GetCursorPosY();
      {
         Ui::CentreInRow centred(ImGui::GetFrameHeight(), CheckBox::Size());
         bool on = l->fx[t].on;
         if (CheckBox::Box((base + "on").c_str(), &on))
         {
            PushUndoCheckpoint("Toggle layer style");
            l->fx[t].on = on;
            Touch();
         }
         FormParts::Inline(0.0f, tok::space_2);
      }
      const ImVec2 np = CardTitle(base + "name", T(english), l->fx[t].on, 1, winKey, T("Click for all settings, right-click for more"));
      // Drag the style's header onto a layer row: it moves there (Alt copies), PhotoCraft transferEffects.
      {
         const int pay[2] = { l->id, t };
         ReorderDrag::Source("V2D_FX", pay, sizeof(pay), T(english));
      }
      // Right-click on the header: the style's own menu.
      if (MenuParts::ContextClicked() || MenuParts::TestOpen("##v2dfxmenu"))
         ImGui::OpenPopup("##v2dfxmenu");
      if (MenuParts::BeginPopup("##v2dfxmenu"))
      {
         if (MenuParts::Item(T("All Settings"), nullptr, SettingsWindow::IsOpen(winKey)))
            SettingsWindow::Toggle(winKey);
         MenuParts::Separator();
         if (MenuParts::Item(T("Add Another"), nullptr))
         {
            PushUndoCheckpoint("Add layer style");
            Scene2DNode::Fx g = l->fx[t];
            l->fxMore.emplace_back(t, g);
            Touch();
         }
         Scene2DNode::Fx fresh = Scene2DNode::FxDefault(t);
         fresh.on = true;
         if (MenuParts::Item(T("Reset"), nullptr, false, !Scene2DNode::FxSame(l->fx[t], fresh)))
         {
            PushUndoCheckpoint("Reset layer style");
            l->fx[t] = Scene2DNode::FxDefault(t);
            l->fx[t].on = true;
            Touch();
         }
         MenuParts::Separator();
         if (MenuParts::Item(T("Remove Style"), nullptr))
         {
            PushUndoCheckpoint("Remove layer style");
            l->fx[t].on = false;
            Touch();
         }
         MenuParts::EndPopup();
      }
      FormParts::Inline(0.0f, tok::space_2);
      if (HeaderIcon((base + "set").c_str(), IconsInfinite::Sliders, SettingsWindow::IsOpen(winKey), T("All settings"), rowY))
         SettingsWindow::Toggle(winKey);
      // The window: the style's every row, then the other copies of the same kind, each with its own settings.
      SettingsWindow::Draw(winKey, T(english), WinAt(np.y), [&]() {
         MoreRows mr;
         FxRows(*l, t, l->fx[t], true);
         for (int m = 0; m < (int)l->fxMore.size(); m++)
         {
            if (l->fxMore[(size_t)m].first != t)
               continue;
            ImGui::PushID(100 + m);
            Divider::Rule();
            Scene2DNode::Fx& g = l->fxMore[(size_t)m].second;
            BoolRow(T("On"), &g.on);
            FxRows(*l, t, g, false);
            if (ActionButton::Draw(T("Remove"), ImVec2(-1.0f, 0.0f), ActionButton::Kind::Plain))
               removeMore = m;
            ImGui::PopID();
         }
      });
      ImGui::PopID();
   }
   if (removeMore >= 0 && removeMore < (int)l->fxMore.size())
   {
      PushUndoCheckpoint("Remove layer style");
      l->fxMore.erase(l->fxMore.begin() + removeMore);
      Touch();
   }
}

// Adjustment layers live in the Layers list (Look is the selected layer's own effects). Each one's settings window

// opens from its thumbnail, its right-click menu or a double-click, and is drawn here every frame, whatever tab

// is showing, so it stays open while you work.

void DrawAdjustWindows(Scene2DNode* doc)
{
   std::vector<Layer>& ls = doc->Layers();
   for (Layer& lr : ls)
   {
      Layer* l = &lr;
      if (l->kind != Kind::Adjust)
         continue;
      const std::string winKey = "v2dadj/" + std::to_string(sDocUid) + "/" + std::to_string(l->id);
      if (!SettingsWindow::IsOpen(winKey))
         continue;
      const std::string title = l->name.empty() ? std::string(T(Scene2DNode::AdjName(l->adjType))) : l->name;
      ImGui::PushID(l->id);
      SettingsWindow::Draw(winKey, title.c_str(), WinAt(ImGui::GetWindowPos().y + tok::view2d_adjust_windows_span), [&]() {
         MoreRows mr;
         float lo = 0, hi = 1;
         Scene2DNode::AdjRange(l->adjType, lo, hi);
         const char* fmt = AdjFmt(l->adjType);
         if (l->adjType != Scene2DNode::kAdjGradientMap)
         {
            ModNext(*l, Scene2DNode::kLfAdjust);
            SliderRow(T(AdjAmountLabel(l->adjType)), &l->adjAmt, lo, hi, fmt);
            int drive = l->adjDrive;
            if (ComboRow(T("Drive"), &drive, { T("None"), "A", "B", "C", "D" }))
               l->adjDrive = drive;
            if (l->adjDrive > 0)
               SliderRow(T("To"), &l->adjTo, lo, hi, fmt);
            AdjExtras(*l, l->id, doc);
            BoolRow(T("Map colours"), &l->adjMap);
         }
         if (l->adjType == Scene2DNode::kAdjGradientMap || l->adjMap)
         {
            if (l->adjType == Scene2DNode::kAdjGradientMap)
               BoolRow(T("Dither"), &l->adjDither);
            if (GradientRows("##v2dadjgrad", l->stops, l->colorA, l->colorB))
            {
               std::copy(l->stops.front().c, l->stops.front().c + 4, l->colorA);
               std::copy(l->stops.back().c, l->stops.back().c + 4, l->colorB);
               Touch();
            }
         }
      });
      ImGui::PopID();
   }
}

// Colour: the document's adjustment layers as their own tab (whole-layer colour work), apart from Look (the

// selected layer's effects). Searchable Add; each card is on box, name, gear; drag a card to reorder. The

// settings windows themselves are drawn by DrawAdjustWindows, so they stay open on every tab.

// An adjustment card's right-click menu.
void AdjustmentRows(Scene2DNode* doc, Layer& layer, const std::string& winKey, int& deleteId)
{
   Layer* l = &layer;
   const int id = layer.id;
   if (MenuParts::Item(T("All Settings"), nullptr, SettingsWindow::IsOpen(winKey)))
      SettingsWindow::Toggle(winKey);
   MenuParts::Separator();
   if (MenuParts::Item(l->clip ? T("Release Clipping Mask") : T("Create Clipping Mask"), Keymap::Text(Keymap::Act::V2ClipMask)))
   {
      PushUndoCheckpoint("Clipping mask");
      l->clip = !l->clip;
      Touch();
   }
   if (MenuParts::Item(T("Duplicate Adjustment"), Keymap::Text(Keymap::Act::V2DuplicateLayer)))
      sPending.what = Pending::Duplicate;
   if (MenuParts::Item(T("Merge Down"), Keymap::Text(Keymap::Act::V2MergeDown), false, LayerUnder(doc, id) != 0))
      sPending.what = Pending::MergeDown;
   MenuParts::Separator();
   if (MenuParts::Item(T("Delete Adjustment"), Keymap::Text(Keymap::Act::Delete)))
      deleteId = id;
}

void DrawColourTab(Scene2DNode* doc)
{
   SectionCard::Begin(T("Adjustment layers"));
   static char sAdjSearch[64] = "";
   static ImVec2 sAdjPopPos(0, 0);
   if (ActionButton::Draw((std::string(T("Add")) + "##v2daddadjbtn").c_str(), ImVec2(-1.0f, 0.0f), ActionButton::Kind::Plain))
   {
      sAdjSearch[0] = 0;
      sAdjPopPos = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + tok::space_1);
      ImGui::OpenPopup("##v2daddadjpop");
   }
   ImGui::SetNextWindowPos(sAdjPopPos, ImGuiCond_Appearing);
   if (MenuParts::BeginPopup("##v2daddadjpop"))
   {
      ImGui::SetNextItemWidth(sFieldW);
      if (ImGui::IsWindowAppearing())
         UiInteract::FocusHere();
      FieldWell::InputText("##v2dadjq", sAdjSearch, sizeof sAdjSearch);
      MenuParts::Separator();
      if (sAdjSearch[0] != 0)
      {
         bool any = false;
         for (int t = 0; t < Scene2DNode::kAdjCount; t++)
            if (FilterMatch(T(Scene2DNode::AdjName(t)), sAdjSearch) || FilterMatch(Scene2DNode::AdjGroup(t), sAdjSearch))
            {
               any = true;
               if (MenuParts::Item(T(Scene2DNode::AdjName(t)), T(Scene2DNode::AdjGroup(t)), false, true))
               {
                  sPending.what = Pending::AddAdjust;
                  sPending.arg = t;
               }
            }
         if (!any)
            ImGui::TextDisabled("%s", T("No matching adjustments"));
      }
      else
      {
         for (const char* g : { "Adjust", "Colour", "Stylize" })
         {
            if (!MenuParts::SubMenu(T(g), true))
               continue;
            for (int t = 0; t < Scene2DNode::kAdjCount; t++)
               if (std::strcmp(Scene2DNode::AdjGroup(t), g) == 0 &&
                   MenuParts::Item(T(Scene2DNode::AdjName(t)), nullptr, false, true))
               {
                  sPending.what = Pending::AddAdjust;
                  sPending.arg = t;
               }
            MenuParts::EndMenu();
         }
      }
      MenuParts::EndPopup();
   }
   int moveFrom = 0, moveTo = 0;
   bool moveBelow = false;
   int deleteId = 0;
   std::vector<Layer>& ls = doc->Layers();
   // The adjustment layers top first, as the Layers list shows them; a drag reorders among them, live.
   std::vector<int> adj;
   for (int i = (int)ls.size() - 1; i >= 0; i--)
      if (ls[i].kind == Kind::Adjust)
         adj.push_back(i);
   for (int k : ReorderDrag::Order("V2DADJCARD", (int)adj.size()))
   {
      ReorderDrag::Flow(k);
      Layer* l = &ls[adj[k]];
      const int id = l->id;
      const std::string base = "##v2dadj" + std::to_string(id);
      const std::string winKey = "v2dadj/" + std::to_string(sDocUid) + "/" + std::to_string(id);
      const char* english = Scene2DNode::AdjName(l->adjType);
      ImGui::PushID(id);
      SectionCard::Begin();
      const float rowY = ImGui::GetCursorPosY();
      {
         Ui::CentreInRow centred(ImGui::GetFrameHeight(), CheckBox::Size());
         bool on = l->visible;
         if (CheckBox::Box((base + "on").c_str(), &on))
         {
            SetLayerVisible(doc, l, on, on ? "Show adjustment" : "Hide adjustment");
            Touch();
         }
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("On"));
         FormParts::Inline(0.0f, tok::space_2);
      }
      const std::string title = (l->name.empty() ? std::string(T(english)) : l->name) +
                                (l->clip ? std::string(" · ") + T("Clipped") : std::string());
      CardTitle(base + "name", title, l->visible, 1, winKey, T("Click for all settings, right-click for more"));
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
         SelectOnly(id);
      ReorderDrag::Item(k, title.c_str(), nullptr, 0, sCardSpan);
      // Right-click on the header: an adjustment layer's own menu (no pixel ops).
      if (MenuParts::ContextClicked() || MenuParts::TestOpen("##v2dadjmenu"))
      {
         SelectOnly(id);
         ImGui::OpenPopup("##v2dadjmenu");
      }
      if (MenuParts::BeginPopup("##v2dadjmenu"))
      {
         AdjustmentRows(doc, *l, winKey, deleteId);
         MenuParts::EndPopup();
      }
      FormParts::Inline(0.0f, tok::space_2);
      if (HeaderIcon((base + "set").c_str(), IconsInfinite::Sliders, SettingsWindow::IsOpen(winKey), T("All settings"), rowY))
         SettingsWindow::Toggle(winKey);
      ImGui::PopID();
   }
   SectionCard::End();
   if (const ReorderDrag::Move m = ReorderDrag::End())
   {
      moveFrom = ls[adj[m.from]].id;
      moveTo = ls[adj[m.to]].id;
      moveBelow = m.to > m.from;   // moving down the list lands under the card it passes
   }
   if (moveFrom != 0 && moveTo != 0 && moveFrom != moveTo && !doc->IsInside(moveTo, moveFrom))
   {
      PushUndoCheckpoint("Reorder adjustment");
      doc->MoveLayer(moveFrom, moveTo, moveBelow, false);
      Touch();
   }
   if (deleteId != 0)
   {
      PushUndoCheckpoint("Delete adjustment");
      doc->RemoveLayer(deleteId);
      sSel.erase(std::remove(sSel.begin(), sSel.end(), deleteId), sSel.end());
      SettingsWindow::Close("v2dadj/" + std::to_string(sDocUid) + "/" + std::to_string(deleteId));
      Touch();
   }
}

void DrawDocumentTab(Scene2DNode* doc)
{
   Scene2DNode::Document& d = doc->Doc();
   SectionCard::Begin(T("Document"));
   FieldLabel(T("Preset"));
   ImGui::SetNextItemWidth(sFieldW);
   if (MenuParts::BeginCombo("##v2dpreset", T("Choose...")))
   {
      for (const Preset& p : kPresets)
         if (MenuParts::Choice(p.name, p.w == d.w && p.h == d.h))
         {
            PushUndoCheckpoint("Document size");
            doc->CanvasSize(p.w, p.h, 4);
         }
      MenuParts::EndCombo();
   }
   static int sCanvasW = 0, sCanvasH = 0, sAnchor = tok::view2d_anchor;
   if (sSizeFor != sDocUid || sSizeSeenW != d.w || sSizeSeenH != d.h)
   {
      sSizeFor = sDocUid;
      sSizeSeenW = sCanvasW = sImageW = d.w;
      sSizeSeenH = sCanvasH = sImageH = d.h;
      sImageDpi = d.dpi;
   }
   SectionCard::Begin(T("Canvas size"));
   {
      // Common sizes, as the new-document dialogs of Photoshop and Affinity offer them.
      static const int kPresets[][2] = { { 1280, 720 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }, { 1080, 1080 },
                                         { 1080, 1350 }, { 1080, 1920 }, { 2048, 2048 }, { 2480, 3508 }, { 3508, 2480 } };
      static const char* const kPresetNames[] = { "HD 1280 x 720", "Full HD 1920 x 1080", "QHD 2560 x 1440", "4K 3840 x 2160",
                                                  "Square 1080", "Portrait 1080 x 1350", "Story 1080 x 1920", "Square 2048",
                                                  "A4 300 dpi", "A4 landscape 300 dpi" };
      int match = -1;
      for (int i = 0; i < 10; i++)
         if (kPresets[i][0] == sCanvasW && kPresets[i][1] == sCanvasH)
            match = i;
      int pick = match + 1;
      if (ComboRow(T("Preset"), &pick, { T("Custom"), kPresetNames[0], kPresetNames[1], kPresetNames[2], kPresetNames[3],
                                         kPresetNames[4], kPresetNames[5], kPresetNames[6], kPresetNames[7], kPresetNames[8],
                                         kPresetNames[9] }) &&
          pick > 0)
      {
         sCanvasW = kPresets[pick - 1][0];
         sCanvasH = kPresets[pick - 1][1];
      }
   }
   {
      // W and H on one row, as the layer's Size.
      float wh[2] = { (float)sCanvasW, (float)sCanvasH };
      float* const p[2] = { &wh[0], &wh[1] };
      const char* const fmts[2] = { "W %.0f", "H %.0f" };
      const int c = DragMulti(T("Size"), p, fmts, params::view2d::size_speed, 1.0f, 1.0f, params::view2d::size_def);
      sCanvasW = (int)std::lround(wh[0]);
      sCanvasH = (int)std::lround(wh[1]);
      if ((c & 1) && d.ratioLock)
         sCanvasH = (int)std::lround(sCanvasW * (float)d.h / (float)d.w);
      if ((c & 2) && d.ratioLock)
         sCanvasW = (int)std::lround(sCanvasH * (float)d.w / (float)d.h);
   }
   AnchorRow(T("Anchor"), &sAnchor);
   BoolRow(T("Keep proportions"), &d.ratioLock);
   Ui::BeginDisabled(sCanvasW == d.w && sCanvasH == d.h);
   if (TextChip(L("Apply##v2dcanvas"), false, T("Grow or shrink the document; layers keep their place")))
   {
      PushUndoCheckpoint("Canvas size");
      doc->CanvasSize(sCanvasW, sCanvasH, sAnchor);
   }
   Ui::EndDisabled();
   SectionCard::Begin(T("Image size"));
   {
      float wh[2] = { (float)sImageW, (float)sImageH };
      float* const p[2] = { &wh[0], &wh[1] };
      const char* const fmts[2] = { "W %.0f", "H %.0f" };
      const int c = DragMulti(T("Size##img"), p, fmts, params::view2d::size_speed, 1.0f, 1.0f, params::view2d::size_def);
      sImageW = (int)std::lround(wh[0]);
      sImageH = (int)std::lround(wh[1]);
      if (c & 1)
         sImageH = (int)std::lround(sImageW * (float)d.h / (float)d.w);
      if (c & 2)
         sImageW = (int)std::lround(sImageH * (float)d.w / (float)d.h);
      float* const pd[1] = { &sImageDpi };
      const char* const fd[1] = { "%.0f ppi" };
      const float dpiWas = sImageDpi;
      DragMulti(T("Resolution"), pd, fd, params::view2d::one_field, 1.0f, params::view2d::dpi_lo, params::view2d::dpi_hi);
      if (sImageDpi != dpiWas && sImagePrint && d.dpi > 0)
      {
         sImageW = (int)std::lround(d.w * sImageDpi / d.dpi);
         sImageH = (int)std::lround(d.h * sImageDpi / d.dpi);
      }
   }
   BoolRow(T("Keep print size"), &sImagePrint);
   ComboRow(T("Resample"), &sImageResample, { T("Smooth"), T("Nearest"), T("Preserve Details") });
   Ui::BeginDisabled(sImageW == d.w && sImageH == d.h && sImageDpi == d.dpi);
   if (TextChip(L("Apply##v2dimage"), false, T("Scale the document and every layer with it")))
   {
      PushUndoCheckpoint("Image size");
      doc->ImageSizeDpi(sImageW, sImageH, sImageDpi, false, sImageResample == 1, sImageResample == 2);
   }
   Ui::EndDisabled();

   SectionCard::Begin(T("Background"));
   ComboRow(T("Fill"), &d.background, { T("White"), T("Black"), T("Colour"), T("Transparent") });
   if (d.background == 2)
      ColorRow(T("Colour"), d.bgColor);
   BoolRow(T("Blend in linear light"), &d.linear);
   BoolRow(T("Keep light above 1.0"), &d.headroom);

   SectionCard::Begin(T("Rulers, guides, grid"));
   {
      Pairs g;
      BoolRow(T("Rulers"), &d.rulers);
      BoolRow(T("Guides"), &d.guidesOn);
      BoolRow(T("Grid"), &d.grid);
      BoolRow(T("Snap"), &d.snap);
   }
   if (d.grid)
   {
      DragRow(T("Grid size"), &d.gridSize, 1.0f, "%.0f px", params::view2d::grid_size_lo, params::view2d::grid_size_hi);
      FieldLabel(T("Subdivisions"));
      ImGui::SetNextItemWidth(sFieldW);
      if (FieldWell::Slider("##v2dsub", &d.gridSubdiv, params::view2d::grid_subdiv_lo, params::view2d::grid_subdiv_hi, "%d"))
         Touch();
      UndoOnActivate();
   }
   Ui::BeginDisabled(d.guidesX.empty() && d.guidesY.empty());
   if (TextChip(L("Clear Guides##v2dclear"), false, nullptr))
   {
      PushUndoCheckpoint("Clear guides");
      d.guidesX.clear();
      d.guidesY.clear();
      Touch();
   }
   Ui::EndDisabled();
   FormParts::Inline(0.0f, tok::space_1);
   if (TextChip(L("Centre Guides##v2dcentre"), false, nullptr))
   {
      PushUndoCheckpoint("Add guides");
      d.guidesOn = true;
      d.guidesX.push_back(d.w * 0.5f);
      d.guidesY.push_back(d.h * 0.5f);
      Touch();
   }
}

void DrawOutputTab(Scene2DNode* doc, float availW)
{
   Scene2DNode::Document& d = doc->Doc();
   SectionCard::Begin(T("Render"));
   ComboRow(T("Image"), &sImageFormat, { "PNG", "JPEG" });
   if (OutputNode* o = sImageFormat == 1 ? FindOutput() : nullptr)
   {
      float q = (float)std::clamp(o->jpegQuality, 1, 100);
      if (SliderRow(T("Quality"), &q, params::view2d::q_lo, params::view2d::q_hi, "%.0f"))
         o->jpegQuality = (int)std::lround(q);
   }
   Ui::BeginDisabled(gOfflineRender.active);
   if (ActionButton::Draw(L("Render Image##v2dimg"), ImVec2(availW, 0)))
      sPending.what = Pending::RenderImage;
   Ui::EndDisabled();
   ImGui::TextDisabled(T("%d x %d, F12"), d.w, d.h);
   SectionCard::Begin(T("Animation"));
   ComboRow(T("Video"), &sVideoFormat, { "MP4", "MOV" });
   {
      Pairs g;
      DragRow(T("Frame rate"), &d.fps, params::view2d::fps_speed, "%.0f fps", params::view2d::fps_lo, params::view2d::fps_hi);
      DragRow(T("Length"), &d.seconds, params::view2d::seconds_speed, "%.1f s", params::view2d::seconds_lo, params::view2d::seconds_hi);
   }
   Ui::BeginDisabled(gOfflineRender.active);
   if (ActionButton::Draw(L("Render Animation##v2danim"), ImVec2(availW, 0)))
      sPending.what = Pending::RenderAnim;
   ImGui::EndDisabled();
   ImGui::TextDisabled("%s", Keymap::Text(Keymap::Act::V2RenderAnim));
   OutputNode* out = FindOutput();
   if (out != nullptr && !out->RecordStatus().empty())
      ImGui::TextDisabled("%s", out->RecordStatus().c_str());
   if (!sStillPath.empty())
      ImGui::TextDisabled("%s", T("Saving image..."));
   std::error_code ec;
   if (!sLastRender.empty() && std::filesystem::exists(sLastRender, ec))
   {
      ImGui::PushTextWrapPos(0.0f);
      ImGui::TextDisabled("%s", sLastRender.c_str());
      ImGui::PopTextWrapPos();
      if (ActionButton::Draw(L("Reveal##v2dreveal"), ImVec2(availW, 0)))
         if (!AuditNoDialog())
            Platform::RevealInFileManager(sLastRender);
   }
}

// A document's label in the picker and the Duplicate To menu: its own name, else "Document N".

std::string DocLabel(const GraphNode* gn)
{
   auto* d = gn != nullptr ? dynamic_cast<Scene2DNode*>(gn->node.get()) : nullptr;
   if (d != nullptr && !d->Doc().name.empty())
      return d->Doc().name;
   return std::string(T("Document")) + " " + std::to_string(gn != nullptr ? gn->index : 0);
}

void ClipLayers(Scene2DNode* doc, const std::vector<int>& ids)
{
   sClip = doc->CopyLayers(ids);
   sClipDoc = sDocUid;
   sClipStyles = doc->Doc().textStyles;
}

// The clip as this document should paste it: from another document, with fresh link groups and styles by name.

std::vector<Scene2DNode::Layer> ClipFor(Scene2DNode* doc)
{
   std::vector<Scene2DNode::Layer> clip = sClip;
   if (sClipDoc != 0 && sClipDoc != sDocUid)
      doc->AdoptLayers(clip, sClipStyles);
   return clip;
}

// The document picker's menu.
void DocumentRows(Scene2DNode* doc)
{
   if (MenuParts::Item(T("New Document"))) sPending.what = Pending::NewDoc;
   if (MenuParts::Item(T("Duplicate Document"))) sPending.what = Pending::DuplicateDoc;
   if (doc != nullptr && !MenuParts::Agent().on)
   {
      // The document's own name (saved with it; empty shows "Document N").
      char nameBuf[128];
      std::snprintf(nameBuf, sizeof nameBuf, "%s", doc->Doc().name.c_str());
      const std::string before = doc->Doc().name;
      if (FieldWell::InputText("##v2ddocname", nameBuf, sizeof nameBuf, 0))
      {
         doc->Doc().name = nameBuf;
         gPatchDirty = true;
      }
      PanelKit::UndoOnChange(&doc->Doc().name, before, "Rename document");
   }
   if (MenuParts::Item(T("Open PSD or ORA..."))) sPending.what = Pending::OpenFile;
   if (MenuParts::Item(T("New from Clipboard"))) sPending.what = Pending::NewFromClip;
   if (MenuParts::Item(T("Place Embedded..."), nullptr, false, doc != nullptr)) PlaceEmbedded(doc);
   MenuParts::Separator();
   ExportSubMenu(doc);
   if (MenuParts::Item(T("Export PSD..."), nullptr, false, doc != nullptr)) sPending.what = Pending::ExportPsd;
   if (MenuParts::Item(T("Export ORA..."), nullptr, false, doc != nullptr)) sPending.what = Pending::ExportOra;
   MenuParts::Separator();
   if (MenuParts::Item(T("Delete Document"), nullptr, false, doc != nullptr)) sPending.what = Pending::DeleteDoc;
}

void DrawDocPicker(Scene2DNode* doc, float w)
{
   std::vector<GraphNode*> docs;
   for (GraphNode& gn : gNodes)
      if (dynamic_cast<Scene2DNode*>(gn.node.get()) != nullptr)
         docs.push_back(&gn);
   GraphNode* self = DocGraphNode();
   auto nameOf = [](const GraphNode* gn) { return DocLabel(gn); };
   ImGui::SetNextItemWidth(w - kIconW - tok::space_1);
   Ui::PushFramePad(ImVec2(tok::space_2, (PanelKit::Chip() - ImGui::GetFontSize()) * 0.5f));
   const bool docsOpen = MenuParts::BeginCombo("##v2ddocs", self != nullptr ? nameOf(self).c_str() : "");
   ImGui::PopStyleVar();
   if (docsOpen)
   {
      for (GraphNode* gn : docs)
         if (MenuParts::Choice((nameOf(gn) + "##d" + std::to_string(gn->uid)).c_str(), gn == self))
         {
            sDocUid = gn->uid;
            sSel.clear();
            sNeedFit = true;
         }
      MenuParts::EndCombo();
   }
   FormParts::Inline(0.0f, tok::space_1);
   if (IconChip("##v2ddocmenu", IconsInfinite::Plus, false, T("New, duplicate or delete a document")))
      ImGui::OpenPopup("##v2ddocpop");
   if (MenuParts::BeginPopup("##v2ddocpop"))
   {
      DocumentRows(doc);
      MenuParts::EndPopup();
   }
}

void DrawSide(Scene2DNode* doc, float panelW)
{
   PushDockedPanelStyle(/*isChild=*/true);
   const ImVec2 savedPad = ImGui::GetStyle().WindowPadding;
   ImGui::GetStyle().WindowPadding = ImVec2(tok::space_3, tok::space_3);
   ImGui::BeginChild("##v2dside", ImVec2(panelW, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
   ImGui::GetStyle().WindowPadding = savedPad;
   PopDockedPanelStyle();
   sSideX = ImGui::GetWindowPos().x;
   UiDensity::Compact compact;   // the side panel is a compact strip (Photoshop / Affinity Properties size)
   sLabelW = SectionCard::LabelW();

   // The tab column: five stops. Layer holds its transform, Look holds the selected layer's effects and styles,
   // Colour holds the document's adjustment layers, Document holds the render settings.
   // sTab keeps its old values (1/2, 5/6, 3/4 open the same stop), so code that opens a tab by number still lands.
   const struct { const char* id; const char* icon; const char* tip; int tab; int alt; } kTabs[5] = {
      { "##v2dt0", IconsInfinite::Layers, "Layers", 0, 0 },
      { "##v2dt1", IconsInfinite::Edit, "Layer", 1, 2 },
      { "##v2dt5", IconsInfinite::FamilyEffects, "Look", 5, 5 },
      { "##v2dt6", IconsInfinite::Curve, "Colour", 6, 6 },
      { "##v2dt3", IconsInfinite::Crop, "Document", 3, 4 },
   };
   sTab = std::clamp(sTab, 0, 6);
   {
      Ui::Stack stack(Ui::Space::S1);
      ImGui::BeginGroup();
      for (int i = 0; i < 5; i++)
         if (IconChip(kTabs[i].id, kTabs[i].icon, sTab == kTabs[i].tab || sTab == kTabs[i].alt, T(kTabs[i].tip)))
            sTab = kTabs[i].tab;
      ImGui::EndGroup();
   }
   ActionButton::RowNext();

   sChip = SideChip();
   if (sTab == 0)
   {
      ImGui::BeginChild("##v2dlayers", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
      const float availW = Ui::AvailW();
      // One row gap for the whole tab (PanelKit), so the document row sits on the same pitch as the rows below it.
      Ui::PushItemGap(ImVec2(ImGui::GetStyle().ItemSpacing.x, PanelKit::RowGap()));
      DrawDocPicker(doc, availW);
      const float roomH = Ui::AvailH();
      DrawLayersCard(doc, availW, std::max(tok::view2d_side_ratio * (kRowH + 1.0f), roomH - tok::space_1));
      ImGui::PopStyleVar();
      EndChildSafe();
   }
   else
   {
      Ui::PushWindowPad(ImVec2(SectionCard::Pad(), 0.0f));
      ImGui::BeginChild("##v2dprops", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
      ImGui::PopStyleVar();
      SectionCard::BeginWindow();
      Ui::JoinBelow();
      const float w = std::floor(Ui::AvailW());
      sFieldW = std::floor(std::max(tok::view2d_field_w_min, w - sLabelW));   // whole pixels, so strip cells and wells end on one edge
      Ui::PushFramePad(ImVec2(ImGui::GetStyle().FramePadding.x, PanelKit::FramePadY()));
      Ui::PushItemGap(ImVec2(ImGui::GetStyle().ItemSpacing.x, PanelKit::RowGap()));
      if (sTab == 1 || sTab == 2)
      {
         DrawLayerTab(doc, 0);
         const Layer* al = Active(doc);
         if (al != nullptr && al->kind != Kind::Group && al->kind != Kind::Fill && al->kind != Kind::Adjust)
            DrawLayerTab(doc, 1);
      }
      else if (sTab == 5)
      {
         const Layer* al = Active(doc);
         if (al != nullptr && al->kind != Kind::Adjust)
            DrawEffectsTab(doc);
         else
         {
            SectionCard::Begin();
            ImGui::TextDisabled("%s", al != nullptr ? T("An adjustment layer: its settings are in Colour.")
                                                    : T("Select a layer to see its look."));
         }
      }
      else if (sTab == 6)
         DrawColourTab(doc);
      else
      {
         DrawDocumentTab(doc);
         DrawOutputTab(doc, w);
      }
      SectionCard::End();   // close the last card first, so the room below is not inside it
      Ui::Spacer(Ui::Space::S5);   // room under the last card so a scroll never ends on the edge
      ImGui::PopStyleVar(2);
      SectionCard::EndWindow();
      EndChildSafe();
   }
   DrawAdjustWindows(doc);   // open adjustment windows stay up on every tab
   compact.End(); // before the child closes: the pushes were made inside it
   EndChildSafe();
   sChip = tok::control_h;   // the compact scope is still alive here: back to the regular chip explicitly
   sLabelW = kLabelW;
   sSideX = -1.0f;
}
} // namespace app::v2d
