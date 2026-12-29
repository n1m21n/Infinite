// The 2D View: a Scene 2D document laid out as layers over node outputs, the way
// a picture is built in an image editor. Everything here edits the document's
// layers; the nodes themselves are only read, so a layer keeps animating under
// whatever is stacked on top of it. Plan: internal/plans/2d-view/README.md.

#include "app/panels/View2DInternal.h"

namespace app
{
bool gView2DOpen = false;
float gView2DHeight = tok::view2d_view2_d_height;
int gView2DDock = 0;
float gView2DWidth = tok::view2d_view2_d_width;
int gView2DDockBack = 0;
bool gView2DClaimedKeys = false;
int gView2DMenuEdit = 0;
std::string gView2DTools;
std::string gView2DSwatches;
ImVec2 gView2DRectMin, gView2DRectMax;

bool View2DPanelSelfCheckPart1(Scene2DNode*& doc, int& fails);
bool View2DPanelSelfCheckPart2(Scene2DNode*& doc, int& fails);
bool View2DPanelSelfCheckPart3(Scene2DNode*& doc, int& fails);
bool View2DPanelSelfCheckPart4(Scene2DNode*& doc, int& fails);

int View2DPanelSelfCheck(Scene2DNode* doc)
{
   int fails = 0;
   auto expect = [&](const char* what, bool pass) {
      printf("  [%s] panel: %s\n", pass ? "pass" : "FAIL", what);
      SelfTestFreeRetiredNodes();
      fails += pass ? 0 : 1;
   };
   if (doc == nullptr || doc->Layers().empty())
   {
      expect("a document to test on", false);
      return fails;
   }
   if (!View2DPanelSelfCheckPart1(doc, fails))
      return fails;
   if (!View2DPanelSelfCheckPart2(doc, fails))
      return fails;
   if (!View2DPanelSelfCheckPart3(doc, fails))
      return fails;
   if (!View2DPanelSelfCheckPart4(doc, fails))
      return fails;
   return fails;
}

// Fonts added with Add font..., kept by path in the app's support folder and registered again at start.
static std::string UserFontList()
{
   return AppPaths::AppSupportDir() + "/fonts.txt";
}

void LoadUserFonts()
{
   std::ifstream in(AppPaths::FsPath(UserFontList()));
   std::string line, fam;
   while (std::getline(in, line))
      if (!line.empty())
         Platform::AddFontFile(line, fam);
}

bool AddUserFont(const std::string& path, std::string& family)
{
   if (!Platform::AddFontFile(path, family))
      return false;
   std::vector<std::string> have;
   {
      std::ifstream in(AppPaths::FsPath(UserFontList()));
      std::string line;
      while (std::getline(in, line))
         if (!line.empty())
            have.push_back(line);
   }
   if (std::find(have.begin(), have.end(), path) == have.end())
   {
      std::ofstream out(AppPaths::FsPath(UserFontList()), std::ios::app);
      out << path << "\n";
   }
   return true;
}

#ifdef IMGUI_ENABLE_TEST_ENGINE
// UI audit (INFINITE_UIAUDIT_VIEW2D, docs/plans/ui-system/ui-audit.md): a document holding one layer of every kind,
// and the panel states the audit steps through (every side tab x every layer kind, every tool's bar, both docks).
namespace
{
   constexpr int kAuditKinds = tok::view2d_audit_kinds;   // 9 layer kinds and "nothing selected"
   const char* kAuditKindNames[kAuditKinds] = { "paint", "node", "3D node", "text", "shape", "fill", "adjust", "group", "masked", "none" };
   const char* kAuditTabNames[7] = { "Layers", "Layer", "Transform", "Document", "Render", "Effects", "Colour" };
   const char* const kAuditToolNames[] = { "Move", "Crop", "Hand", "Zoom", "Brush", "Eraser", "Fill", "Pick", "Marquee", "Lasso", "Wand",
                                               "Pen", "Node", "Shape", "Text", "Gradient", "Clone", "Heal", "Blur", "Sharpen", "Dodge", "Burn",
                                               "Sponge", "Median", "UndoBrush", "ColourReplace", "PaintMixer", "BgErase", "FloodErase",
                                               "SelBrush", "ObjectSel", "RedEye", "Blemish", "Patch", "Inpaint", "MeshWarp", "Perspective",
                                               "StylePick", "Measure", "ContentMove", "PatternStamp" };
   // One name per tool: a tool added without one fails here, not as a null name mid-audit.
   static_assert(sizeof(kAuditToolNames) / sizeof(kAuditToolNames[0]) == kToolCount, "name every tool for the audit");
   uint64_t sAuditDoc = 0;
   int sAuditIds[kAuditKinds - 1] = {};
   int sAuditState = -1;
   // The Layer tab's cards keep their rows in a settings window (GearCard): one state per window, each on a layer
   // that has that card, so every row in every window is walked and clicked like the rows in place.
   struct AuditGear { const char* slot; int kind; };
   const AuditGear kAuditGears[] = { { "layer", 0 }, { "relief", 0 }, { "fill", 5 }, { "text", 3 }, { "textlines", 3 },
                                     { "textpara", 3 }, { "textwarp", 3 }, { "parastyles", 3 }, { "charstyles", 3 },
                                     { "crop", 0 }, { "surface", 2 }, { "mask", 8 } };
   constexpr int kAuditGearCount = (int)(sizeof(kAuditGears) / sizeof(kAuditGears[0]));

   Scene2DNode* AuditDoc()
   {
      Scene2DNode* doc = FindDoc();
      if (doc != nullptr && sAuditDoc == sDocUid && doc->FindLayer(sAuditIds[0]) != nullptr)
         return doc;
      if (doc == nullptr)
         doc = MakeDoc(0.0f, 0.0f, "");
      if (doc == nullptr)
         return nullptr;
      sAuditDoc = sDocUid;
      doc->Doc().w = tok::view2d_audit_doc_w;
      doc->Doc().h = tok::view2d_audit_doc_h;
      doc->Commit();
      int* id = sAuditIds;
      sSel.clear();
      id[0] = doc->AddPaintLayer();
      {
         BrushEngine::Brush b;
         b.size = tok::view2d_audit_doc_size;
         b.color[0] = tok::view2d_color;
         if (doc->BeginPaint(id[0], 0, b, 200.0f, 200.0f, 1.0f))
         {
            doc->PaintTo(400.0f, 260.0f, 1.0f);
            doc->EndPaint();
         }
      }
      const uint64_t noise = [] { GraphNode* g = SpawnNode("Noise", "Source", 0.0f, 0.0f); return g != nullptr ? g->uid : 0; }();
      const uint64_t sphere = [] { GraphNode* g = SpawnNode("Sphere", "3D", 0.0f, 0.0f); return g != nullptr ? g->uid : 0; }();
      sSel.clear();
      id[1] = noise != 0 ? AddNodeLayer(doc, noise, nullptr) : 0;
      sSel.clear();
      id[2] = sphere != 0 ? AddNodeLayer(doc, sphere, nullptr) : 0;
      id[3] = doc->AddTextLayer("Audit", 480.0f, 270.0f, 300.0f);
      id[4] = doc->AddVectorLayer();
      doc->ImportSvg(id[4], "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200\" height=\"120\"><rect x=\"0\" y=\"0\" width=\"200\" height=\"120\" fill=\"#3366ff\"/></svg>");
      id[5] = doc->AddLayer(Kind::Fill, 0).id;
      id[6] = doc->AddLayer(Kind::Adjust, 0).id;
      id[7] = doc->GroupLayers({ doc->AddPaintLayer() });
      id[8] = doc->AddPaintLayer();
      doc->AddPixelMask(id[8]);
      if (Layer* f = doc->FindLayer(id[5]))
         f->opacity = tok::view2d_audit_doc_opacity;
      doc->Commit();
      sSel.clear();
      sNeedFit = true;
      return doc;
   }
}

#ifdef IMGUI_ENABLE_TEST_ENGINE
std::map<std::string, View2DMoreProbe>& View2DMoreProbes()
{
   static std::map<std::string, View2DMoreProbe> m;
   return m;
}
#endif

int View2DAuditStateCount()
{
   if (std::getenv("INFINITE_UIAUDIT_V2D_ALL_FX") != nullptr)
      return Scene2DNode::kAdjCount + (int)(sizeof(kNodeEffects) / sizeof(kNodeEffects[0])) + Scene2DNode::kFxCount;
   return 7 * kAuditKinds + kToolCount + 8 + kAuditGearCount;
}

// Puts the panel into state i and returns its name ("Effects / text", "tool Brush", "dock top"); empty past the end.
std::string View2DAuditState(int i)
{
   gView2DOpen = true;
   Scene2DNode* doc = AuditDoc();
   if (doc == nullptr || i < 0 || i >= View2DAuditStateCount())
      return std::string();
   sAuditState = i;
   sAuditFrozen = true;
   sSideOpen = true;
   sOp = Op();
   sRename = 0;
   if (std::getenv("INFINITE_UIAUDIT_V2D_ALL_FX") != nullptr)
   {
      gView2DDock = 0;
      sTool = kMove;
      constexpr int kNE = (int)(sizeof(kNodeEffects) / sizeof(kNodeEffects[0]));
      // Clean up any previous audit node effects and styles on the paint layer.
      if (Layer* p = doc->FindLayer(sAuditIds[0]))
      {
         for (const auto& ef : p->effects)
            if (ef.uid != 0)
               if (GraphNode* gn = FindNodeByUid(ef.uid))
                  RemoveNodeByIndex(gn->index);
         p->effects.clear();
         for (int t = 0; t < Scene2DNode::kFxCount; t++)
            p->fx[t].on = false;
      }
      // Each state opens its card's settings window: the card is a header, its rows live there.
      const std::string du = std::to_string(sDocUid);
      SettingsWindow::CloseAll();
      if (i < Scene2DNode::kAdjCount)
      {
         SettingsWindow::Toggle("v2dadj/" + du + "/" + std::to_string(sAuditIds[6]));
         sTab = 6;
         sSel = { sAuditIds[6] };
         if (Layer* a = doc->FindLayer(sAuditIds[6]))
         {
            a->visible = true;
            a->adjType = i;
            a->adjAmt = Scene2DNode::AdjDefault(i);
            a->adjP = Scene2DNode::AdjParamDefault(i);
         }
         doc->Commit();
         return std::string("adj ") + Scene2DNode::AdjName(i);
      }
      i -= Scene2DNode::kAdjCount;
      if (i < kNE)
      {
         sTab = 5;
         sSel = { sAuditIds[0] };
         AddNodeEffect(doc, sAuditIds[0], i);
         if (Layer* p = doc->FindLayer(sAuditIds[0]); p != nullptr && !p->effects.empty())
            SettingsWindow::Toggle("v2deff/" + du + "/" + std::to_string(p->id) + "/" + std::to_string(p->effects.back().uid));
         doc->Commit();
         return std::string("fx ") + kNodeEffects[i].label;
      }
      i -= kNE;
      sTab = 5;
      sSel = { sAuditIds[0] };
      if (Layer* p = doc->FindLayer(sAuditIds[0]))
      {
         p->fx[i].on = true;
         SettingsWindow::Toggle("v2dfx/" + du + "/" + std::to_string(p->id) + "/" + std::to_string(i));
      }
      doc->Commit();
      return std::string("style ") + Scene2DNode::FxName(i);
   }
   // The last states (relief, curves, marbling, liquify) dress the audit layers and the brush; every state starts
   // from them undressed so the earlier states read the same as before.
   static int sAuditAdjWas = -1;
   if (Layer* p = doc->FindLayer(sAuditIds[0]); p != nullptr && p->relief)
      p->relief = false, doc->Commit();
   if (Layer* a = doc->FindLayer(sAuditIds[6]); a != nullptr && sAuditAdjWas >= 0)
      a->adjType = sAuditAdjWas, sAuditAdjWas = -1, doc->Commit();
   if (BrushEngine::WarpMode(sBrush.mode))
      sBrush.mode = BrushEngine::kNormal;
   auto select = [&](int k) {
      sSel.clear();
      if (k < kAuditKinds - 1 && doc->FindLayer(sAuditIds[k]) != nullptr)
         sSel = { sAuditIds[k] };
   };
   SettingsWindow::CloseAll();   // each state opens only the window it is about
   if (i < 7 * kAuditKinds)
   {
      gView2DDock = 0;
      sTool = kMove;
      sTab = i / kAuditKinds;
      select(i % kAuditKinds);
      sSizeFor = sDocUid;   // synced, so the panel keeps the audit's numbers
      sSizeSeenW = doc->Doc().w;
      sSizeSeenH = doc->Doc().h;
      sImageW = doc->Doc().w / 2;   // Image size's Apply is live only off the document's own size
      sImageH = doc->Doc().h / 2;
      if (doc->Doc().guidesX.empty())
         doc->Doc().guidesX = { 240.0f };   // so Clear Guides has something to clear
      return std::string(kAuditTabNames[sTab]) + " / " + kAuditKindNames[i % kAuditKinds];
   }
   i -= 7 * kAuditKinds;
   if (i < kToolCount)
   {
      gView2DDock = 0;
      sTab = 0;
      select(i == kText ? 3 : i == kPen || i == kNode || i == kShape ? 4 : 0);
      sTool = i;
      if (i == kMarquee || i == kLasso)
         doc->SelectRect(240.0f, 160.0f, 720.0f, 400.0f, 0, 0.0f, false);   // the bar's Expand / Contract / Smooth / Border need one
      else if (doc->HasSelection())
         doc->Deselect();
      if (i == kSelBrush)
         sSelBrushEdges = true;   // Enhance shows only with Edges on
      if (i == kHand)
      {
         sZoom = 0.37f;   // off the fit, so the bar's Fit has a view to change
         sPan = ImVec2(0.0f, 0.0f);
      }
      return std::string("tool ") + kAuditToolNames[i];
   }
   i -= kToolCount;
   sTool = kMove;
   if (i >= 8)
   {
      const AuditGear& g = kAuditGears[i - 8];
      gView2DDock = 0;
      sTab = 1;
      select(g.kind);
      if (std::string(g.slot) == "mask")
         if (Layer* m = Active(doc))
            for (int id : sAuditIds)
               if (const Layer* n = doc->FindLayer(id); n != nullptr && n->uid != 0 && n->id != m->id)
               {
                  m->maskUid = n->uid;   // a node mask, so Show on Canvas and the node mask's rows are live
                  doc->Commit();
                  break;
               }
      SettingsWindow::Toggle("v2dlay/" + std::to_string(sDocUid) + "/" + g.slot);
      return std::string("gear ") + g.slot;
   }
   if (i == 3)
   {
      // A crop in progress: the tool state's Apply ends the crop before Cancel's turn, so Cancel gets its own state.
      gView2DDock = 0;
      sTab = 0;
      select(0);
      sTool = kCrop;
      sCropOn = true;
      sCrop[0] = 100.0f; sCrop[1] = 80.0f; sCrop[2] = 700.0f; sCrop[3] = 420.0f;
      return "crop open";
   }
   if (i == 2)
   {
      // Three layers picked: align and distribute come alive.
      gView2DDock = 0;
      sTab = 0;
      sSel.clear();
      // Uneven spacing on both axes, so distribute has gaps to even out.
      static const float kAt[3][2] = { { 160.0f, 120.0f }, { 260.0f, 220.0f }, { 760.0f, 420.0f } };
      for (int k = 0; k < 3; k++)
         if (Layer* l = doc->FindLayer(sAuditIds[k]))
         {
            l->x = kAt[k][0];
            l->y = kAt[k][1];
            sSel.push_back(sAuditIds[k]);
         }
      doc->Commit();
      return "three picked";
   }
   if (i >= 4)
   {
      gView2DDock = 0;
      if (i == 4 || i == 5)
      {
         // The Relief card (a paint layer with relief on) and the Curves graph (an adjustment set to Curves).
         sTab = 1;
         select(i == 4 ? 0 : 6);
         if (i == 4)
         {
            if (Layer* p = doc->FindLayer(sAuditIds[0]))
               p->relief = true;
            SettingsWindow::Toggle("v2dlay/" + std::to_string(sDocUid) + "/relief");
         }
         else if (Layer* a = doc->FindLayer(sAuditIds[6]))
         {
            sAuditAdjWas = a->adjType;
            a->adjType = Scene2DNode::kAdjCurves;
         }
         doc->Commit();
         return i == 4 ? "relief card" : "curves editor";
      }
      // The brush bar with a marbling comb (Mode + Tines) or a Liquify brush (its own Mode list).
      sTab = 0;
      select(0);
      sTool = kBrush;
      sBrush.mode = i == 6 ? BrushEngine::kComb : BrushEngine::kPinch;
      return i == 6 ? "brush marbling" : "brush liquify";
   }
   sTab = 1;
   select(0);
   gView2DDock = i == 0 ? 3 : 0;
   return i == 0 ? "dock top" : "dock bottom";
}

// The panel's own state that is not saved with the patch (tool, tab, selection, view, tool settings): a click that
// changes only this still did something.
std::string View2DAuditPanelState()
{
   char buf[900];
   const BrushEngine::Brush& b = sBrush;
   const BrushEngine::Brush& e = sEraser;
   std::string sel;
   for (int id : sSel)
      sel += std::to_string(id) + ",";
   snprintf(buf, sizeof buf,
            "tool %d tab %d side %d dock %d zoom %.4f pan %.1f %.1f fg %.3f %.3f %.3f bg %.3f %.3f %.3f fill %d tol %d cont %d all %d "
            "marq %d lasso %d feather %.2f selop %d surf %d skin %d mask %d auto %d img %d vid %d gizmo %d pick %d "
            "brush %d %.2f %.3f %.3f %.3f %.3f %.3f %.1f %.3f %.3f %d %d %d %d %d %d eraser %.2f %.3f %d %d %d %d %.3f %.3f %.3f %.1f "
            "retouch %.2f %.3f %.3f %.3f %d %d chip %d dialogs %d",
            sTool, sTab, sSideOpen, gView2DDock, sZoom, sPan.x, sPan.y, sFg[0], sFg[1], sFg[2], sBg[0], sBg[1], sBg[2], sFillKind, sTolerance,
            sContiguous, sAllLayers, sMarqueeShape, sLassoKind, sFeather, sSelOp, sSurfacePaint, sSkinSide, sEditMask, sAutoSelect,
            sImageFormat, sVideoFormat, sGizmoMode, PickModeNow(), b.tip, b.size, b.hardness, b.opacity, b.flow, b.spacing, b.jitter, b.angle,
            b.roundness, b.smoothing, b.pencil, b.pressureSize, b.pressureOpacity, b.mode, b.follow, b.lockAlpha, e.size, e.hardness, e.mode,
            e.pressureSize, e.pressureOpacity, e.follow, e.spacing, e.jitter, e.smoothing, e.angle, sRetouch.size, sRetouch.hardness,
            sRetouch.opacity, sRetouch.spacing, sRetouch.pressureSize, sRetouch.pressureOpacity, sBrushPreset, sAuditDialogs);
   Scene2DNode* doc = FindDoc();
   // The vector and text tools' "next item" settings, which the bar edits when nothing is picked.
   const Shape& v = sStyle;
   char tools[512];
   snprintf(tools, sizeof tools,
            " lockscale %d shape %d vec %d %.3f %.3f %.3f %.3f %d %.3f %.3f %.3f %.3f %.2f %d %d %d %.1f %.1f %d %.1f"
            " text %s %.1f %.2f %.1f %d %.3f %.3f %.3f %.3f",
            sLockScale, sShapeKind, v.fillOn, v.fillC[0], v.fillC[1], v.fillC[2], v.fillC[3], v.strokeOn, v.strokeC[0], v.strokeC[1],
            v.strokeC[2], v.strokeC[3], v.width, v.cap, v.join, v.align, v.dash, v.gap, v.op, v.radius, sFont.c_str(), sTextSize,
            sLeading, sTracking, sTextAlign, sTextC[0], sTextC[1], sTextC[2], sTextC[3]);
   // Tool switches and the vector style's popover fields (gradient fill, per-corner shape): the bar edits them too.
   const BrushEngine::Brush& r = sRetouch;
   char more[384];
   snprintf(more, sizeof more, " opts %d %d %d %d %d %d %d fillt %d %.1f %zu corn %.1f %.1f %.1f %.1f %d %d %d %d"
            " strk %d %d %d %.1f %.2f %.2f %.2f %.1f %.1f %d %d",
            sMarqueeCentre, sCloneAll, sObjSoft, sPatchClear, r.protectHue, r.sourceFlipX, r.sourceFlipY, v.fillType, v.fillAngle,
            v.fillStops.size(), v.cornerR[0], v.cornerR[1], v.cornerR[2], v.cornerR[3], v.cornerType[0], v.cornerType[1], v.cornerType[2],
            v.cornerType[3], v.arrowS, v.arrowE, v.balanced ? 1 : 0, v.arrowSize, v.taperS, v.taperE, v.pressMin, v.miter, v.dashPhase, v.behind ? 1 : 0, v.scaleStroke ? 1 : 0);
   return std::string(buf) + tools + more + " grev " + std::to_string(sGradReverse ? 1 : 0) + " sbr " + std::to_string(sSelBrushSub ? 1 : 0) +
          std::to_string(sSelBrushSoft ? 1 : 0) + std::to_string(r.lockAlpha ? 1 : 0) + std::to_string(sPatchSrc ? 1 : 0) +
          std::to_string(sMeshNearest ? 1 : 0) + std::to_string(sSelBrushEdges ? 1 : 0) + std::to_string(sSelBrushEnhance ? 1 : 0) +
          " print " + std::to_string(sImagePrint ? 1 : 0) + " live " + std::to_string(sLiveDlg) + " sel " + sel + (doc != nullptr ? " qm " + std::to_string(doc->quickMask) : std::string());
}

// The document survives its own save text: written, read back into a fresh node, written again, identical.
std::string View2DAuditRoundTrip()
{
   Scene2DNode* doc = FindDoc();
   if (doc == nullptr)
      return "no document";
   const std::string a = doc->DocText();
   Scene2DNode copy;
   copy.SetDocText(a);
   const std::string b = copy.DocText();
   if (a == b)
      return std::string();
   size_t i = 0;
   while (i < a.size() && i < b.size() && a[i] == b[i])
      i++;
   const size_t from = i > 24 ? i - 24 : 0;
   std::string q = a.substr(from, 56) + " -> " + b.substr(from, 56);
   for (char& c : q)
      if (c == '\n' || c == '\t')
         c = ' ';
   return q;
}

// A hash of the composited picture (cooked now), for "the control changed the render".
uint64_t View2DAuditRenderHash()
{
   Scene2DNode* doc = FindDoc();
   if (doc == nullptr)
      return 0;
   static int frame = 5000000;
   doc->CookIfNeeded(++frame);
   std::vector<uint8_t> px;
   int w = 0, h = 0;
   if (!doc->ReadOutput(px, w, h))
      return 0;
   uint64_t hsh = 1469598103934665603ull;
   for (size_t k = 0; k < px.size(); k += 7)
      hsh = (hsh ^ px[k]) * 1099511628211ull;
   return hsh ^ ((uint64_t)w << 32) ^ (uint64_t)h;
}

// Values a typed number must never leave in the document (opacity past 1, a negative size, NaN): empty when all hold.
std::string View2DAuditRanges()
{
   Scene2DNode* doc = FindDoc();
   if (doc == nullptr)
      return std::string();
   char buf[160];
   for (const Layer& l : doc->Layers())
   {
      auto bad = [&](const char* what, float v, float lo, float hi) {
         if (!(v >= lo && v <= hi))
         {
            snprintf(buf, sizeof buf, "layer %d %s = %s (%s..%s)", l.id, what, UiFmt::G(v).c, UiFmt::G(lo).c, UiFmt::G(hi).c);
            return true;
         }
         return false;
      };
      if (bad("opacity", l.opacity, 0, 1) || bad("fill", l.fill, 0, 1) || bad("x", l.x, -1e6f, 1e6f) || bad("y", l.y, -1e6f, 1e6f) ||
          bad("scale x", l.sx, -1e4f, 1e4f) || bad("scale y", l.sy, -1e4f, 1e4f) || bad("angle", l.angle, -1e6f, 1e6f) ||
          bad("mask density", l.maskDensity, 0, 1) || bad("vector mask density", l.vmaskDensity, 0, 1))
         return buf;
      for (int f = 0; f < Scene2DNode::kFxCount; f++)
         if (bad("fx opacity", l.fx[f].c[3], 0, 1) || bad("fx size", l.fx[f].size, 0, 1e4f) || bad("fx spread", l.fx[f].spread, 0, 1))
            return buf;
   }
   const auto& d = doc->Doc();
   if (d.w < 1 || d.h < 1 || d.w > tok::view2d_view2_d_audit_ranges_limit || d.h > tok::view2d_view2_d_audit_ranges_limit)
   {
      snprintf(buf, sizeof buf, "document %d x %d", d.w, d.h);
      return buf;
   }
   for (const BrushEngine::Brush* b : { &sBrush, &sEraser })
      if (!(b->size >= 1.0f && b->size <= tok::view2d_view2_d_audit_ranges_limit_sm) || !(b->hardness >= 0 && b->hardness <= 1) || !(b->opacity >= 0 && b->opacity <= 1) ||
          !(b->flow >= 0 && b->flow <= 1))
      {
         snprintf(buf, sizeof buf, "brush size %s hardness %s opacity %s flow %s", UiFmt::G(b->size).c, UiFmt::G(b->hardness).c, UiFmt::G(b->opacity).c, UiFmt::G(b->flow).c);
         return buf;
      }
   return std::string();
}

// Puts the panel back as the current state had it (a poke may have changed the tool, tab or selection).
void View2DAuditEnd() { sAuditState = -1; sAuditFrozen = false; }

void View2DAuditRestore()
{
   if (sAuditState >= 0)
      View2DAuditState(sAuditState);
}

// ---- journeys (src/app/selftest/Journeys.cpp, internal/plans/ui-system/journey-tests.md)
// Setup lines build the start state directly (not the journey's subject); queries read the result as plain text.

namespace
{
   std::map<std::string, int> sJourneyNames;   // setup layer name -> id

   int JourneyLayer(Scene2DNode* doc, const std::string& name)
   {
      auto it = sJourneyNames.find(name);
      return it != sJourneyNames.end() && doc->FindLayer(it->second) != nullptr ? it->second : 0;
   }

   const char* KindName(Kind k)
   {
      static const char* const kNames[Scene2DNode::kKindCount] = { "node", "fill", "group", "paint", "vector", "text", "adjust" };
      return kNames[(int)k];
   }

   std::string Fmt3(const float* c)
   {
      char b[64];
      std::snprintf(b, sizeof b, "%s %s %s", UiFmt::F2(c[0]).c, UiFmt::F2(c[1]).c, UiFmt::F2(c[2]).c);
      return b;
   }
}

// One setup line: "doc W H", "layer paint|text|vector NAME", "fill r g b" (the active paint layer, whole),
// "fg r g b", "bg r g b", "active NAME", "tool NAME", "select x0 y0 x1 y1", "swatches rrggbb ...", "norecent".
bool View2DJourneySetup(const std::string& line, std::string* err)
{
   std::istringstream in(line);
   std::string cmd;
   in >> cmd;
   InitBrushes();
   gView2DOpen = true;
   sSideOpen = true;
   if (cmd == "doc")
   {
      int w = tok::view2d_audit_doc_w, h = tok::view2d_audit_doc_h;
      in >> w >> h;
      sJourneyNames.clear();
      Scene2DNode* doc = MakeDoc(0.0f, 0.0f, "");
      if (doc == nullptr)
         return *err = "no document", false;
      doc->Doc().w = w;
      doc->Doc().h = h;
      doc->Commit();
      sTool = kMove;
      sTab = 0;
      gView2DDock = 0;
      gPianoRollOpen = false;   // a journey that opened it must not take the next journey's keys
      sEditMask = sEditFxMask = false;        // a journey that added a mask left mask editing on; the next one paints the layer
      sTextEdit = 0;
      return true;
   }
   Scene2DNode* doc = FindDoc();
   if (doc == nullptr)
      return *err = "setup needs \"doc\" first", false;
   if (cmd == "layer")
   {
      std::string kind, name;
      in >> kind >> name;
      const Layer* a = Active(doc);
      const int above = a != nullptr ? a->id : 0;
      int id = 0;
      if (kind == "paint") id = doc->AddPaintLayer(above);
      else if (kind == "vector") id = doc->AddVectorLayer(above);
      else if (kind == "text") id = doc->AddTextLayer(name.empty() ? "Text" : name, doc->Doc().w * 0.5f, doc->Doc().h * 0.5f, 0.0f, above);
      else return *err = "layer kind " + kind, false;
      if (Layer* l = doc->FindLayer(id))
         l->name = name;
      sJourneyNames[name] = id;
      doc->Commit();
      SelectOnly(id);
      return true;
   }
   if (cmd == "fill")
   {
      float c[3] = { 0, 0, 0 };
      in >> c[0] >> c[1] >> c[2];
      const Layer* a = Active(doc);
      if (a == nullptr || !doc->FillPixels(a->id, c, 1.0f))
         return *err = "fill needs an active paint layer", false;
      doc->Commit();
      return true;
   }
   if (cmd == "rect")   // rect x0 y0 x1 y1 r g b: paint a box on the active paint layer
   {
      float r[4], c[3];
      in >> r[0] >> r[1] >> r[2] >> r[3] >> c[0] >> c[1] >> c[2];
      const Layer* a = Active(doc);
      doc->SelectRect(r[0], r[1], r[2], r[3], Scene2DNode::kSelNew, 0, false);
      const bool ok = a != nullptr && doc->FillPixels(a->id, c, 1.0f);
      doc->Deselect();
      if (!ok)
         return *err = "rect needs an active paint layer", false;
      doc->Commit();
      return true;
   }
   if (cmd == "shape")   // shape x0 y0 x1 y1 r g b: a filled rectangle item on the active vector layer
   {
      Scene2DNode::Shape s;
      s.type = Scene2DNode::Shape::kRect;
      in >> s.x0 >> s.y0 >> s.x1 >> s.y1 >> s.fillC[0] >> s.fillC[1] >> s.fillC[2];
      Layer* a = Active(doc);
      if (a == nullptr || a->kind != Kind::Vector)
         return *err = "shape needs an active vector layer", false;
      a->shapes.push_back(s);
      doc->Commit();
      return true;
   }
   if (cmd == "image")   // image NAME path: an Image Source node as a layer
   {
      std::string name, path;
      in >> name >> path;
      GraphNode* img = SpawnNode("Image Source", "Source", -800.0f, 0.0f);
      auto* src = img != nullptr ? dynamic_cast<ImageSourceNode*>(img->node.get()) : nullptr;
      if (src == nullptr)
         return *err = "no Image Source", false;
      if (const char* dir = getenv("INFINITE_JOURNEYS"); dir != nullptr && !std::filesystem::exists(path))
         path = (std::filesystem::path(dir).parent_path() / path).string();   // fixtures/.. beside the areas
      src->Load(path);
      const Layer* a = Active(doc);
      Layer& l = doc->AddLayer(Kind::Node, img->uid, a != nullptr ? a->id : 0);
      l.name = name;
      l.fit = Scene2DNode::kFitStretch;
      const int id = l.id;
      sJourneyNames[name] = id;
      doc->Commit();
      SelectOnly(id);
      return true;
   }
   if (cmd == "group")   // group NAME A B ..: the named layers in one group
   {
      std::string name, m;
      in >> name;
      std::vector<int> ids;
      while (in >> m)
         if (const int id = JourneyLayer(doc, m))
            ids.push_back(id);
      const int g = doc->GroupLayers(ids);
      if (g == 0)
         return *err = "group failed", false;
      if (Layer* l = doc->FindLayer(g))
         l->name = name;
      sJourneyNames[name] = g;
      doc->Commit();
      SelectOnly(g);
      return true;
   }
   if (cmd == "textstyle")   // textstyle SIZE r g b: the active text layer's size and colour
   {
      float size = 0, c[3];
      in >> size >> c[0] >> c[1] >> c[2];
      Layer* a = Active(doc);
      if (a == nullptr || a->kind != Kind::Text)
         return *err = "textstyle needs an active text layer", false;
      a->fontSize = size;
      std::copy(c, c + 3, a->textC);
      doc->Commit();
      return true;
   }
   if (cmd == "deselect")
   {
      doc->Deselect();
      return true;
   }
   if (cmd == "fg" || cmd == "bg")
   {
      float* c = cmd == "fg" ? sFg : sBg;
      in >> c[0] >> c[1] >> c[2];
      return true;
   }
   if (cmd == "active")
   {
      std::string name;
      in >> name;
      const int id = JourneyLayer(doc, name);
      if (id == 0)
         return *err = "no layer " + name, false;
      SelectOnly(id);
      return true;
   }
   if (cmd == "tool")
   {
      std::string name;
      in >> name;
      for (int i = 0; i < kToolCount; i++)
         if (name == kAuditToolNames[i])
            return sTool = i, true;
      return *err = "no tool " + name, false;
   }
   if (cmd == "select")
   {
      float r[4];
      in >> r[0] >> r[1] >> r[2] >> r[3];
      doc->SelectRect(r[0], r[1], r[2], r[3], Scene2DNode::kSelNew, 0, false);
      return true;
   }
   if (cmd == "swatches")
   {
      std::vector<Rgb> list;
      std::string hex;
      while (in >> hex)
      {
         unsigned v = 0;
         std::sscanf(hex.c_str(), "%6x", &v);
         Rgb c;
         c.c[0] = ((v >> 16) & 255) / 255.0f, c.c[1] = ((v >> 8) & 255) / 255.0f, c.c[2] = (v & 255) / 255.0f;
         list.push_back(c);
      }
      SetSwatches(list);
      return true;
   }
   if (cmd == "norecent")
   {
      sRecentCols.clear();
      return true;
   }
   return *err = "unknown setup " + cmd, false;
}

// A fact about the panel now, as text: "tool", "layers", "active.kind", "active.name", "selection", "fg",
// "px X Y" (the picture), "layerpx NAME X Y" (that paint layer alone), "shape.fill" (the active vector layer's top
// item), "rasterask" (the Rasterize? chip is up), "open.pianoroll", "open.view2d".
std::string View2DJourneyQuery(const std::string& q)
{
   std::istringstream in(q);
   std::string what;
   in >> what;
   Scene2DNode* doc = FindDoc();
   if (what == "tool") return kAuditToolNames[std::clamp(sTool, 0, kToolCount - 1)];
   if (what == "open.pianoroll") return gPianoRollOpen ? "1" : "0";
   if (what == "open.view2d") return gView2DOpen ? "1" : "0";
   if (what == "fg") return Fmt3(sFg);
   if (doc == nullptr) return "no document";
   const Layer* a = Active(doc);
   if (what == "layers") return std::to_string(doc->Layers().size());
   if (what == "active.kind") return a != nullptr ? KindName(a->kind) : "none";
   if (what == "active.name") return a != nullptr ? a->name : "none";
   if (what == "selection") return doc->HasSelection() ? "1" : "0";
   if (what == "rasterask") return sRasterAsk != 0 ? "1" : "0";
   if (what == "kind")   // kind NAME: that layer's kind, "gone" when it no longer exists
   {
      std::string name;
      in >> name;
      const int id = JourneyLayer(doc, name);
      const Layer* l = id != 0 ? doc->FindLayer(id) : nullptr;
      return l != nullptr ? KindName(l->kind) : "gone";
   }
   if (what == "ink")   // ink NAME X Y: 1 when that layer draws a pixel there (the target rule's test)
   {
      std::string name;
      float x = 0, y = 0;
      in >> name >> x >> y;
      const Layer* l = doc->FindLayer(JourneyLayer(doc, name));
      if (l == nullptr)
         return "gone";
      if (LayerInk(doc, l->id) == nullptr)
         return "nopx";
      float lo[2] = { x, y }, hi[2] = { x, y };
      return InkIn(doc, *l, lo, hi) ? "1" : "0";
   }
   if (what == "inkbox")   // inkbox NAME: x0 y0 x1 y1 of that layer's own ink, document px
   {
      std::string name;
      in >> name;
      const Layer* l = doc->FindLayer(JourneyLayer(doc, name));
      const std::vector<uint8_t>* px = l != nullptr ? LayerInk(doc, l->id) : nullptr;
      if (px == nullptr)
         return "none";
      const int w = doc->Doc().w, h = doc->Doc().h;
      int x0 = w, y0 = h, x1 = -1, y1 = -1;
      for (int y = 0; y < h; y++)
         for (int x = 0; x < w; x++)
            if ((*px)[((size_t)y * w + x) * 4 + 3] > 8)
               x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
      if (x1 < 0)
         return "none";
      char b[64];
      std::snprintf(b, sizeof b, "%d %d %d %d", x0, y0, x1 + 1, y1 + 1);
      return b;
   }
   if (what == "warp.box")   // the mesh grid's bounds: x0 y0 x1 y1, document px
   {
      if (sMeshId == 0)
         return "none";
      float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
      for (int k = 0; k < sMeshG.Count(); k++)
      {
         lo[0] = std::min(lo[0], sMeshG.pts[k * 2]), lo[1] = std::min(lo[1], sMeshG.pts[k * 2 + 1]);
         hi[0] = std::max(hi[0], sMeshG.pts[k * 2]), hi[1] = std::max(hi[1], sMeshG.pts[k * 2 + 1]);
      }
      char b[96];
      std::snprintf(b, sizeof b, "%s %s %s %s", UiFmt::F0(lo[0]).c, UiFmt::F0(lo[1]).c, UiFmt::F0(hi[0]).c, UiFmt::F0(hi[1]).c);
      return b;
   }
   if (what == "shape.fill.at")   // shape.fill.at NAME: that vector layer's top item fill
   {
      std::string name;
      in >> name;
      const Layer* l = doc->FindLayer(JourneyLayer(doc, name));
      return l != nullptr && !l->shapes.empty() ? Fmt3(l->shapes.back().fillC) : "none";
   }
   if (what == "text.colour")
   {
      std::string name;
      in >> name;
      const Layer* l = doc->FindLayer(JourneyLayer(doc, name));
      return l != nullptr && l->kind == Kind::Text ? Fmt3(l->textC) : "none";
   }
   if (what == "shape.fill") return a != nullptr && a->kind == Kind::Vector && !a->shapes.empty() ? Fmt3(a->shapes.back().fillC) : "none";
   if (what == "px" || what == "layerpx" || what == "activepx")
   {
      int layer = what == "activepx" && a != nullptr ? a->id : 0;
      if (what == "layerpx")
      {
         std::string name;
         in >> name;
         layer = JourneyLayer(doc, name);
         if (layer == 0)
            return "no layer " + name;
      }
      float x = 0, y = 0, rgb[3] = { 0, 0, 0 };
      in >> x >> y;
      doc->CookIfNeeded(ImGui::GetFrameCount() + 9000000);
      if (!doc->Pick(x, y, rgb, 1, layer))
         return "none";
      return Fmt3(rgb);
   }
   return "unknown query " + what;
}

// A document point on screen (the view as last drawn).
bool View2DJourneyToScreen(float x, float y, ImVec2* out)
{
   Scene2DNode* doc = FindDoc();
   if (doc == nullptr || sViewMx.x <= sViewMn.x)
      return false;
   *out = ToScreen(doc, x, y);
   return true;
}
#endif

void View2DAddNode(GraphNode& gn)
{
   // MakeDoc can move gNodes, so read what's needed from gn first.
   const uint64_t uid = gn.uid;
   Scene2DNode* doc = EnsureDoc(gn);
   if (doc == nullptr)
      return;
   GraphNode* added = FindNodeByUid(uid);
   if (added == nullptr || WouldCreateDocCycle(doc, added->node.get()))
   {
      Notices::Post(Notices::Level::Warning, "view2d.cycle", T("Can't add to 2D View"),
                    T("That node already reads from this 2D Document (would create a feedback loop)."));
      return;
   }
   PushUndoCheckpoint("Add to 2D View");
   gView2DOpen = true;
   Layer& l = NewLayerAt(doc, Kind::Node, uid);
   l.is3d = Is3DNode(added->node.get());
   if (l.is3d)
      doc->Commit();
   SelectOnly(l.id);
}

// The brush follows modulators through the open document: registered, not drawn (the tool bar is where it shows).
static void RegisterBrushParams(const GraphNode& gn)
{
   if (gn.uid != sDocUid)
      return;
   const bool was = gParamRegisterOnly;
   gParamRegisterOnly = true;
   ModSlider("Brush size", &sBrush.size, params::view2d::size_lo, params::view2d::size_hi, "%.0f", kParamWidth, false, 0.0f, nullptr, nullptr, kBrushSizeParam);
   ModSlider("Brush opacity", &sBrush.opacity, params::view2d::opacity_lo, params::view2d::opacity_hi, "%.2f", kParamWidth, false, 0.0f, nullptr, nullptr, kBrushOpacityParam);
   ModSlider("Brush flow", &sBrush.flow, params::view2d::flow_2_lo, params::view2d::flow_2_hi, "%.2f", kParamWidth, false, 0.0f, nullptr, nullptr, kBrushFlowParam);
   ModSlider("Brush hue", &sBrushHue, params::view2d::brush_hue_lo, params::view2d::brush_hue_hi, "%.0f", kParamWidth, false, 0.0f, nullptr, nullptr, kBrushHueParam);
   gParamRegisterOnly = was;
}

// Bound layer numbers are this node's params after Drive D: one slider each on the card, so the pin takes a cable.
static void DrawScene2DSlots(Scene2DNode* doc)
{
   const std::vector<Scene2DNode::ModSlot> slots = doc->Doc().slots;   // a slider may commit, which rewrites the list
   for (const Scene2DNode::ModSlot& m : slots)
   {
      Layer* l = doc->FindLayer(m.layer);
      float* v = l != nullptr ? Scene2DNode::LayerFieldPtr(*l, m.field) : nullptr;
      if (v == nullptr)
         continue;
      float lo = 0.0f, hi = 1.0f;
      doc->LayerFieldRange(*l, m.field, lo, hi);
      const std::string name = LayerName(*l) + " " + T(Scene2DNode::LayerFieldName(m.field));
      const std::string label = name + "##v2dslot" + std::to_string(m.slot);
      ModSlider(label.c_str(), v, lo, hi, "%.2f", kParamWidth, false, 0.0f, nullptr, nullptr, m.slot, name.c_str());
   }
}

void DrawScene2DBody(GraphNode& gn)
{
   auto* doc = dynamic_cast<Scene2DNode*>(gn.node.get());
   if (doc == nullptr)
      return;
   ImGui::TextDisabled(T("%d x %d, %d layers"), doc->Doc().w, doc->Doc().h, (int)doc->Layers().size());
   if (ActionButton::Draw(L("Open in 2D View"), ImVec2(tok::view2d_open_in_d_view_x, 0)))
   {
      sDocUid = gn.uid;
      sSel.clear();
      sNeedFit = true;
      gView2DOpen = true;
   }
   // Drive A..D: adjustment layers follow these, so a modulator animates what is inside a layer.
   static const char* kLabels[Scene2DNode::kDrives] = { "Drive A", "Drive B", "Drive C", "Drive D" };
   for (int i = 0; i < Scene2DNode::kDrives; i++)
      ModSlider(kLabels[i], &doc->drive[i], 0.0f, 1.0f, "%.2f");
   RegisterBrushParams(gn);
   DrawScene2DSlots(doc);
}

// A 2D-View-only document never draws a card, so nothing would register its params: register them here without
// drawing, so a modulator bound in the 2D View keeps driving the layer.
void RegisterScene2DParams(GraphNode& gn)
{
   auto* doc = dynamic_cast<Scene2DNode*>(gn.node.get());
   if (doc == nullptr)
      return;
   BeginNodeParams(gn.index);
   const bool was = gParamRegisterOnly;
   gParamRegisterOnly = true;
   static const char* kLabels[Scene2DNode::kDrives] = { "Drive A", "Drive B", "Drive C", "Drive D" };
   for (int i = 0; i < Scene2DNode::kDrives; i++)
      ModSlider(kLabels[i], &doc->drive[i], 0.0f, 1.0f, "%.2f");
   RegisterBrushParams(gn);
   DrawScene2DSlots(doc);
   gParamRegisterOnly = was;
   EndNodeParams();
}

void SetViewDock(int which, int dock)
{
   int& mine = which == 2 ? gView2DDock : gView3DDock;
   int& back = which == 2 ? gView2DDockBack : gView3DDockBack;
   int& other = which == 2 ? gView3DDock : gView2DDock;
   const int otherBack = which == 2 ? gView3DDockBack : gView2DDockBack;
   dock = std::clamp(dock, 0, 4);
   if (dock == 4)
   {
      if (mine != 4)
         back = mine;
      if (other == 4)
         other = otherBack == 4 ? 0 : otherBack;   // one view fills at a time; the last one set wins
   }
   mine = dock;
}

const char* ViewDockFillTip() { return Sc(T("Fill the window (Ctrl+Shift+F)")); }

void ViewDockToggleFill(int which)
{
   const int mine = which == 2 ? gView2DDock : gView3DDock;
   const int back = which == 2 ? gView2DDockBack : gView3DDockBack;
   SetViewDock(which, mine == 4 ? (back == 4 ? 0 : back) : 4);
}

void DrawViewDockMenuItems(int which)
{
   static const char* kDocks[] = { I18N_KEY("Bottom"), I18N_KEY("Right"), I18N_KEY("Left"), I18N_KEY("Top"), I18N_KEY("Fill") };
   const int mine = which == 2 ? gView2DDock : gView3DDock;
   for (int i = 0; i < 5; i++)
      if (MenuParts::Item(T(kDocks[i]), i == 4 ? Keymap::Text(Keymap::Act::V2FillWindow) : nullptr, mine == i) && mine != i)
         SetViewDock(which, i);
}

void DrawViewDocked(const char* id, const ImVec2& size, int dock, float& height, float& width, const char* gripId,
                    const char* cardId, ImVec2& rectMin, ImVec2& rectMax, void (*drawPanel)())
{
   const float kGrip = PanelFrame::kGap;
   const bool fill = dock == 4;                    // no seam: nothing to resize against
   const bool vertical = dock == 1 || dock == 2;   // the seam is a column
   const bool gripFirst = dock == 0 || dock == 1;  // the canvas is above or to the left
   // Fill sits over the canvas row, which still cooks beneath it: back the whole rect with the opaque panel fill so
   // no node, cable or pin shows through the toolbar band or the gap around the card.
   if (fill)
   {
      const CategoryColors::UiTheme& th = CategoryColors::CurrentUiTheme();
      ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(th.panelBg.r, th.panelBg.g, th.panelBg.b, 1.0f));
   }
   ImGui::BeginChild(id, size, false);
   if (fill)
      ImGui::PopStyleColor();
   rectMin = ImGui::GetWindowPos();
   rectMax = ImVec2(rectMin.x + ImGui::GetWindowSize().x, rectMin.y + ImGui::GetWindowSize().y);
   const ImVec2 inner = Ui::Avail();
   auto grip = [&]()
   {
      UiInteract::Hit(gripId, vertical ? ImVec2(kGrip, std::max(1.0f, inner.y)) : ImVec2(std::max(1.0f, inner.x), kGrip));
      DrawPanelSeam(vertical, gripFirst);
      if (ImGui::IsItemHovered() || ImGui::IsItemActive())
         ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
      if (ImGui::IsItemActive())
      {
         const ImVec2 d = ImGui::GetIO().MouseDelta;
         switch (dock)
         {
            case 0: height -= d.y; break;
            case 1: width -= d.x; break;
            case 2: width += d.x; break;
            default: height += d.y; break;
         }
         height = std::max(tok::dock_view_min_h, height);
         width = std::max(tok::dock_view_min_w, width);
      }
   };
   if (gripFirst && !fill)
   {
      grip();
      if (vertical)
         FormParts::Inline();
   }
   const ImVec2 gap = ImGui::GetStyle().ItemSpacing;
   const ImVec2 cardSize = fill ? ImVec2(std::max(1.0f, inner.x), std::max(1.0f, inner.y))
                         : vertical ? ImVec2(std::max(1.0f, inner.x - kGrip - gap.x), std::max(1.0f, inner.y))
                                    : ImVec2(std::max(1.0f, inner.x), std::max(1.0f, inner.y - kGrip - gap.y));
   PanelFrame::Insets in;
   switch (dock)   // the seam side needs no inset of its own
   {
      case 0: in.t = 0.0f; break;
      case 1: in.l = 0.0f; break;
      case 2: in.r = 0.0f; break;
      case 3: in.b = 0.0f; break;
      default: break;
   }
   PushDockedPanelStyle(/*isChild=*/true);   // opaque card fill, as every other docked panel
   PanelFrame::BeginCard(cardId, cardSize, in);
   PopDockedPanelStyle();
   drawPanel();
   PanelFrame::EndCard();
   if (!gripFirst && !fill)
   {
      if (vertical)
         FormParts::Inline();
      grip();
   }
   EndChildSafe();
}

void DrawView2DDocked(const char* id, const ImVec2& size)
{
   gView2DClaimedKeys = false;
   DrawViewDocked(id, size, gView2DDock, gView2DHeight, gView2DWidth, "##view2dgrip", "##view2dcontent", gView2DRectMin,
                  gView2DRectMax, [] { DrawPanel(); });
}

} // namespace app

namespace app
{
// INFINITE_AB2D=<dir>: the Affinity A/B (tools/re-survey/affinity_probe.py). Reads <dir>/photo.png, runs each
// operation through the panel's own actions on a fresh document holding the photo as an image layer, and writes
// <dir>/inf_<op>.png. Coordinates and settings match the Affinity side (affinity_probe.py OPS). Returns failures.
int View2DAffinityAb(const char* dir)
{
   namespace fs = std::filesystem;
   const std::string photo = std::string(dir) + "/photo.png";
   int fails = 0, frame = 7000000;
   InitBrushes();   // the panel does this on its first draw, which the A/B never reaches
   struct AbOp { const char* name; std::function<bool(Scene2DNode*, int)> run; };
   auto stroke = [&](Scene2DNode* doc, int tool, ImVec2 a, ImVec2 b, float size, float hard,
                     std::function<void(BrushEngine::Brush&)> setup = nullptr) {
      sTool = tool;
      BrushEngine::Brush& br = ToolBrush();
      br.mode = tool == kBrush ? 0 : br.mode;
      br.lockAlpha = false;
      br.spongeMode = 0;
      br.sourceBlend = 0;
      if (setup)
         setup(br);
      br.size = size;
      br.hardness = hard;
      br.opacity = br.flow = 1.0f;
      br.pressureSize = br.pressureOpacity = false;
      sHaveLast = false;
      BeginStroke(doc, a, false);
      if (!doc->Painting())
         return false;
      for (int i = 1; i <= 64; i++)
         doc->PaintTo(a.x + (b.x - a.x) * i / 64.0f, a.y + (b.y - a.y) * i / 64.0f, 1.0f);
      EndStroke(doc);
      return true;
   };
   const float kRed[3] = { 1.0f, 0.0f, 0.0f };
   const ImVec2 kBhA(330, 520), kBhB(480, 520);   // behaviour strokes: across the green slope
   auto shape = [&](Scene2DNode* doc, int type, float x0, float y0, float x1, float y1, const float* fill, bool line, float opacity,
                    int blend) {
      const Layer* a = Active(doc);
      const int id = doc->AddVectorLayer(a != nullptr ? a->id : 0);
      Layer* l = doc->FindLayer(id);
      if (l == nullptr)
         return false;
      Shape sh;
      sh.type = type;
      sh.x0 = x0, sh.y0 = y0, sh.x1 = x1, sh.y1 = y1;
      sh.fillOn = true;
      std::copy(fill, fill + 3, sh.fillC);
      sh.fillC[3] = 1.0f;
      sh.strokeOn = line;
      const float blue[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
      std::copy(blue, blue + 4, sh.strokeC);
      sh.width = 8.0f;
      l->shapes.push_back(sh);
      l->opacity = opacity;
      l->blend = blend;
      doc->Commit();
      SelectOnly(id);
      return true;
   };
   auto adjust = [&](Scene2DNode* doc, int type, std::vector<float> p, float amt = -1e9f) {
      AddAdjust(doc, type);
      Layer* a = Active(doc);
      if (a == nullptr || a->kind != Kind::Adjust)
         return false;
      if (!p.empty())
         a->adjP = std::move(p);
      if (amt > -1e8f)
         a->adjAmt = a->adjTo = amt;
      doc->Commit();
      return true;
   };
   const float kOrange[3] = { 1.0f, 128.0f / 255.0f, 64.0f / 255.0f };
   const std::vector<AbOp> ops = {
      { "rasterize", [&](Scene2DNode* d, int) { return EnsurePixels(d); } },
      { "delete_rect", [&](Scene2DNode* d, int) { d->SelectRect(100, 200, 250, 320, Scene2DNode::kSelNew, 0, false); return ClearOrFill(d, 0); } },
      { "delete_ellipse", [&](Scene2DNode* d, int) { d->SelectRect(150, 450, 350, 590, Scene2DNode::kSelNew, 0, true); return ClearOrFill(d, 0); } },
      { "copy_rect", [&](Scene2DNode* d, int src) {
           d->SelectRect(100, 200, 250, 320, Scene2DNode::kSelNew, 0, false);
           sPending.what = Pending::Duplicate;
           RunPending(d);
           const Layer* a = Active(d);
           if (a == nullptr || a->id == src)
              return false;
           for (Layer& l : d->Layers())
              if (l.id != a->id)
                 l.visible = false;
           d->Commit();
           return true; } },
      { "cut_rect", [&](Scene2DNode* d, int) {
           d->SelectRect(100, 200, 250, 320, Scene2DNode::kSelNew, 0, false);
           if (!SelectionActsOnPixels(d))
              return false;
           const int nid = SelectionToLayer(d, true);
           if (Layer* n = d->FindLayer(nid))
              n->visible = false;
           d->Commit();
           return nid != 0; } },
      { "wand_delete", [&](Scene2DNode* d, int) {
           EnsurePixels(d);   // the wand reads the active layer
           const Layer* a = Active(d);
           d->SelectWand(300, 100, 51, true, Scene2DNode::kSelNew, false, a != nullptr ? a->id : 0);
           return d->HasSelection() && ClearOrFill(d, 0); } },
      { "eraser", [&](Scene2DNode* d, int) { return stroke(d, kEraser, ImVec2(60, 600), ImVec2(450, 560), 40.0f, 1.0f); } },
      { "blur_brush", [&](Scene2DNode* d, int) { return stroke(d, kBlur, ImVec2(120, 640), ImVec2(420, 640), 80.0f, 0.5f); } },
      { "heal", [&](Scene2DNode* d, int) {
           sHaveCloneSrc = true;
           sCloneSrc = ImVec2(300, 380);
           sCloneOffsetSet = false;
           return stroke(d, kHeal, ImVec2(240, 380), ImVec2(241, 380), 50.0f, 0.5f); } },
      { "fill_rect", [&](Scene2DNode* d, int) {
           std::copy(kRed, kRed + 3, sFg);
           d->SelectRect(100, 200, 250, 320, Scene2DNode::kSelNew, 0, false);
           return ClearOrFill(d, 1); } },
      { "bucket", [&](Scene2DNode* d, int) {
           std::copy(kRed, kRed + 3, sFg);
           sTolerance = 51;
           sContiguous = true;
           sAllLayers = false;
           EnsurePixels(d);
           FillAt(d, ImVec2(300, 100));
           return true; } },
      { "adj_white_balance", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjWhiteBalance, { 0.5f, 0.25f }); } },
      { "adj_split_toning", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjSplitToning, { 30.0f, 0.6f, 210.0f, 0.5f, 0.4f }); } },
      { "adj_recolour", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjRecolour, { 200.0f, 0.5f, 0.1f }); } },
      { "adj_normals", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjNormals, { 45.0f, 0.75f, 0.0f, 1.0f }); } },
      { "adj_tone_compression", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjToneCompression, { 1.5f, 0.8f, 0.25f }); } },
      { "adj_tone_stretch", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjToneStretch, { 0.25f, 1.0f, 0.0f }); } },
      // Classic adjustments, the same strong setting as affinity_probe.py's adj_* cases.
      { "adj_brightness", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjBrightness, {}, 0.5f); } },
      { "adj_contrast", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjContrast, {}, 0.5f); } },
      { "adj_exposure", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjExposure, {}, 1.0f); } },
      { "adj_vibrance", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjVibrance, {}, 0.75f); } },
      { "adj_posterize", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjPosterize, {}, 4.0f); } },
      { "adj_threshold", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjThreshold, {}, 0.5f); } },
      { "adj_invert", [&](Scene2DNode* d, int) { return adjust(d, Scene2DNode::kAdjInvert, {}, 1.0f); } },
      // Blend modes: the orange box over the photo (indices in src/core/BlendModes.cpp).
      { "blend_screen", [&](Scene2DNode* d, int) { return shape(d, Shape::kRect, 50, 100, 460, 700, kOrange, false, 1.0f, 7); } },
      { "blend_colour_dodge", [&](Scene2DNode* d, int) { return shape(d, Shape::kRect, 50, 100, 460, 700, kOrange, false, 1.0f, 8); } },
      { "blend_overlay", [&](Scene2DNode* d, int) { return shape(d, Shape::kRect, 50, 100, 460, 700, kOrange, false, 1.0f, 11); } },
      { "blend_soft_light", [&](Scene2DNode* d, int) { return shape(d, Shape::kRect, 50, 100, 460, 700, kOrange, false, 1.0f, 12); } },
      { "blend_difference", [&](Scene2DNode* d, int) { return shape(d, Shape::kRect, 50, 100, 460, 700, kOrange, false, 1.0f, 18); } },
      { "blend_hue", [&](Scene2DNode* d, int) { return shape(d, Shape::kRect, 50, 100, 460, 700, kOrange, false, 1.0f, 22); } },
      // Vector shapes and layer settings, which Affinity's SDK can draw too.
      { "shape_rect", [&](Scene2DNode* d, int) { return shape(d, Shape::kRect, 100, 200, 250, 320, kRed, false, 1.0f, 0); } },
      { "shape_ellipse_stroke", [&](Scene2DNode* d, int) { return shape(d, Shape::kEllipse, 150, 450, 350, 590, kRed, true, 1.0f, 0); } },
      { "shape_multiply", [&](Scene2DNode* d, int) {
           const float c[3] = { 1.0f, 0.5f, 0.25f };
           return shape(d, Shape::kRect, 50, 100, 460, 700, c, false, 1.0f, 2); } },
      { "shape_opacity", [&](Scene2DNode* d, int) { return shape(d, Shape::kRect, 100, 200, 250, 320, kRed, false, 0.5f, 0); } },
      { "layer_opacity", [&](Scene2DNode* d, int src) {
           Layer* l = d->FindLayer(src);
           if (l == nullptr)
              return false;
           l->opacity = 0.5f;
           d->Commit();
           return true; } },
      // Behaviour checks: brush tools the SDK cannot stroke. Python checks what each did to the photo (bh_* in
      // affinity_probe.py), against what Affinity's help says the tool does.
      { "bh_dodge", [&](Scene2DNode* d, int) { return stroke(d, kDodge, kBhA, kBhB, 60.0f, 0.5f); } },
      { "bh_burn", [&](Scene2DNode* d, int) { return stroke(d, kBurn, kBhA, kBhB, 60.0f, 0.5f); } },
      { "bh_sponge_sat", [&](Scene2DNode* d, int) { return stroke(d, kSponge, kBhA, kBhB, 60.0f, 0.5f); } },
      { "bh_sponge_desat", [&](Scene2DNode* d, int) {
           return stroke(d, kSponge, kBhA, kBhB, 60.0f, 0.5f, [](BrushEngine::Brush& b) { b.spongeMode = 1; }); } },
      { "bh_sponge_vibrance", [&](Scene2DNode* d, int) {
           return stroke(d, kSponge, kBhA, kBhB, 60.0f, 0.5f, [](BrushEngine::Brush& b) { b.spongeMode = 2; }); } },
      { "bh_sharpen", [&](Scene2DNode* d, int) { return stroke(d, kSharpen, kBhA, kBhB, 60.0f, 0.5f); } },
      { "bh_median", [&](Scene2DNode* d, int) { return stroke(d, kMedian, kBhA, kBhB, 60.0f, 0.5f); } },
      { "bh_paint", [&](Scene2DNode* d, int) {
           std::copy(kRed, kRed + 3, sFg);
           return stroke(d, kBrush, kBhA, kBhB, 60.0f, 1.0f); } },
      { "bh_smudge", [&](Scene2DNode* d, int) {
           EnsurePixels(d);   // smudge drags the photo's own pixels
           return stroke(d, kBrush, ImVec2(330, 330), ImVec2(480, 520), 60.0f, 0.5f, [](BrushEngine::Brush& b) { b.mode = BrushEngine::kSmudge; }); } },
      { "bh_clone", [&](Scene2DNode* d, int) {
           sHaveCloneSrc = true;
           sCloneSrc = ImVec2(330, 200);
           sCloneOffsetSet = false;
           sCloneAligned = true;
           return stroke(d, kClone, kBhA, kBhB, 60.0f, 1.0f); } },
      { "bh_colour_replace", [&](Scene2DNode* d, int) {
           std::copy(kRed, kRed + 3, sFg);
           return stroke(d, kColourReplace, kBhA, kBhB, 60.0f, 1.0f, [](BrushEngine::Brush& b) { b.keyTolerance = 0.4f; }); } },
      { "bh_bg_erase", [&](Scene2DNode* d, int) {
           return stroke(d, kBgErase, ImVec2(330, 120), ImVec2(480, 120), 60.0f, 1.0f, [](BrushEngine::Brush& b) { b.keyTolerance = 0.25f; }); } },
      { "bh_undo", [&](Scene2DNode* d, int) {
           EnsurePixels(d);
           if (Layer* al = Active(d))
              d->SetUndoSource(al->id);
           std::copy(kRed, kRed + 3, sFg);
           return stroke(d, kBrush, kBhA, kBhB, 60.0f, 1.0f) && stroke(d, kUndoBrush, kBhA, kBhB, 90.0f, 1.0f); } },
      { "bh_redeye", [&](Scene2DNode* d, int) {
           EnsurePixels(d);
           std::copy(kRed, kRed + 3, sFg);
           d->SelectRect(340, 500, 470, 540, Scene2DNode::kSelNew, 0, true);
           ClearOrFill(d, 1);
           d->Deselect();
           return stroke(d, kRedEye, kBhA, kBhB, 90.0f, 1.0f); } },
      { "bh_gradient", [&](Scene2DNode* d, int) {
           EnsurePixels(d);
           const float blue[3] = { 0.0f, 0.0f, 1.0f };
           std::copy(kRed, kRed + 3, sFg);
           std::copy(blue, blue + 3, sBg);
           sFillKind = 1;
           sGradOpacity = 1.0f;
           sGradReverse = false;
           sGradExtend = 0;
           GradientTo(d, ImVec2(0, 384), ImVec2(512, 384));
           return true; } },
      { "bh_gradient_repeat", [&](Scene2DNode* d, int) {
           EnsurePixels(d);
           const float blue[3] = { 0.0f, 0.0f, 1.0f };
           std::copy(kRed, kRed + 3, sFg);
           std::copy(blue, blue + 3, sBg);
           sFillKind = 1;
           sGradOpacity = 1.0f;
           sGradReverse = false;
           sGradExtend = 1;
           GradientTo(d, ImVec2(0, 384), ImVec2(100, 384));
           sGradExtend = 0;
           return true; } },
      // Undo brush, multiply: the earlier state multiplies over the current one, so a mid-grey state darkens it.
      { "bh_undo_multiply", [&](Scene2DNode* d, int) {
           EnsurePixels(d);
           if (Layer* al = Active(d))
              d->SetUndoSource(al->id);
           return stroke(d, kUndoBrush, kBhA, kBhB, 60.0f, 1.0f, [](BrushEngine::Brush& b) { b.sourceBlend = 1; }); } },
      // Retouch set (owner 2026-11-17: "nothing happened"): each must visibly change the stroke area.
      { "bh_heal_stroke", [&](Scene2DNode* d, int) {
           sHaveCloneSrc = true;
           sCloneSrc = ImVec2(330, 568);   // grass just below the stroke (clear of the black shadow): a textured source
           sCloneOffsetSet = false;
           return stroke(d, kHeal, kBhA, kBhB, 60.0f, 0.5f); } },
      { "bh_heal_spot", [&](Scene2DNode* d, int) {
           sHaveCloneSrc = false;
           return stroke(d, kHeal, kBhA, kBhB, 60.0f, 0.5f); } },
      { "bh_inpaint", [&](Scene2DNode* d, int) { return stroke(d, kInpaint, kBhA, kBhB, 60.0f, 1.0f); } },
      { "bh_blemish", [&](Scene2DNode* d, int) {
           EnsurePixels(d);
           Layer* al = Active(d);
           return al != nullptr && al->kind == Kind::Paint && d->Blemish(al->id, 400.0f, 520.0f, 40.0f); } },
      { "bh_patch", [&](Scene2DNode* d, int) {
           EnsurePixels(d);
           Layer* al = Active(d);
           d->SelectRect(340, 490, 470, 550, Scene2DNode::kSelNew, 0, false);
           return al != nullptr && al->kind == Kind::Paint && d->PatchSelection(al->id, 0.0f, 48.0f, false, false); } },   // from the grass just below, clear of the shadow
   };
   const char* only = std::getenv("INFINITE_AB2D_OP");
   for (const AbOp& op : ops)
   {
      if (only != nullptr && std::strcmp(only, op.name) != 0)
         continue;
      NewPatch();
      GraphNode* img = SpawnNode("Image Source", "Source", 0.0f, 0.0f);
      if (img == nullptr || !static_cast<ImageSourceNode*>(img->node.get())->Load(photo))
      {
         printf("AB2D %s FAIL no photo\n", op.name);
         return 1;
      }
      img->node->CookIfNeeded(++frame);
      View2DAddNode(*img);
      Scene2DNode* doc = nullptr;
      for (GraphNode& gn : gNodes)
         if (auto* s = dynamic_cast<Scene2DNode*>(gn.node.get()))
            doc = s;
      if (doc == nullptr || doc->Layers().empty())
      {
         printf("AB2D %s FAIL no document\n", op.name);
         return 1;
      }
      doc->Doc().w = 512;
      doc->Doc().h = 768;
      doc->Doc().background = 3;
      // Affinity's RGB/8 document blends display values; shapes and layer opacity are compared that way.
      doc->Doc().linear = std::strncmp(op.name, "shape_", 6) != 0 && std::strncmp(op.name, "layer_", 6) != 0 &&
                           std::strncmp(op.name, "blend_", 6) != 0;
      Layer& l = doc->Layers().back();
      l.x = 256.0f;
      l.y = 384.0f;
      doc->Commit();
      SelectOnly(l.id);
      doc->CookIfNeeded(++frame);
      sEditMask = sEditFxMask = false;
      doc->quickMask = false;
      const bool ran = op.run(doc, Active(doc) != nullptr ? Active(doc)->id : 0);
      doc->Deselect();
      doc->CookIfNeeded(++frame);
      std::vector<uint8_t> px;
      int w = 0, h = 0;
      const bool read = doc->ReadOutput(px, w, h);
      const Layer* a = Active(doc);
      const std::string out = std::string(dir) + "/inf_" + op.name + ".png";
      if (read)
         FlipRowsRgba8(px, w, h);
      const bool wrote = read && stbi_write_png(out.c_str(), w, h, 4, px.data(), w * 4) != 0;
      printf("AB2D %s ran=%d kind=%d layers=%d size=%dx%d %s\n", op.name, ran ? 1 : 0, a != nullptr ? (int)a->kind : -1,
             (int)doc->Layers().size(), w, h, wrote ? "ok" : "FAIL");
      fails += wrote ? 0 : 1;
   }
   return fails;
}

// MENUALIVETEST: the layer clipboard is state a person sees (Paste lights up), but the patch does not hold it.
// So are the selection, the Align To choice and the Export Layer resampling.
std::string View2DTestFingerprint()
{
   std::string s = "v2dclip:" + std::to_string(sClip.size()) + " align:" + std::to_string(sAlignTo) +
                   " exp:" + std::to_string(sExportLayerMethod);
   if (Scene2DNode* doc = FindDoc(); doc != nullptr && doc->HasSelection())
   {
      float lo[2] = {}, hi[2] = {};
      doc->SelectionBounds(lo, hi);
      char b[96];
      snprintf(b, sizeof b, " sel:%.0f,%.0f,%.0f,%.0f", lo[0], lo[1], hi[0], hi[1]);
      s += b;
   }
   return s;
}
void View2DTestReset()
{
   sClip.clear();
   sTab = 0;
   sAlignTo = 0;
   sExportLayerMethod = 1;
}
// MENUALIVETEST: give a 2D menu its target and show the tab that draws it. 0 masks (Layers tab), 1 a layer style
// (Look), 2 an adjustment layer (Colour), 3 a node effect card (Look), 4 a paragraph style on a text layer (Layer),
// 5 the painted layer picked for the canvas menu.
void View2DTestRich(int what)
{
   Scene2DNode* doc = FindDoc();
   if (doc == nullptr)
      return;
   Layer* paint = nullptr;
   for (Layer& l : doc->Layers())
      if (l.kind == Kind::Paint)
         paint = &l;
   if (what == 4)
   {
      const int id = doc->AddTextLayer("Style", 100.0f, 100.0f, 0.0f);
      uint32_t style = 0;
      doc->NewParaStyle(id, 0, style);
      doc->Commit();
      SelectOnly(id);
      sTab = 1;
      // The style lists live in their gear windows (GearCard): open both so their rows (and menus) draw.
      for (const char* slot : { "parastyles", "charstyles" })
         SettingsWindow::Opens()["v2dlay/" + std::to_string(sDocUid) + "/" + slot] = true;
      return;
   }
   if (what == 2)
   {
      AddAdjust(doc, 0);
      doc->Commit();
      sTab = 6;
      return;
   }
   if (paint == nullptr)
      return;
   SelectOnly(paint->id);
   if (what == 5)   // the canvas menu: the painted layer is the one clicked, no pixel selection (else the menu is the selection's)
   {
      doc->Deselect();
      sTab = 0;
      return;
   }
   if (what == 0)
   {
      doc->AddPixelMask(paint->id);
      paint->hasVMask = true;
      paint->vmaskOn = true;
      sTab = 0;
   }
   else if (what == 1)
   {
      paint->fx[0].on = true;
      sTab = 5;
   }
   else
   {
      paint->effects.push_back(NewNativeEffect(Scene2DNode::kAdjInvert));
      sTab = 5;
   }
   doc->Commit();
}
} // namespace app

